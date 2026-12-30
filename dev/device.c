/*
 * IDESCSI - a scsi.device for the motherboard IDE port: the exec device.
 * GPL-3.0-only, see LICENSE. The request layer comes from DataFlyerSCSI
 * (dev/dataflyer.c).
 *
 * Unit 0 = master, 1 = slave. One driver task scans the port when it starts
 * and then runs the commands, one after another.
 */
#include <stddef.h>
#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/devices.h>
#include <exec/io.h>
#include <exec/errors.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <exec/tasks.h>
#include <exec/semaphores.h>
#include <exec/interrupts.h>
#include <hardware/intbits.h>
#include <devices/trackdisk.h>
#include <devices/timer.h>
#include <devices/scsidisk.h>
#include <devices/newstyle.h>
#include <proto/exec.h>
#include <proto/expansion.h>
#include <libraries/configvars.h>
#include <libraries/configregs.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>           /* rdbmountcore.h; the boot-time mount passes DOSBase NULL */
#include "idescsi.h"

struct ExecBase *SysBase;
extern const char is_devname[], is_idstring[];
extern struct ISBoot bootinfo;
static int start_task(void);

#ifndef IDE_BASE
#define IDE_BASE BASE_A4000
#endif

#define CHUNK 65536                  /* the most in one packet command */

static struct Device *isdev;
static BPTR seglist;
static struct Task *task;
static struct MsgPort *cmdport;      /* the task's; NULL until it runs */
struct SignalSemaphore buslock;
static struct SignalSemaphore openlock;
static UBYTE sense_buf[32];
static struct IDEUnit diag_unit;     /* DIAG_UNIT: no drive behind it */
UBYTE rom_boot;
#ifndef IDE_SMALL
struct ISStats stats;
#endif

/* ---- small libc --------------------------------------------------------- */

void *memcpy(void *d, const void *s, unsigned long n)
{
    UBYTE *a = d; const UBYTE *b = s;
    while (n--) *a++ = *b++;
    return d;
}

void *memset(void *d, int c, unsigned long n)
{
    UBYTE *a = d;
    while (n--) *a++ = (UBYTE)c;
    return d;
}

static ULONG be32(const UBYTE *p) { return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3]; }

/* ---- waiting for the hardware -------------------------------------------
 * A wait spins for about a millisecond (CIA reads, ~1.4 us each), then
 * sleeps 250 us at a time on timer.device between looks. Sleeping needs the
 * driver task's own timer request; anywhere else the wait keeps spinning. */
#define SLEEP_US   250
#define SLEEP_POLLS (SLEEP_US * 10 / 14) /* the same in CIA reads, for the budget */

static struct timerequest *sleep_tr;
static struct Task *sleep_task;

ULONG is_pause(ULONG spins)
{
    if (spins < SPIN_POLLS || !sleep_tr || FindTask(NULL) != sleep_task) {
        (void)CIA_PRA;
        return 1;
    }
    sleep_tr->tr_node.io_Command = TR_ADDREQUEST;
    sleep_tr->tr_time.tv_secs = 0;
    sleep_tr->tr_time.tv_micro = SLEEP_US;
    DoIO((struct IORequest *)sleep_tr);
    COUNT(stats.sleeps++);
    return SLEEP_POLLS;
}

/* the driver task sleeps until a signal of mask arrives or us microseconds
 * are over */
int is_sigwait(ULONG mask, ULONG us)
{
    ULONG tm, got;
    if (!sleep_tr || FindTask(NULL) != sleep_task) return -1;
    tm = 1UL << sleep_tr->tr_node.io_Message.mn_ReplyPort->mp_SigBit;
    sleep_tr->tr_node.io_Command = TR_ADDREQUEST;
    sleep_tr->tr_time.tv_secs = us / 1000000;
    sleep_tr->tr_time.tv_micro = us % 1000000;
    SendIO((struct IORequest *)sleep_tr);
    got = Wait(mask | tm);
    if (!CheckIO((struct IORequest *)sleep_tr)) AbortIO((struct IORequest *)sleep_tr);
    WaitIO((struct IORequest *)sleep_tr);
    SetSignal(0, tm);
    return (got & mask) ? 1 : 0;
}

void is_sleep(ULONG us)
{
    ULONG want = us / 14 * 10, used = 0;
    while (used < want) used += is_pause(SPIN_POLLS);
}

/* how long a packet command may take, in CIA reads: most 30 s (ata.c), the
 * ones that work for minutes before they answer get 10 minutes */
ULONG is_budget(UBYTE op)
{
    switch (op) {
    case 0x04: case 0x19: case 0x5b: case 0xa1:   /* FORMAT UNIT, ERASE, CLOSE SESSION, BLANK */
        return 420000000UL;
    }
    return 0;
}

/* ---- commands ----------------------------------------------------------- */

static int request_sense(struct IDEUnit *un, UBYTE *buf, int len, ULONG *got)
{
    UBYTE cdb[6] = { 0x03, 0, 0, 0, (UBYTE)len, 0 };
    return ide_cmd(un, cdb, 6, buf, len, 0, got);
}

/* INQUIRY + READ CAPACITY: what a packet device is and holds (a disk has
 * it all from IDENTIFY). 1 = there, 0 = no answer */
static int unit_probe(struct IDEUnit *un)
{
    static UBYTE inq[36];
    UBYTE cdb[10], cap[8], h10[8];
    ULONG got;
    int i, st;

    if (!un->atapi) return 1;
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x12; cdb[4] = 36;
    st = ide_cmd(un, cdb, 6, inq, 36, 0, &got);
    if (st < 0 || got < 5 || (inq[0] & 0xe0)) return 0;
    un->devtype = inq[0] & 0x1f;
    un->removable = (inq[1] & 0x80) != 0;
    /* write protection: bit 7 of byte 3 of the MODE SENSE(10) header; a CD-ROM always */
    un->wp = un->devtype == 5;
    for (i = 0; i < 2; i++) {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x5a; cdb[2] = i ? 0x01 : 0x3f; cdb[8] = 8;
        st = ide_cmd(un, cdb, 10, h10, 8, 0, &got);
        if (st == 0 && got >= 4) { if (h10[3] & 0x80) un->wp = 1; break; }
        if (st == 2) request_sense(un, sense_buf, 18, &got);
    }
    for (i = 0; i < 3; i++) {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x25;
        st = ide_cmd(un, cdb, 10, cap, 8, 0, &got);
        if (st == 0 && got == 8) {
            un->blocks = be32(cap) + 1;
            un->bsize = be32(cap + 4);
            if (!un->bsize) un->bsize = 512;
            return 1;
        }
        if (st == 2)
            request_sense(un, sense_buf, 18, &got);     /* clears a unit attention */
    }
    /* there, but no medium / not ready: the block size stays unknown (0)
     * until a READ CAPACITY works */
    un->blocks = 0;
    un->bsize = 0;
    return 1;
}

static void reply(struct IOStdReq *io)
{
    if (!(io->io_Flags & IOF_QUICK))
        ReplyMsg(&io->io_Message);
}

static void count_size(ULONG len)
{
#ifndef IDE_SMALL
    static const ULONG lim[7] = { 512, 2048, 8192, 32768, 65536, 131072, 524288 };
    int i = 0;
    while (i < 7 && len > lim[i]) i++;
    COUNT(stats.size[i]++);
#endif
}

static void fire_change(struct IDEUnit *un);

/* the io_Error for a READ/WRITE(10) that ended with CHECK CONDITION */
static BYTE sense_error(struct IDEUnit *un)
{
    switch (sense_buf[2] & 0x0f) {
    case 0x02:                                    /* NOT READY: no medium, or still spinning up */
        return un->removable || sense_buf[12] == 0x3a ? TDERR_DiskChanged : TDERR_NotSpecified;
    case 0x03: return TDERR_BadSecSum;            /* MEDIUM ERROR */
    case 0x05:                                    /* ILLEGAL REQUEST: LBA out of range */
        return sense_buf[12] == 0x21 ? TDERR_SeekError : TDERR_NotSpecified;
    case 0x06: return TDERR_DiskChanged;          /* UNIT ATTENTION */
    case 0x07: return TDERR_WriteProt;            /* DATA PROTECT */
    }
    return TDERR_NotSpecified;
}

/* hi:lo / d, a bit at a time: libgcc's 64-bit division is made of instructions
 * a 68060 lacks. The low 32 bits of the quotient; returns the remainder. */
static ULONG is_div64(ULONG hi, ULONG lo, ULONG d, ULONG *quot)
{
    ULONG r = hi % d, q = 0;
    int k;
    for (k = 0; k < 32; k++) {
        ULONG top = r >> 31;
        r = (r << 1) | (lo >> 31);
        lo <<= 1;
        q <<= 1;
        if (top || r >= d) { r -= d; q |= 1; }
    }
    *quot = q;
    return r;
}


/* io_Offset (+ io_Actual as the high 32 bits for 64-bit commands) bytes */
static void rw(struct IOStdReq *io, int out, int is64)
{
    struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
    ULONG hi = is64 ? io->io_Actual : 0, lo = io->io_Offset, len = io->io_Length, done = 0;
    ULONG bs, lba, nblk;
    UBYTE *data = io->io_Data;

    if (out) { COUNT(stats.writes++); COUNT(stats.wbytes += len); } else { COUNT(stats.reads++); COUNT(stats.rbytes += len); }
    count_size(len);
    io->io_Actual = 0;
    if (!un->bsize) unit_probe(un);
    if (!un->bsize) {                            /* no capacity: no medium, or not ready yet */
        io->io_Error = un->removable ? TDERR_DiskChanged : TDERR_NotSpecified;
        return;
    }
    bs = un->bsize;
    if (len % bs) { io->io_Error = IOERR_BADLENGTH; return; }
    /* byte offset -> block, 64-bit: a shift for the usual power-of-two
     * sizes, a division for the rest (2352-byte CD sectors). Whole blocks
     * only, and the block must fit 32 bits. */
    if (bs & (bs - 1)) {
        ULONG rem = is_div64(hi, lo, bs, &lba);
        if (rem) { io->io_Error = IOERR_BADLENGTH; return; }
        if (hi >= bs) { io->io_Error = IOERR_BADADDRESS; return; }
    } else {
        int sh = 0;
        ULONG b = bs;
        while (b > 1) { b >>= 1; sh++; }
        if (lo % bs) { io->io_Error = IOERR_BADLENGTH; return; }
        lba = (lo >> sh) | (sh ? hi << (32 - sh) : 0);
        if (sh < 32 && (hi >> sh)) { io->io_Error = IOERR_BADADDRESS; return; }
    }
    /* past the end: refused before anything is sent */
    if (un->blocks && len && (lba >= un->blocks || len / bs > un->blocks - lba)) {
        io->io_Error = TDERR_SeekError;
        return;
    }
    while (done < len) {
        UBYTE cdb[10];
        ULONG want = len - done, got;
        int st;
        if (want > CHUNK && un->atapi) want = CHUNK;   /* an ATA disk splits its own */
        nblk = want / bs;
        if (nblk > 0xffff) nblk = 0xffff;
        want = nblk * bs;
        cdb[0] = out ? 0x2a : 0x28; cdb[1] = 0;
        cdb[2] = (UBYTE)(lba >> 24); cdb[3] = (UBYTE)(lba >> 16); cdb[4] = (UBYTE)(lba >> 8); cdb[5] = (UBYTE)lba;
        cdb[6] = 0; cdb[7] = (UBYTE)(nblk >> 8); cdb[8] = (UBYTE)nblk; cdb[9] = 0;
        st = ide_cmd(un, cdb, 10, data + done, want, out, &got);
        if (st != 0) {
            io->io_Error = TDERR_NotSpecified;
            if (st == 2) {
                memset(sense_buf, 0, sizeof(sense_buf));
                if (request_sense(un, sense_buf, 18, &got) == 0)
                    io->io_Error = sense_error(un);
                /* UNIT ATTENTION: the medium may have been swapped - tell the
                 * change interrupts (the attention is used up now) and fail */
                if ((sense_buf[2] & 0x0f) == 0x06 && un->removable) { fire_change(un); un->medium = 1; }
            }
            io->io_Actual = done;
            return;
        }
        done += got;
        lba += nblk;
        if (got < want) { io->io_Error = TDERR_NotSpecified; break; }
    }
    io->io_Actual = done;
}

/* HD_SCSICMD: a SCSICmd from a program (HDToolBox, CD-ROM file systems) */
static void scsicmd(struct IOStdReq *io)
{
    struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
    struct SCSICmd *sc = (struct SCSICmd *)io->io_Data;
    ULONG got = 0;
    int st;

    if (!sc || io->io_Length < sizeof(struct SCSICmd) || !sc->scsi_Command ||
        sc->scsi_CmdLength < 6 || sc->scsi_CmdLength > 16) {
        io->io_Error = IOERR_BADLENGTH;
        return;
    }
    st = ide_cmd(un, sc->scsi_Command, sc->scsi_CmdLength, (UBYTE *)sc->scsi_Data,
                 sc->scsi_Length, !(sc->scsi_Flags & SCSIF_READ), &got);
    /* MODE SELECT (6/10) and FORMAT UNIT can change a packet device's block size */
    if (un->atapi &&
        (sc->scsi_Command[0] == 0x15 || sc->scsi_Command[0] == 0x55 || sc->scsi_Command[0] == 0x04))
        un->bsize = 0;
    sc->scsi_Actual = got;
    sc->scsi_CmdActual = sc->scsi_CmdLength;
    sc->scsi_SenseActual = 0;
    io->io_Actual = sizeof(struct SCSICmd);
    if (st < 0) {
        sc->scsi_Status = 0;
        io->io_Error = st == IS_PHASE ? HFERR_Phase : HFERR_SelTimeout;
        return;
    }
    sc->scsi_Status = (UBYTE)st;
    if (st != 0) {
        io->io_Error = HFERR_BadStatus;
        if (st == 2 && (sc->scsi_Flags & SCSIF_AUTOSENSE) && sc->scsi_SenseData && sc->scsi_SenseLength) {
            ULONG sg = 0;
            int n = sc->scsi_SenseLength > 255 ? 255 : sc->scsi_SenseLength;
            if (request_sense(un, sc->scsi_SenseData, n, &sg) == 0)
                sc->scsi_SenseActual = (UWORD)sg;
        }
    }
}

static void geometry(struct IOStdReq *io)
{
    struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
    struct DriveGeometry *dg = (struct DriveGeometry *)io->io_Data;
    if (io->io_Length < sizeof(struct DriveGeometry)) { io->io_Error = IOERR_BADLENGTH; return; }
    if (!un->bsize || !un->blocks) unit_probe(un);
    memset(dg, 0, sizeof(*dg));
    dg->dg_SectorSize = un->bsize ? un->bsize : 512;
    dg->dg_TotalSectors = un->blocks;
    if (!un->atapi) {
        dg->dg_Heads = un->heads;
        dg->dg_TrackSectors = un->secs;
        dg->dg_CylSectors = (ULONG)un->heads * un->secs;
        dg->dg_Cylinders = un->blocks / dg->dg_CylSectors;
    } else {
        dg->dg_Heads = 1;
        dg->dg_TrackSectors = 32;
        dg->dg_CylSectors = 32;
        dg->dg_Cylinders = un->blocks / 32;
    }
    dg->dg_BufMemType = MEMF_PUBLIC;
    dg->dg_DeviceType = un->devtype;
    dg->dg_Flags = un->removable ? DGF_REMOVABLE : 0;
    io->io_Actual = sizeof(struct DriveGeometry);
}

static const UWORD supported[] = {
    CMD_RESET, CMD_READ, CMD_WRITE, CMD_UPDATE, CMD_CLEAR, CMD_STOP, CMD_START, CMD_FLUSH,
    TD_MOTOR, TD_SEEK, TD_FORMAT, TD_REMOVE, TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS,
    TD_GETDRIVETYPE, TD_GETNUMTRACKS, TD_ADDCHANGEINT, TD_REMCHANGEINT, TD_GETGEOMETRY,
    TD_EJECT, TD_READ64, TD_WRITE64, TD_SEEK64, TD_FORMAT64, HD_SCSICMD,
    NSCMD_DEVICEQUERY, NSCMD_TD_READ64, NSCMD_TD_WRITE64, NSCMD_TD_SEEK64, NSCMD_TD_FORMAT64, 0
};

/* commands that use the port, or must keep their place behind those: run in the driver task */
static int needs_task(UWORD cmd)
{
    switch (cmd) {
    case CMD_READ: case CMD_WRITE: case TD_FORMAT: case TD_READ64: case TD_WRITE64: case TD_FORMAT64:
    case NSCMD_TD_READ64: case NSCMD_TD_WRITE64: case NSCMD_TD_FORMAT64: case HD_SCSICMD:
    case TD_GETGEOMETRY: case TD_CHANGESTATE: case TD_EJECT: case TD_MOTOR: case CMD_UPDATE:
    case CMD_RESET: case CMD_FLUSH:
        return 1;
    }
    return 0;
}

static int medium_in(struct IDEUnit *un);

static void perform(struct IOStdReq *io)
{
    struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
    io->io_Error = 0;
    if (!un->present && io->io_Command != IS_STATS && io->io_Command != IS_DIAG && io->io_Command != IS_BOOT &&
        io->io_Command != IS_TUNE) {
        io->io_Error = IOERR_NOCMD;              /* the diagnostic unit */
        reply(io);
        return;
    }
    switch (io->io_Command) {
    case CMD_READ:          rw(io, 0, 0); break;
    case CMD_WRITE:
    case TD_FORMAT:         rw(io, 1, 0); break;
    case TD_READ64:
    case NSCMD_TD_READ64:   rw(io, 0, 1); break;
    case TD_WRITE64:
    case TD_FORMAT64:
    case NSCMD_TD_WRITE64:
    case NSCMD_TD_FORMAT64: rw(io, 1, 1); break;
    case HD_SCSICMD:        scsicmd(io); break;
    case TD_GETGEOMETRY:    geometry(io); break;
    case TD_CHANGESTATE:
        io->io_Actual = medium_in(un) ? 0 : 1;  /* 0 = a disk is in */
        break;
    case TD_EJECT: {
        UBYTE cdb[6] = { 0x1b, 0, 0, 0, (UBYTE)(io->io_Length ? 2 : 3), 0 };   /* START STOP UNIT */
        ULONG got;
        if (ide_cmd(un, cdb, 6, NULL, 0, 0, &got) != 0) io->io_Error = TDERR_NotSpecified;
        break;
    }
    case TD_MOTOR:
        io->io_Actual = 1;
        break;
    case CMD_UPDATE: {
        /* the drive's write cache: SYNCHRONIZE CACHE (a disk: FLUSH CACHE
         * when IDENTIFY lists it). A drive without the command has nothing
         * to flush; MEDIUM ERROR or HARDWARE ERROR means the cache did not
         * reach the disk, and the caller is told. */
        UBYTE cdb[10] = { 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        ULONG got;
        if (!(un->removable && un->medium == 2)) {
            int st = ide_cmd(un, cdb, 10, NULL, 0, 0, &got), k;
            for (k = 0; st == 2 && k < 2; k++) {
                UBYTE key;
                memset(sense_buf, 0, sizeof(sense_buf));
                request_sense(un, sense_buf, 18, &got);
                key = sense_buf[2] & 0x0f;
                if (key == 0x06 && !k) { st = ide_cmd(un, cdb, 10, NULL, 0, 0, &got); continue; }
                if (key == 0x03 || key == 0x04) io->io_Error = sense_error(un);
                break;
            }
        }
        io->io_Actual = 0;
        break;
    }
    case NSCMD_DEVICEQUERY: {
        struct NSDeviceQueryResult *q = (struct NSDeviceQueryResult *)io->io_Data;
        if (!q || io->io_Length < 16) { io->io_Error = IOERR_BADLENGTH; break; }
        q->nsdqr_DevQueryFormat = 0;
        q->nsdqr_SizeAvailable = 16;
        q->nsdqr_DeviceType = NSDEVTYPE_TRACKDISK;
        q->nsdqr_DeviceSubType = 0;
        q->nsdqr_SupportedCommands = (UWORD *)supported;
        io->io_Actual = 16;
        break;
    }
    case CMD_RESET:
        if (un->atapi) un->bsize = 0;
        io->io_Actual = 0;
        break;
    case CMD_CLEAR: case CMD_STOP: case CMD_START: case CMD_FLUSH:
    case TD_SEEK: case TD_SEEK64: case NSCMD_TD_SEEK64: case TD_REMOVE:
        io->io_Actual = 0;
        break;
    case TD_ADDCHANGEINT:
        /* the request stays with us (unanswered) until TD_REMCHANGEINT or
         * AbortIO; the task Cause()s its interrupt when the medium changes */
        Forbid();
        AddTail(&un->chgints, &io->io_Message.mn_Node);
        Permit();
        return;
    case TD_REMCHANGEINT: {
        struct Node *n, *next;
        Forbid();
        for (n = un->chgints.lh_Head; (next = n->ln_Succ); n = next) {
            struct IOStdReq *add = (struct IOStdReq *)n;
            if (add->io_Data == io->io_Data) {
                Remove(n);
                if (add != io) { add->io_Error = 0; ReplyMsg(&add->io_Message); }
                break;
            }
        }
        Permit();
        io->io_Actual = 0;
        break;
    }
    case TD_CHANGENUM:      io->io_Actual = un->changes; break;
    case TD_PROTSTATUS:     io->io_Actual = un->wp; break;
    case TD_GETDRIVETYPE:   io->io_Actual = DRIVE3_5; break;
    case TD_GETNUMTRACKS:   io->io_Actual = un->blocks / 32; break;
#ifndef IDE_SMALL
    case IS_DIAG:
        if (io->io_Data && io->io_Length >= sizeof(diag)) {
            memcpy(io->io_Data, &diag, sizeof(diag));
            io->io_Actual = sizeof(diag);
        }
        break;
    case IS_BOOT:
        if (io->io_Data && io->io_Length >= sizeof(bootinfo)) {
            memcpy(io->io_Data, &bootinfo, sizeof(bootinfo));
            io->io_Actual = sizeof(bootinfo);
        }
        break;
    case IS_TUNE:
        if (io->io_Data && io->io_Length >= sizeof(struct ISTune)) {
            ide_tune((struct ISTune *)io->io_Data);
            io->io_Actual = sizeof(struct ISTune);
        }
        break;
    case IS_STATS:          /* io_Length 0: just clear */
        if (io->io_Data && io->io_Length >= offsetof(struct ISStats, latedrq)) {   /* up to 48.6 it ended there */
            io->io_Actual = io->io_Length < sizeof(stats) ? io->io_Length : sizeof(stats);
            memcpy(io->io_Data, &stats, io->io_Actual);
        }
        memset(&stats, 0, sizeof(stats));
        break;
#endif
    default:                io->io_Error = IOERR_NOCMD; break;
    }
    reply(io);
}

/* ---- the driver task ---------------------------------------------------- */

static struct Task *opener_task;        /* signalled when the task is up */
static struct Interrupt irq_int;
struct ISIrq irq;
#define IRQ_ADDR (IDE_BASE == BASE_A4000 ? IRQ_A4000 : 0)

/* TEST UNIT READY: 1 = a medium is in. A UNIT ATTENTION counts as a change too. */
static int medium_in(struct IDEUnit *un)
{
    UBYTE cdb[6] = { 0, 0, 0, 0, 0, 0 };
    ULONG got;
    int st = ide_cmd(un, cdb, 6, NULL, 0, 0, &got), in, ua = 0, k;
    for (k = 0; st == 2 && k < 4; k++) {
        request_sense(un, sense_buf, 18, &got);
        if ((sense_buf[2] & 0x0f) != 0x06) break;
        ua = 1;
        st = ide_cmd(un, cdb, 6, NULL, 0, 0, &got);
    }
    in = st == 0;
    if ((UBYTE)(in ? 1 : 2) != un->medium || (ua && !un->quiet)) {
        if (un->medium || ua)                   /* not the first look */
            fire_change(un);
        un->medium = in ? 1 : 2;
    }
    return in;
}

/* a medium change: count it, read the capacity again, tell the change interrupts */
static void fire_change(struct IDEUnit *un)
{
    struct Node *n;
    un->changes++;
    if (un->atapi) un->bsize = 0;
    un->quiet = 2;
    Forbid();
    for (n = un->chgints.lh_Head; n->ln_Succ; n = n->ln_Succ)
        Cause((struct Interrupt *)((struct IOStdReq *)n)->io_Data);
    Permit();
}

/* every POLL_SECS: each removable unit somebody wants change news about */
#define POLL_SECS 2
static void poll_units(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        struct IDEUnit *un = &ide_unit[i];
        if (!un->present) continue;
        if (un->quiet) un->quiet--;
        if (un->removable && un->atapi && un->chgints.lh_Head->ln_Succ)
            medium_in(un);
    }
}

#ifdef IDESCSI_TRACE
static void raw_put(ULONG c)
{
    register ULONG d0 __asm("d0") = c;
    register struct ExecBase *a6 __asm("a6") = SysBase;
    __asm volatile("jsr -516(%%a6)" : "+r"(d0) : "r"(a6) : "d1", "a0", "a1", "cc", "memory");
}

void is_trace(const char *what, ULONG value)
{
    const char *p;
    int k;
#ifndef IDESCSI_TRACE_IO
    for (p = "IDESCSI: "; *p; p++) raw_put(*p);
#endif
    for (p = what; *p; p++) raw_put(*p);
    raw_put(' ');
    for (k = 28; k >= 0; k -= 4) raw_put("0123456789ABCDEF"[(value >> k) & 15]);
    raw_put(10);
}
#endif

#ifdef IDESCSI_TRACE_IO
/* every command the task does: command:offset high:offset:length=error:first long word read; */
static void put_hex(ULONG v, char end)
{
    int k = 28;
    while (k && !(v >> k)) k -= 4;
    for (; k >= 0; k -= 4) raw_put("0123456789ABCDEF"[(v >> k) & 15]);
    raw_put(end);
}

static void perform_traced(struct IOStdReq *io)
{
    UWORD c = io->io_Command;
    ULONG hi = io->io_Actual, off = io->io_Offset, len = io->io_Length;
    ULONG *d = (ULONG *)io->io_Data, first;
    static UWORD n;
    perform(io);
    first = (c == CMD_READ || c == TD_READ64 || c == NSCMD_TD_READ64) && d && len >= 4 && !((ULONG)d & 1) ? *d : 0;
    /* only the first ones, without the motor, change state and the blocks of a file system in the RDB; what fails always */
    if (!io->io_Error && (c == TD_MOTOR || c == TD_CHANGESTATE || first == 0x4C534547 || n++ >= 45)) return;
    put_hex(c, ':'); put_hex(hi, ':'); put_hex(off, ':'); put_hex(len, '=');
    put_hex((UBYTE)io->io_Error, ':');
    put_hex(first, ';');
}
#else
#define perform_traced perform
#endif

static void task_main(void)
{
    struct MsgPort *port, *tport = NULL;
    struct timerequest *tr = NULL;
    struct IOStdReq *io;
    ULONG tmask = 0;
    BYTE sig = AllocSignal(-1), isig;
    port = sig >= 0 ? (struct MsgPort *)AllocMem(sizeof(struct MsgPort), MEMF_PUBLIC | MEMF_CLEAR) : NULL;
    if (port) {
        struct MsgPort *sp;
        struct timerequest *st;
        port->mp_Node.ln_Type = NT_MSGPORT;
        port->mp_Flags = PA_SIGNAL;
        port->mp_SigBit = sig;
        port->mp_SigTask = FindTask(NULL);
        IS_NEWLIST(&port->mp_MsgList);
        /* the sleep timer for the waits (UNIT_MICROHZ, 250 us steps) */
        sp = CreateMsgPort();
        st = sp ? (struct timerequest *)CreateIORequest(sp, sizeof(*st)) : NULL;
        if (st && OpenDevice((STRPTR)"timer.device", UNIT_MICROHZ, (struct IORequest *)st, 0) == 0) {
            sleep_task = FindTask(NULL);
            sleep_tr = st;
        }
        /* the poll timer (no timer: no change notification, the rest works) */
        tport = CreateMsgPort();
        tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(*tr)) : NULL;
        if (tr && OpenDevice((STRPTR)"timer.device", UNIT_VBLANK, (struct IORequest *)tr, 0) == 0) {
            tmask = 1UL << tport->mp_SigBit;
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = POLL_SECS;
            tr->tr_time.tv_micro = 0;
            SendIO((struct IORequest *)tr);
        } else
            tr = NULL;
        TRACE("timers", sleep_tr);
        ide_scan();
        /* the port's interrupt, where the board has the register for it;
         * the scan above is polled, and so is everything without this.
         * Not on an empty port: there is nothing to wait for, and what the
         * register says is then up to the board. */
        isig = IRQ_ADDR && sleep_tr && (ide_unit[0].present || ide_unit[1].present) ? AllocSignal(-1) : -1;
        if (isig >= 0) {
            irq.reg = (volatile UBYTE *)IRQ_ADDR;
            irq.stat = ide_base + 7 * 4 + 2;
            irq.mask = 1UL << isig;
            irq.task = FindTask(NULL);
            irq_int.is_Node.ln_Type = NT_INTERRUPT;
            irq_int.is_Node.ln_Pri = 10;
            irq_int.is_Node.ln_Name = (char *)is_devname;
            irq_int.is_Data = &irq;
            irq_int.is_Code = (void (*)())is_intserver;
            AddIntServer(INTB_PORTS, &irq_int);
            tune.irq = IRQ_LAZY;
        }
    }
    TRACE("task ready", port);
    cmdport = port;
    Signal(opener_task, SIGF_SINGLE);
    if (!port)
        return;
    for (;;) {
        ULONG got = Wait((1UL << sig) | tmask);
        if (tr && (got & tmask) && GetMsg(tport)) {
            poll_units();
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = POLL_SECS;
            tr->tr_time.tv_micro = 0;
            SendIO((struct IORequest *)tr);
        }
        while ((io = (struct IOStdReq *)GetMsg(port))) {
            if (io->io_Command == 0xffff) {     /* our own "stop" */
                if (irq.task) {
                    ide_irq_off();              /* INTRQ off at the drives, as it was */
                    RemIntServer(INTB_PORTS, &irq_int);
                    irq.task = NULL;
                }
                if (tr) {
                    AbortIO((struct IORequest *)tr);
                    WaitIO((struct IORequest *)tr);
                    CloseDevice((struct IORequest *)tr);
                    DeleteIORequest((struct IORequest *)tr);
                }
                if (tport) DeleteMsgPort(tport);
                if (sleep_tr) {
                    struct MsgPort *sp = sleep_tr->tr_node.io_Message.mn_ReplyPort;
                    CloseDevice((struct IORequest *)sleep_tr);
                    DeleteIORequest((struct IORequest *)sleep_tr);
                    DeleteMsgPort(sp);
                    sleep_tr = NULL;
                }
                Forbid();
                cmdport = NULL;
                FreeMem(port, sizeof(struct MsgPort));
                ReplyMsg(&io->io_Message);
                RemTask(NULL);
            }
            perform_traced(io);
        }
    }
}

static int start_task(void)
{
    static UBYTE stack[8192] __attribute__((aligned(4)));
    static struct Task tc;
    if (cmdport) return 1;
    memset(&tc, 0, sizeof(tc));
    tc.tc_Node.ln_Type = NT_TASK;
    tc.tc_Node.ln_Name = (char *)is_devname;
    tc.tc_Node.ln_Pri = 11;
    tc.tc_SPLower = stack;
    tc.tc_SPUpper = stack + sizeof(stack);
    tc.tc_SPReg = tc.tc_SPUpper;
    IS_NEWLIST(&tc.tc_MemEntry);
    opener_task = FindTask(NULL);
    SetSignal(0, SIGF_SINGLE);
    if (!AddTask(&tc, (APTR)task_main, NULL))
        return 0;
    Wait(SIGF_SINGLE);
    task = &tc;
    return cmdport != NULL;
}

static void stop_task(void)
{
    static struct IOStdReq quit;
    struct MsgPort reply_port;
    if (!cmdport) return;
    memset(&reply_port, 0, sizeof(reply_port));
    reply_port.mp_Node.ln_Type = NT_MSGPORT;
    reply_port.mp_Flags = PA_SIGNAL;
    reply_port.mp_SigBit = SIGB_SINGLE;
    reply_port.mp_SigTask = FindTask(NULL);
    IS_NEWLIST(&reply_port.mp_MsgList);
    memset(&quit, 0, sizeof(quit));
    quit.io_Message.mn_ReplyPort = &reply_port;
    quit.io_Message.mn_Length = sizeof(quit);
    quit.io_Command = 0xffff;
    SetSignal(0, SIGF_SINGLE);
    PutMsg(cmdport, &quit.io_Message);
    WaitPort(&reply_port);
    GetMsg(&reply_port);
    task = NULL;
}

/* ---- device vectors ----------------------------------------------------- */

static void dev_open(REG(a1, struct IOStdReq *io), REG(d0, ULONG unitnum), REG(d1, ULONG flags),
                     REG(a6, struct Device *dev))
{
    struct IDEUnit *un = NULL;

    dev->dd_Library.lib_OpenCnt++;          /* no expunge while we may Wait() */
    /* one open at a time: starting the task Wait()s, which breaks exec's Forbid */
    ObtainSemaphore(&openlock);
    io->io_Error = IOERR_OPENFAIL;
    if (!start_task()) goto out;
    if (unitnum == DIAG_UNIT) un = &diag_unit;
    else if (unitnum < 2 && ide_unit[unitnum].present) un = &ide_unit[unitnum];
    if (!un) { io->io_Error = TDERR_BadUnitNum; goto out; }
    un->u.unit_OpenCnt++;
    io->io_Unit = &un->u;
    io->io_Error = 0;
    dev->dd_Library.lib_OpenCnt++;
    dev->dd_Library.lib_Flags &= ~LIBF_DELEXP;
out:
    ReleaseSemaphore(&openlock);
    dev->dd_Library.lib_OpenCnt--;
}

static void dev_free(struct Device *dev)
{
    FreeMem((UBYTE *)dev - dev->dd_Library.lib_NegSize,
            dev->dd_Library.lib_NegSize + dev->dd_Library.lib_PosSize);
}

static BPTR do_expunge(struct Device *dev)
{
    BPTR seg;
    if (dev->dd_Library.lib_OpenCnt) { dev->dd_Library.lib_Flags |= LIBF_DELEXP; return 0; }
    if (!seglist) return 0;                 /* in ROM: stays */
    stop_task();
    seg = seglist;
    Remove(&dev->dd_Library.lib_Node);
    dev_free(dev);
    return seg;
}

static BPTR dev_close(REG(a1, struct IOStdReq *io), REG(a6, struct Device *dev))
{
    struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
    io->io_Device = (struct Device *)-1;
    io->io_Unit = (struct Unit *)-1;
    if (un) un->u.unit_OpenCnt--;
    if (!--dev->dd_Library.lib_OpenCnt && (dev->dd_Library.lib_Flags & LIBF_DELEXP))
        return do_expunge(dev);
    return 0;
}

static BPTR dev_expunge(REG(a6, struct Device *dev))
{
    return do_expunge(dev);
}

static ULONG dev_null(void) { return 0; }

static void dev_beginio(REG(a1, struct IOStdReq *io), REG(a6, struct Device *dev))
{
    io->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    io->io_Error = 0;
    if (io->io_Command == TD_ADDCHANGEINT)
        io->io_Flags &= ~IOF_QUICK;         /* it stays with us until TD_REMCHANGEINT */
    if (needs_task(io->io_Command) && cmdport) {
        io->io_Flags &= ~IOF_QUICK;
        PutMsg(cmdport, &io->io_Message);
        return;
    }
    perform(io);                            /* quick: answered here */
}

static LONG dev_abortio(REG(a1, struct IOStdReq *io), REG(a6, struct Device *dev))
{
    /* a TD_ADDCHANGEINT request is the only one that waits; the rest finish */
    if (io->io_Command == TD_ADDCHANGEINT) {
        struct IDEUnit *un = (struct IDEUnit *)io->io_Unit;
        struct Node *n;
        int pending = 0;
        Forbid();
        for (n = un->chgints.lh_Head; n->ln_Succ; n = n->ln_Succ)
            if (n == &io->io_Message.mn_Node) { Remove(n); pending = 1; break; }
        Permit();
        if (pending) {
            io->io_Error = IOERR_ABORTED;
            ReplyMsg(&io->io_Message);
        }
    }
    return 0;
}

static const APTR vectors[] = {
    (APTR)dev_open, (APTR)dev_close, (APTR)dev_expunge, (APTR)dev_null,
    (APTR)dev_beginio, (APTR)dev_abortio, (APTR)-1
};

/* ---- from the ROM: the drives' partitions on the boot list ---------------- */

static ULONG rom_rdbflags;
#define RM_PRINTF(...)
#define RM_RDB_FLAGS(f) (rom_rdbflags = (f))
#define RM_BOOTABLE_ONLY
#include "rdbmountcore.h"

/* IS_BOOT ($7FF3): what the boot-time mount did */
struct ISBoot bootinfo;
static struct ConfigDev boot_cd;
extern const UBYTE is_diagarea[];

static void rom_mount(void)
{
    struct ExpansionBase *ExpansionBase;
    struct BootNode *bn;
    struct ConfigDev *cd;
    APTR diag_ptr = (APTR)is_diagarea;
    int k;

    /* the left mouse button held at power-on (CIA-A PRA bit 6, low): not
     * this time. The port is not touched and nothing is mounted; the device
     * is there, and the first open scans the port as usual. */
    if (!(CIA_PRA & 0x40)) { COUNT(bootinfo.step = 9); return; }
    rom_boot = 1;
    COUNT(bootinfo.step = 1);
    TRACE("mount: start task", 0);
    if (!start_task()) return;
    COUNT(bootinfo.step = 2);
    TRACE("mount: task runs", 0);
    if (!(ExpansionBase = (struct ExpansionBase *)OpenLibrary((STRPTR)"expansion.library", 36))) return;
    COUNT(bootinfo.step = 3);
    TRACE("mount: expansion", ExpansionBase);
    for (k = 0; k < 2; k++) {
        LONG r;
        if (!ide_unit[k].present || ide_unit[k].atapi) continue;
        rom_rdbflags = 0;
        r = rm_mount_unit(SysBase, NULL, ExpansionBase, is_devname, k, FALSE, NULL);
        COUNT(bootinfo.rdb[k] = r);
        if (r > 0) bootinfo.mounted += r;
        if (rom_rdbflags & 1) break;                /* RDBFF_LAST: no disk after this one */
    }
    COUNT(bootinfo.step = 4);
    TRACE("mount: partitions", bootinfo.mounted);
    if (!bootinfo.mounted) {                    /* no boot nodes, so no ConfigDev for them: low memory is scarce */
        CloseLibrary((struct Library *)ExpansionBase);
        return;
    }
    /* AddBootNode with no ConfigDev leaves the node with ln_Type 0, and
     * strap passes it over. The ROM's own scsi.device has NT_BOOTNODE nodes
     * with a ConfigDev it made itself: no board, ERTF_DIAGVALID, and a
     * DiagArea whose BootPoint starts dos (cddump shows it). Ours get the
     * same (start.S has the DiagArea). */
    if (!(cd = AllocConfigDev())) cd = &boot_cd;    /* expansion's own, as a board's would be */
    cd->cd_Rom.er_Type = ERTF_DIAGVALID;
    memcpy(&cd->cd_Rom.er_Reserved0c, &diag_ptr, sizeof(diag_ptr));
    cd->cd_BoardAddr = (APTR)ide_base;
    Forbid();
    for (bn = (struct BootNode *)ExpansionBase->MountList.lh_Head; bn->bn_Node.ln_Succ;
         bn = (struct BootNode *)bn->bn_Node.ln_Succ) {
        struct DeviceNode *dn = (struct DeviceNode *)bn->bn_DeviceNode;
        struct FileSysStartupMsg *f = dn && (ULONG)dn->dn_Startup > 0x1000 ? (struct FileSysStartupMsg *)BADDR(dn->dn_Startup) : NULL;
        const UBYTE *nm = f ? (const UBYTE *)BADDR(f->fssm_Device) : NULL;
        int i, same = nm && (nm[0] == 11 || nm[0] == 12);     /* MakeDosNode's copy counts the NUL */
        for (i = 0; same && i < 11; i++) if (nm[1 + i] != is_devname[i]) same = 0;
        if (!same) continue;
        COUNT(if (!bootinfo.node_type) bootinfo.node_type = bn->bn_Node.ln_Type | 0x100);
        bn->bn_Node.ln_Type = NT_BOOTNODE;
        bn->bn_Node.ln_Name = (char *)cd;
        COUNT(bootinfo.nodes++);
    }
    Permit();
    COUNT(bootinfo.step = 5);
    CloseLibrary((struct Library *)ExpansionBase);
}

static const char alias_name[] = "atapi.device";

/* called from start.S with the segment list (0 when in ROM) */
struct Device *dev_init(REG(d0, BPTR seg))
{
    struct Device *dev;
#ifdef IDE_GIVEBACK
    struct Device *alias = NULL;
#endif
    SysBase = *(struct ExecBase **)4;
#ifdef IDE_68000
    if (!seg && ide_none()) return NULL;        /* the loader frees us: 35 KB count in an A500 */
#endif
    dev = (struct Device *)MakeLibrary((APTR)vectors, NULL, NULL, sizeof(struct Device), 0);
    if (!dev) return NULL;
    TRACE("init, the last alert", SysBase->LastAlert[0]);
    TRACE("  its task", SysBase->LastAlert[1]);
    TRACE("device", dev);
    seglist = seg;
    ide_base = (volatile UBYTE *)IDE_BASE;
    InitSemaphore(&buslock);
    InitSemaphore(&openlock);
    diag_unit.u.unit_MsgPort.mp_Node.ln_Type = NT_MSGPORT;
    diag_unit.u.unit_MsgPort.mp_Flags = PA_IGNORE;
    IS_NEWLIST(&diag_unit.u.unit_MsgPort.mp_MsgList);
    IS_NEWLIST(&diag_unit.chgints);
    dev->dd_Library.lib_Node.ln_Type = NT_DEVICE;
    dev->dd_Library.lib_Node.ln_Name = (char *)is_devname;
    dev->dd_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    dev->dd_Library.lib_Version = 48;
    dev->dd_Library.lib_Revision = 13;
    dev->dd_Library.lib_IdString = (APTR)is_idstring;
    isdev = dev;
    AddDevice(dev);
    /* From the ROM, the same driver answers as "atapi.device" too: mount
     * entries written for IDEfix's atapi.device (unit 0 master, 1 slave, as
     * here) then work as they are. IDEfix's own hooks into the ROM's
     * scsi.device and does not open with this one in its place. */
    if (!seg) {
        struct Device *al = (struct Device *)MakeLibrary((APTR)vectors, NULL, NULL, sizeof(struct Device), 0);
        if (al) {
            al->dd_Library.lib_Node.ln_Type = NT_DEVICE;
            al->dd_Library.lib_Node.ln_Name = (char *)alias_name;
            al->dd_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
            al->dd_Library.lib_Version = 48;
            al->dd_Library.lib_Revision = 13;
            al->dd_Library.lib_IdString = (APTR)is_idstring;
            AddDevice(al);
#ifdef IDE_GIVEBACK
            alias = al;
#endif
        }
        TRACE("alias added", al);
        rom_mount();
        TRACE("init done, step", bootinfo.step);
#ifdef IDE_GIVEBACK
        /* No drive at the port: nothing here could ever do anything, so the loader gets NULL and frees us. A CD32 has
         * 2 MB in all, and there are games that need the 35 KB. Not with the left mouse button held: not looked yet */
        if (cmdport && !ide_unit[0].present && !ide_unit[1].present) {
            int busy;
            Forbid();
            busy = dev->dd_Library.lib_OpenCnt || (alias && alias->dd_Library.lib_OpenCnt);
            if (!busy) {
                Remove(&dev->dd_Library.lib_Node);
                if (alias) Remove(&alias->dd_Library.lib_Node);
            }
            Permit();
            if (!busy) {
                stop_task();
                dev_free(dev);
                if (alias) dev_free(alias);
                return NULL;
            }
        }
#endif
    }
    return dev;
}
