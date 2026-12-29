/*
 * IDESCSI - the IDE port: finding the drives, ATA disks, ATAPI packets.
 * GPL-3.0-only, see LICENSE. The ATA/ATAPI code comes from DataFlyerSCSI
 * (dev/ide.c), where it runs the A1200's port.
 *
 * Short waits are polled with the drive's interrupt off (nIEN); a long one
 * sleeps until the interrupt comes (see irq_wait). ATA disks get
 * the SCSI commands a file system and HDToolBox use, translated (READ/WRITE
 * 6/10, INQUIRY, READ CAPACITY, MODE SENSE 3/4, ...). ATAPI drives take
 * SCSI command blocks as they are (PACKET).
 */
#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/errors.h>
#include <devices/trackdisk.h>
#include <devices/scsidisk.h>
#include <proto/exec.h>
#include "idescsi.h"

/* ---- the task file ------------------------------------------------------ */

volatile UBYTE *ide_base;
#define IDE_DATA    (*(volatile UWORD *)ide_base)
#define IDE(n)      (ide_base[(n) * 4 + 2])
#define IDE_CTL     (ide_base[0x101a])       /* write: device control, read: alternate status */

#define I_ERR   1
#define I_FEAT  1
#define I_COUNT 2
#define I_LBA0  3
#define I_LBA1  4
#define I_LBA2  5
#define I_DEV   6
#define I_STAT  7
#define I_CMD   7

#define ST_BSY  0x80
#define ST_DRDY 0x40
#define ST_DF   0x20
#define ST_DRQ  0x08
#define ST_ERR  0x01
#define CTL_NIEN 0x02

#define T_BUSY  14000000             /* 20 s in CIA reads: a command on a disk that has to spin up */
#define T_PROBE   700000             /* 1 s */
#define SPINUP_MS  31000             /* a drive that shows BSY at the scan gets this long (ATA: 31 s) */

struct IDEUnit ide_unit[2];
struct ISDiag diag;
#ifdef IDE_SMALL
struct ISTune tune;
#else
struct ISTune tune = { .xfer = 1 };          /* reads by the long word, writes by the word */
#endif

static void pause400(void)           /* 400 ns after a write to the task file */
{
    (void)IDE_CTL; (void)IDE_CTL; (void)IDE_CTL; (void)IDE_CTL;
}

/* ---- waiting, with the drive's interrupt -----------------------------------
 * A wait that has looked for long enough sleeps until the interrupt comes
 * (idescsi.h has the ways). The budget used comes back, in CIA reads. */
static UBYTE irq_missed;             /* waits in a row that ended ready with no interrupt */

static int mine(void) { return irq.task && FindTask(NULL) == irq.task; }

static ULONG irq_wait(int strict)
{
    int lazy = tune.irq == IRQ_LAZY, r;
    /* Only where INTRQ was off until now is an old signal dropped. With it
     * on, the interrupt may be in before BSY goes (seen on a CF card: the
     * signal was cleared here, BSY still read as set, and the wait sat out
     * its 20 ms); a signal left from before costs one more look at most. */
    if (lazy) {
        SetSignal(0, irq.mask);
        (void)*irq.reg;                             /* nothing old in the board's latch */
        IDE_CTL = 0;                                /* INTRQ on: it comes at once if the drive is done */
    }
    /* done in the meantime? The alternate status leaves INTRQ alone. */
    if (!strict && !(IDE_CTL & ST_BSY)) r = 2;
    else r = is_sigwait(irq.mask, IRQ_WAIT_US);
    if (lazy) IDE_CTL = CTL_NIEN;
    if (r < 0) return is_pause(SPIN_POLLS);         /* not the driver task: a look every 250 us */
    if (r == 2) return 1;
    if (r == 1) { COUNT(tune.wakes++); irq_missed = 0; return 180; }
    COUNT(tune.late++);
    if (!(IDE_CTL & ST_BSY) && ++irq_missed >= 3) { /* ready, and nothing came: not on this port */
        tune.irq = IRQ_OFF;
        tune.irqlost = 1;
        IDE_CTL = CTL_NIEN;
    }
    return IRQ_WAIT_US / 14 * 10;
}

/* BSY clear: returns the status; 0xff = still busy after t. want = the
 * drive ends this wait with an interrupt (not every wait does: the first
 * data request of a write and the one for a packet come without) */
static UBYTE wait_busy(ULONG t, int want)
{
    ULONG n = 0, used = 0;
    int k, mode = want && mine() ? tune.irq : IRQ_OFF;
    UBYTE s;
    if (mode == IRQ_STRICT) used = irq_wait(1);
    if (mode < IRQ_ALWAYS) {
        for (k = 0; k < 256; k++)
            if (!((s = IDE(I_STAT)) & ST_BSY)) { COUNT(tune.spins += k); return s; }
        COUNT(tune.spins += 256);
    }
    while (used < t) {
        if (!((s = IDE(I_STAT)) & ST_BSY)) { COUNT(stats.polls += n); return s; }
        if (mode) mode = tune.irq;                  /* irq_wait may have given up */
        if (mode >= IRQ_ALWAYS || (mode == IRQ_LAZY && n >= SPIN_POLLS)) used += irq_wait(0);
        else used += is_pause(n);                   /* spins ~1 ms, then sleeps 250 us at a time */
        n++;
    }
    COUNT(stats.polls += n);
    COUNT(stats.timeouts++);
    return 0xff;
}
#define wait_ready(t) wait_busy(t, 0)
#define wait_irq(t)   wait_busy(t, 1)

/* The same where the drive has data to move. A CF card can take BSY away a
 * moment before it puts DRQ up (2 of 5000 reads on an A2000's: status $50,
 * DRQ at the next look), so "ready" with neither DRQ nor an error is looked
 * at again, for up to 20 ms. */
#define T_DRQ 14000
static UBYTE wait_data(ULONG t, int want)
{
    UBYTE s = wait_busy(t, want);
    ULONG n;
    for (n = 0; n < T_DRQ && s != 0xff && !(s & (ST_DRQ | ST_ERR | ST_DF)); n++) {
        if (!n) COUNT(stats.latedrq++);
        (void)CIA_PRA;
        s = wait_busy(t, 0);
    }
    return s;
}

/* A read that failed with data still waiting: the drive would give it to the
 * next command as its own. At most the 256 sectors of one command. */
static void drain(void)
{
    ULONG n, t = 0;
    UBYTE s;
    for (n = 0; n < 65536UL && t < T_PROBE; ) {
        s = IDE_CTL;
        if (s & ST_BSY) { (void)CIA_PRA; t++; continue; }
        if (!(s & ST_DRQ)) break;
        (void)IDE_DATA;
        if (!(++n & 255)) pause400();
    }
}

void ide_irq_off(void)
{
    ObtainSemaphore(&buslock);
    tune.irq = IRQ_OFF;
    IDE_CTL = CTL_NIEN;
    ReleaseSemaphore(&buslock);
}

static UBYTE select_drive(struct IDEUnit *un, UBYTE dev)
{
    if (irq.task && tune.irq >= IRQ_ALWAYS) {
        if (mine()) SetSignal(0, irq.mask);
        IDE_CTL = 0;
    } else
        IDE_CTL = CTL_NIEN;
    IDE(I_DEV) = (UBYTE)(0xa0 | (un->drive << 4) | dev);
    pause400();
    return wait_ready(T_BUSY);
}

static void set_sense(struct IDEUnit *un, UBYTE key, UBYTE asc, UBYTE ascq)
{
    un->skey = key; un->asc = asc; un->ascq = ascq;
}

/* an ATA command ended with ERR / DF / a timeout: sense for it. Error bit 6
 * is UNC on a read but WP (write protected, removable media) on a write;
 * bit 1 is NM (no media) */
static void ata_fail(struct IDEUnit *un, UBYTE s, int out)
{
    UBYTE e;
    if (s == 0xff) { set_sense(un, 0x04, 0x44, 0x00); return; }       /* HARDWARE ERROR: timeout */
    e = IDE(I_ERR);
    if (!out) drain();
    if ((e & 0x40) && out) set_sense(un, 0x07, 0x27, 0x00);            /* DATA PROTECT: the drive says WP */
    else if (e & 0x40) set_sense(un, 0x03, 0x11, 0x00);                /* uncorrectable read error */
    else if ((e & 0x02) && un->removable) set_sense(un, 0x02, 0x3a, 0x00);  /* NOT READY: no medium */
    else if (e & 0x10) set_sense(un, 0x05, 0x21, 0x00);                /* LBA out of range */
    else if (e & 0x04) set_sense(un, 0x0b, 0x00, 0x00);                /* aborted command */
    else               set_sense(un, 0x04, 0x00, 0x00);
}

/* ---- ATA: sectors of 512 bytes ------------------------------------------ */

/* the build for a 3.1 ROM leaves this out where a 68020 is certain: it moves words there itself, only slower */
#if !defined(IDE_SMALL) || defined(IDE_68000)
#define ODD(p) ((ULONG)(p) & 1)
/* a sector from or to an odd address: a 68000 cannot move words there (and a 68020 takes twice as long) */
static void odd_sector(UBYTE *buf, int out)
{
    static UWORD even[256];          /* under the bus lock */
    if (out) memcpy(even, buf, 512);
    if (out) ide_out(even, ide_base); else ide_in(even, ide_base);
    if (!out) memcpy(buf, even, 512);
}
#else
#define ODD(p) 0
#define odd_sector(p, out) ((void)0)
#endif

/* returns sectors moved; on a failure the sense is set */
static ULONG ata_xfer(struct IDEUnit *un, ULONG lba, ULONG nblk, UBYTE *buf, int out)
{
    ULONG done = 0, step = un->multi > 1 ? un->multi : 1;
#ifdef IDE_SMALL
#define get ide_in
#define put ide_out
#else
    void (*get)(APTR, volatile UBYTE *) = tune.xfer >= 1 ? ide_in : ide_in_w;
    void (*put)(const void *, volatile UBYTE *) = tune.xfer >= 2 ? ide_out_l : ide_out;
#endif
    while (nblk) {
        ULONG n = nblk > 256 ? 256 : nblk, i;
        int ext = un->lba48 && lba + n > 0x0fffffff;
        UBYTE s, cmd;
        if (ext) {
            s = select_drive(un, 0x40);
            if (s == 0xff) { ata_fail(un, s, out); break; }
            IDE(I_COUNT) = (UBYTE)(n >> 8);
            IDE(I_LBA0) = (UBYTE)(lba >> 24); IDE(I_LBA1) = 0; IDE(I_LBA2) = 0;
            IDE(I_COUNT) = (UBYTE)n;
            IDE(I_LBA0) = (UBYTE)lba; IDE(I_LBA1) = (UBYTE)(lba >> 8); IDE(I_LBA2) = (UBYTE)(lba >> 16);
            cmd = step > 1 ? (out ? 0x39 : 0x29) : (out ? 0x34 : 0x24);   /* ... MULTIPLE EXT : ... SECTORS EXT */
        } else if (un->lba) {
            s = select_drive(un, (UBYTE)(0x40 | ((lba >> 24) & 0x0f)));
            if (s == 0xff) { ata_fail(un, s, out); break; }
            IDE(I_COUNT) = (UBYTE)n;                    /* 256 -> 0 */
            IDE(I_LBA0) = (UBYTE)lba; IDE(I_LBA1) = (UBYTE)(lba >> 8); IDE(I_LBA2) = (UBYTE)(lba >> 16);
            cmd = step > 1 ? (out ? 0xc5 : 0xc4) : (out ? 0x30 : 0x20);
        } else {                                        /* an old drive: cylinder/head/sector */
            ULONG hs = (ULONG)un->heads * un->secs, c = lba / hs, r = lba % hs;
            s = select_drive(un, (UBYTE)(r / un->secs));
            if (s == 0xff) { ata_fail(un, s, out); break; }
            IDE(I_COUNT) = (UBYTE)n;
            IDE(I_LBA0) = (UBYTE)(r % un->secs + 1);
            IDE(I_LBA1) = (UBYTE)c; IDE(I_LBA2) = (UBYTE)(c >> 8);
            cmd = step > 1 ? (out ? 0xc5 : 0xc4) : (out ? 0x30 : 0x20);
        }
        IDE(I_CMD) = cmd;
        pause400();
        /* one wait per block of the drive's: a sector, or up to "multi" of
         * them after SET MULTIPLE MODE (the last block may be shorter) */
        for (i = 0; i < n; ) {
            ULONG k = n - i < step ? n - i : step;
            s = wait_data(T_BUSY, !(out && !i));   /* a write's first block: no interrupt */
            if (s == 0xff || (s & (ST_ERR | ST_DF)) || !(s & ST_DRQ)) { ata_fail(un, s, out); return done; }
            COUNT(tune.blocks++);
            i += k;
            do {
                if (ODD(buf)) odd_sector(buf, out);
                else if (out) put(buf, ide_base); else get(buf, ide_base);
                buf += 512;
                done++;
            } while (--k);
        }
        if (out) {
            s = wait_irq(T_BUSY);
            if (s == 0xff || (s & (ST_ERR | ST_DF))) { ata_fail(un, s, out); return done - n; }
        }
        lba += n;
        nblk -= n;
    }
    return done;
}

/* SET MULTIPLE MODE: n sectors per data block (a power of two, at most what
 * IDENTIFY word 47 allows); under 2, or refused: a sector at a time */
static void set_multi(struct IDEUnit *un, ULONG n)
{
    ULONG m = 1;
    UBYTE s;
    if (n > un->maxmulti) n = un->maxmulti;
    while (m * 2 <= n) m *= 2;
    un->multi = 0;
    if (m < 2) return;
    s = select_drive(un, 0);
    if (s == 0xff) return;
    IDE(I_COUNT) = (UBYTE)m;
    IDE(I_CMD) = 0xc6;
    pause400();
    s = wait_irq(T_BUSY);
    if (s != 0xff && !(s & (ST_ERR | ST_DF))) un->multi = (UBYTE)m;
}

/* IS_TUNE: set (t->set) and report how sectors are moved; the counters start again */
#ifndef IDE_SMALL
void ide_tune(struct ISTune *t)
{
    int k;
    ObtainSemaphore(&buslock);
    if (t->set) {
        tune.xfer = t->xfer;
        tune.irq = irq.task && t->irq <= IRQ_STRICT ? t->irq : IRQ_OFF;
        tune.irqlost = 0;
        irq_missed = 0;
        if (tune.irq < IRQ_ALWAYS) IDE_CTL = CTL_NIEN;
        for (k = 0; k < 2; k++)
            if (ide_unit[k].present && !ide_unit[k].atapi) set_multi(&ide_unit[k], t->multi[k]);
    }
    for (k = 0; k < 2; k++) { tune.multi[k] = ide_unit[k].multi; tune.maxmulti[k] = ide_unit[k].maxmulti; }
    tune.irqs = irq.count;
    *t = tune;
    irq.count = 0;
    tune.spins = tune.blocks = tune.wakes = tune.late = 0;
    ReleaseSemaphore(&buslock);
}
#endif

/* FLUSH CACHE (EXT), when IDENTIFY says the drive has it. 1 = done or
 * nothing to do; 0 = the cache did not reach the disk (a time-out, a device
 * fault, an error other than "command aborted" - a card that lists the
 * command and then refuses it has nothing to flush either) */
static int ata_flush(struct IDEUnit *un)
{
    UBYTE s;
    if (!un->flush) return 1;
    s = select_drive(un, 0);
    if (s == 0xff) return 0;
    IDE(I_CMD) = un->flush == 2 ? 0xea : 0xe7;
    pause400();
    s = wait_irq(T_BUSY);
    if (s == 0xff || (s & ST_DF)) return 0;
    if ((s & ST_ERR) && !(IDE(I_ERR) & 0x04)) return 0;
    return 1;
}

/* ---- ATA: the SCSI commands a file system / HDToolBox send -------------- */

static void put3(UBYTE *p, ULONG v) { p[0] = (UBYTE)(v >> 16); p[1] = (UBYTE)(v >> 8); p[2] = (UBYTE)v; }
static void put4(UBYTE *p, ULONG v) { p[0] = (UBYTE)(v >> 24); put3(p + 1, v); }

static int ata_scsi(struct IDEUnit *un, const UBYTE *c, UBYTE *data, ULONG len, int out, ULONG *actual)
{
    static UBYTE bounce[512];        /* the part of a sector that fits a short buffer (under the bus lock) */
    UBYTE tmp[64];                   /* MODE SENSE all pages: header 4 + descriptor 8 + 2 pages of 24 */
    ULONG lba, n, got, whole, rest;
    int i, wr;

    *actual = 0;
    /* data the drive would send to a caller that said write: refused */
    if (out && len && (c[0] == 0x03 || c[0] == 0x12 || c[0] == 0x25 || c[0] == 0x1a ||
                       c[0] == 0x08 || c[0] == 0x28))
        return IS_PHASE;
    switch (c[0]) {
    case 0x00: case 0x1b: case 0x1e: case 0x2f:     /* TEST UNIT READY, START STOP, PREVENT, VERIFY */
        break;
    case 0x03:                                       /* REQUEST SENSE */
        memset(tmp, 0, 18);
        tmp[0] = 0x70; tmp[2] = un->skey; tmp[7] = 10; tmp[12] = un->asc; tmp[13] = un->ascq;
        n = len < 18 ? len : 18;
        memcpy(data, tmp, n);
        *actual = n;
        set_sense(un, 0, 0, 0);
        return 0;
    case 0x12:                                       /* INQUIRY */
        if (c[1] & 1) goto illegal;                  /* no vital product data pages */
        memset(tmp, ' ', 36);
        tmp[0] = (c[1] & 0xe0) ? 0x7f : 0;           /* a LUN other than 0 (SCSI-2: in byte 1): not there */
        tmp[1] = un->removable ? 0x80 : 0; tmp[2] = 2; tmp[3] = 2; tmp[4] = 31;
        tmp[5] = tmp[6] = tmp[7] = 0;
        memcpy(tmp + 8, "ATA     ", 8);
        for (i = 0; i < 16 && un->model[i]; i++) tmp[16 + i] = un->model[i];
        for (i = 0; i < 4 && un->fw[i]; i++) tmp[32 + i] = un->fw[i];
        n = len < 36 ? len : 36;
        if (c[4] && n > c[4]) n = c[4];
        memcpy(data, tmp, n);
        *actual = n;
        break;
    case 0x25:                                       /* READ CAPACITY */
        put4(tmp, un->blocks - 1);
        put4(tmp + 4, 512);
        n = len < 8 ? len : 8;
        memcpy(data, tmp, n);
        *actual = n;
        break;
    case 0x1a: {                                     /* MODE SENSE (6): geometry pages 3 and 4 */
        int page = c[2] & 0x3f, o = 4;
        memset(tmp, 0, sizeof(tmp));
        if (page != 3 && page != 4 && page != 0x3f) goto illegal;
        if (!(c[1] & 0x08)) {                        /* a block descriptor */
            tmp[3] = 8;
            put3(tmp + o + 1, un->blocks > 0xffffff ? 0xffffff : un->blocks);
            put3(tmp + o + 5, 512);
            o += 8;
        }
        if (page == 3 || page == 0x3f) {
            tmp[o] = 0x03; tmp[o + 1] = 0x16;
            tmp[o + 10] = (UBYTE)(un->secs >> 8); tmp[o + 11] = (UBYTE)un->secs;
            tmp[o + 12] = 0x02; tmp[o + 13] = 0x00;  /* 512 bytes per sector */
            o += 0x18;
        }
        if (page == 4 || page == 0x3f) {
            if (o + 0x18 > (int)sizeof(tmp)) goto done_mode;
            tmp[o] = 0x04; tmp[o + 1] = 0x16;
            put3(tmp + o + 2, un->cyl);
            tmp[o + 5] = (UBYTE)un->heads;
            o += 0x18;
        }
    done_mode:
        tmp[0] = (UBYTE)(o - 1);
        n = len < (ULONG)o ? len : (ULONG)o;
        if (c[4] && n > c[4]) n = c[4];
        memcpy(data, tmp, n);
        *actual = n;
        break;
    }
    case 0x35:                                       /* SYNCHRONIZE CACHE */
        if (!ata_flush(un)) { set_sense(un, 0x04, 0x00, 0x00); return 2; }   /* HARDWARE ERROR: written data may be lost */
        break;
    case 0x08: case 0x0a:                            /* READ / WRITE (6) */
        lba = ((ULONG)(c[1] & 0x1f) << 16) | ((ULONG)c[2] << 8) | c[3];
        n = c[4] ? c[4] : 256;
        goto rw;
    case 0x28: case 0x2a:                            /* READ / WRITE (10) */
        lba = ((ULONG)c[2] << 24) | ((ULONG)c[3] << 16) | ((ULONG)c[4] << 8) | c[5];
        n = ((ULONG)c[7] << 8) | c[8];
    rw:
        if (lba >= un->blocks || n > un->blocks - lba) { set_sense(un, 0x05, 0x21, 0x00); return 2; }
        wr = c[0] == 0x0a || c[0] == 0x2a;
#ifdef IDE_NOWRITE                                   /* a first try on a card whose disk matters */
        /* dropped without a word: a refusal puts up the file system's requester, and the start waits for a click */
        if (wr) { TRACE("write dropped, block", lba); *actual = n * 512; return 0; }
#endif
        /* a write goes only with all of its sectors from the caller: with
         * SCSIF_READ, or a buffer shorter than the count, nothing is written */
        if (wr && n && (!out || n * 512 > len)) return IS_PHASE;
        whole = n; rest = 0;
        if (!wr && n * 512 > len) { whole = len / 512; rest = len % 512; }
        got = ata_xfer(un, lba, whole, data, wr);
        *actual = got * 512;
        if (got < whole) return 2;
        if (rest) {                                  /* a read into a buffer that ends inside a sector */
            if (ata_xfer(un, lba + whole, 1, bounce, 0) != 1) return 2;
            memcpy(data + got * 512, bounce, rest);
            *actual += rest;
        }
        break;
    default:
    illegal:
        set_sense(un, 0x05, 0x20, 0x00);             /* ILLEGAL REQUEST: invalid command */
        return 2;
    }
    return 0;
}

/* ---- ATAPI: the command block as a packet ------------------------------- */

#define T_PACKET 21000000            /* 30 s in CIA reads for a whole packet command - or the
                                      * opcode's own budget when that is longer (is_budget) */
#define T_JUNK   (1UL << 20)         /* at most 1 MB the caller has no room for, then the drive is reset */

/* BSY clear and DRQ, ERR or the status phase (interrupt reason I/O + C/D;
 * BSY can drop a moment before DRQ comes up for the data). Out of *left,
 * the command's budget. 0xff = out of time */
static UBYTE atapi_wait(ULONG *left)
{
    ULONG n = 0, used;
    int mode;
    UBYTE s;
    for (;;) {
        s = IDE(I_STAT);
        if (!(s & ST_BSY) && ((s & (ST_DRQ | ST_ERR)) || (IDE(I_COUNT) & 3) == 3)) {
            COUNT(stats.polls += n);
            return s;
        }
        mode = mine() ? tune.irq : IRQ_OFF;
        used = mode >= IRQ_ALWAYS || (mode == IRQ_LAZY && n >= SPIN_POLLS) ? irq_wait(0) : is_pause(n);
        n++;
        if (used >= *left) { *left = 0; COUNT(stats.polls += n); COUNT(stats.timeouts++); return 0xff; }
        *left -= used;
    }
}

/* DEVICE RESET: a packet device takes it with BSY or DRQ up - the way out
 * of a command that can't go on (or did not end in time) */
static void atapi_reset(void)
{
    IDE(I_CMD) = 0x08;
    pause400();
    wait_ready(T_BUSY);
}

static int atapi_cmd(struct IDEUnit *un, const UBYTE *cdb, int cdblen, UBYTE *data, ULONG len, int out,
                     ULONG *actual)
{
    UBYTE pkt[12];
    ULONG done = 0, junk = 0, left = T_PACKET;
    UBYTE s;
    int i, bad = 0;

    *actual = 0;
    if (is_budget(cdb[0]) > left) left = is_budget(cdb[0]);
    memset(pkt, 0, sizeof(pkt));
    memcpy(pkt, cdb, cdblen > 12 ? 12 : cdblen);
    s = select_drive(un, 0);
    if (s == 0xff) return IS_NODEV;
    IDE(I_FEAT) = 0;                                 /* PIO */
    IDE(I_LBA1) = 0xfe; IDE(I_LBA2) = 0xff;          /* up to 65534 bytes per DRQ */
    IDE(I_CMD) = 0xa0;                               /* PACKET */
    pause400();
    s = wait_data(T_PROBE, 0);
    if (s == 0xff || !(s & ST_DRQ)) return IS_NODEV;
    for (i = 0; i < 12; i += 2)
        IDE_DATA = (UWORD)((pkt[i] << 8) | pkt[i + 1]);
    /* The direction is the device's, from the interrupt reason (I/O = 1:
     * to the host), never the caller's flag. Every wait is out of the
     * command's one budget. */
    for (;;) {
        ULONG cnt, k;
        UBYTE ir;
        pause400();
        s = atapi_wait(&left);
        if (s == 0xff) { atapi_reset(); return IS_PHASE; }   /* out of time mid-command, not "no device" */
        if (!(s & ST_DRQ)) break;                    /* the status phase: the end */
        ir = IDE(I_COUNT) & 3;
        cnt = IDE(I_LBA1) | ((ULONG)IDE(I_LBA2) << 8);
        if (!cnt || (ir & 1)) { atapi_reset(); bad = 1; break; }   /* DRQ with no bytes, or for a packet again */
        if (!(ir & 2)) {
            /* the device wants data: only the caller's own bytes go - with
             * SCSIF_READ, or more than its buffer holds, the packet is aborted */
            if (!out || done > len || cnt > len - done) { atapi_reset(); bad = 1; break; }
            while (cnt >= 512) {
                if (ODD(data + done)) odd_sector(data + done, 1); else ide_out(data + done, ide_base);
                done += 512; cnt -= 512;
            }
            for (k = 0; k < cnt; k += 2) {
                UWORD w = (UWORD)(data[done] << 8);
                if (k + 1 < cnt) w |= data[done + 1];
                IDE_DATA = w;
                done += (k + 1 < cnt) ? 2 : 1;
            }
            continue;
        }
        if (out && len) {
            /* the device sends to a caller that said write: into a bit bucket, then an error */
            bad = 1;
            for (k = 0; k < cnt; k += 2) (void)IDE_DATA;
            junk += cnt;
            if (junk > T_JUNK) { atapi_reset(); break; }
            continue;
        }
        /* whole sectors straight through; the rest (and what is past our buffer, dropped) a word at a time */
        while (cnt >= 512 && done + 512 <= len) {
            if (ODD(data + done)) odd_sector(data + done, 0); else ide_in(data + done, ide_base);
            done += 512;
            cnt -= 512;
        }
        for (k = 0; k < cnt; k += 2) {
            UWORD w = IDE_DATA;
            if (done < len) data[done] = (UBYTE)(w >> 8);
            if (k + 1 < cnt && done + 1 < len) data[done + 1] = (UBYTE)w;
            done += (k + 1 < cnt) ? 2 : 1;
        }
        if (done > len && done - len > T_JUNK) { atapi_reset(); bad = 1; break; }
    }
    *actual = done < len ? done : len;
    if (bad) return IS_PHASE;
    return (s & ST_ERR) ? 2 : 0;                     /* CHECK CONDITION: REQUEST SENSE for the rest */
}

/* a SCSI command for a drive on the port; the status (0, 2) or IS_NODEV / IS_PHASE */
int ide_cmd(struct IDEUnit *un, const UBYTE *cdb, int cdblen, UBYTE *data, ULONG len, int out, ULONG *actual)
{
    int st;
    ObtainSemaphore(&buslock);
    COUNT(stats.cmds++);
    st = un->atapi ? atapi_cmd(un, cdb, cdblen, data, len, out, actual) : ata_scsi(un, cdb, data, len, out, actual);
    ReleaseSemaphore(&buslock);
    return st;
}

/* ---- finding the drives ------------------------------------------------- */

/* an IDENTIFY string, from the words as ATA defines them (first character
 * in the high byte); through the port every word arrives byte-swapped */
static void idstr(char *d, const UWORD *w, int words)
{
    int i, n = words * 2;
    for (i = 0; i < words; i++) { d[2 * i] = (char)(w[i] >> 8); d[2 * i + 1] = (char)w[i]; }
    d[n] = 0;
    while (n > 0 && (d[n - 1] == ' ' || d[n - 1] == 0)) d[--n] = 0;
}

/* Is anything there (look.h)? An empty port costs three looks 10 ms apart:
 * three, so that a drive whose status changes during one look (the end of
 * its spin-up) is not taken for a bus that moves. Only a drive that shows
 * a steady BSY is waited for, and the wait ends as soon as the port stops
 * looking like one. */
static int drive_there(struct IDEUnit *un, struct ISProbe *p)
{
    UBYTE v = LOOK_FLOAT;
    ULONG ms = 0;
    int i;

    TRACE("there: drive", un->drive);
    IDE_CTL = CTL_NIEN;
    TRACE("nIEN written", ide_base);
    for (i = 0; i < 3; i++) {
        v = ide_look(ide_base, un->drive, i ? &p->last : &p->first);
        if (!i) p->last = p->first;
        p->looks++;
        TRACE("look", v);
        if (v >= LOOK_BUSY) break;
        is_sleep(10000);
        TRACE("slept", ms);
        ms += 10;
    }
    while (v == LOOK_BUSY && ms < SPINUP_MS) {
        is_sleep(100000);
        ms += 100;
        v = ide_look(ide_base, un->drive, &p->last);
        if (p->looks < 255) p->looks++;
    }
    p->waited_ms = (UWORD)ms;
    if (v == LOOK_BUSY) { p->result = RES_STUCK; return 0; }
    if (v < LOOK_BUSY) { p->result = RES_NONE; return 0; }
    return 1;
}

static int ide_probe(struct IDEUnit *un, struct ISProbe *p)
{
    static UWORD id[256];
    UBYTE s;
    int i;

    if (!drive_there(un, p)) return 0;
    TRACE("probe: there, status", IDE_CTL);
    p->result = RES_SILENT;
    IDE_CTL = CTL_NIEN;
    IDE(I_DEV) = (UBYTE)(0xa0 | (un->drive << 4));
    pause400();
    s = wait_ready(T_PROBE);
    if (s == 0xff) return 0;
    IDE(I_COUNT) = 0x55; IDE(I_LBA0) = 0xaa;
    if (IDE(I_COUNT) != 0x55 || IDE(I_LBA0) != 0xaa) return 0;
    TRACE("probe: identify", IDE_CTL);
    IDE(I_CMD) = 0xec;                               /* IDENTIFY DEVICE */
    pause400();
    s = wait_data(T_BUSY, 0);
    TRACE("probe: answer", s);
    p->status = s; p->error = IDE(I_ERR);
    if (s == 0xff) return 0;
    if (!(s & ST_DRQ)) {
        if (IDE(I_LBA1) != 0x14 || IDE(I_LBA2) != 0xeb)
            return 0;                                /* no drive answers (the master does not for an absent slave) */
        un->atapi = 1;
        IDE(I_CMD) = 0xa1;                           /* IDENTIFY PACKET DEVICE */
        pause400();
        s = wait_data(T_BUSY, 0);
        p->status = s; p->error = IDE(I_ERR);
        if (s == 0xff || !(s & ST_DRQ)) return 0;
    }
    for (i = 0; i < 256; i++) id[i] = IDE_DATA;
    TRACE("probe: read, word 0 and 60", (ULONG)id[0] << 16 | id[60]);
    wait_ready(T_PROBE);
    for (i = 0; i < 256; i++) id[i] = (UWORD)((id[i] << 8) | (id[i] >> 8));
    idstr(un->model, id + 27, 20);
    idstr(un->fw, id + 23, 4);
    un->removable = (id[0] & 0x80) != 0;
    if (un->atapi) {
        un->devtype = (UBYTE)((id[0] >> 8) & 0x1f);
        un->blocks = 0;                              /* READ CAPACITY, from the device */
        un->bsize = 0;
        p->result = RES_ATAPI;
        return 1;
    }
    un->devtype = 0;
    un->bsize = 512;
    un->cyl = id[1]; un->heads = id[3]; un->secs = id[6];
    un->lba = (id[49] & 0x0200) != 0;
    un->lba48 = (id[83] & 0xc400) == 0x4400;
    if ((id[83] & 0xc000) == 0x4000)                 /* word 83 valid: bit 12 FLUSH CACHE, bit 13 FLUSH CACHE EXT */
        un->flush = (id[83] & 0x2000) ? 2 : (id[83] & 0x1000) ? 1 : 0;
    if (un->lba48)
        un->blocks = (id[102] || id[103]) ? 0xffffffffUL : ((ULONG)id[101] << 16) | id[100];
    else if (un->lba)
        un->blocks = ((ULONG)id[61] << 16) | id[60];
    else
        un->blocks = (ULONG)un->cyl * un->heads * un->secs;
    if (!un->heads || !un->secs) { un->heads = 16; un->secs = 63; }
    if (un->lba) {                                   /* geometry for HDToolBox: from the size */
        ULONG c = un->blocks / ((ULONG)un->heads * un->secs);
        un->cyl = c > 0xffff ? 0xffff : (UWORD)c;
    }
    if (!(un->blocks != 0 && (un->lba || (un->cyl && un->heads && un->secs)))) return 0;
    un->maxmulti = (UBYTE)id[47];                    /* sectors per block for READ/WRITE MULTIPLE, 0 = none */
    set_multi(un, un->maxmulti);
    p->result = RES_ATA;
    return 1;
}

#ifdef IDE_68000
/* exec's ReadGayle(): 0 = there is none (3.1's exec has it, 2.x does not) */
static ULONG gayle(void)
{
    register ULONG d0 __asm("d0");
    register struct ExecBase *a6 __asm("a6") = SysBase;
    if (SysBase->LibNode.lib_Version < 39) return 1;
    __asm volatile("jsr -816(%%a6)" : "=r"(d0) : "r"(a6) : "d1", "a0", "a1", "cc", "memory");
    return d0;
}
/* a machine that cannot have the port. With a 68020 or better an accelerator may bring one without a Gayle */
int ide_none(void) { return !(SysBase->AttnFlags & AFF_68020) && !gayle(); }
#endif

/* both drives, once, from the driver task */
void ide_scan(void)
{
    int k;
    int there = 1;
    ObtainSemaphore(&buslock);
    memset(&diag, 0, sizeof(diag));
#ifdef IDE_68000
    /* An A500 or A2000 as it was built has no such port, and what is at these addresses nobody has promised: Gayle
     * is asked for first. With a 68020 or better an accelerator may have a port without a Gayle: looked at as ever */
    if (ide_none()) there = 0;
#endif
#ifdef IDE_TF
    /* The accelerator's port if a drive answers there, else the motherboard's.
     * One of the two: units 0 and 1 are the same drives at every start. */
    if (SysBase->AttnFlags & AFF_68020) {            /* these cards have a 68030 */
        struct IDELook l;
        int i;
        ide_base = (volatile UBYTE *)BASE_TF1230;
        TRACE("tf: alternate status", IDE_CTL);
        TRACE("tf: intena", TF_INTENA);
        IDE_CTL = CTL_NIEN;
        TRACE("tf: nIEN written", IDE_CTL);
        for (i = 0; i < 3; i++) {
            UBYTE v = ide_look(ide_base, 0, &l);
            TRACE("tf: look", v);
            TRACE("tf: status", (ULONG)l.v[0][0] << 24 | (ULONG)l.v[0][1] << 16 | (ULONG)l.v[0][2] << 8 | l.v[0][3]);
            TRACE("tf: error", (ULONG)l.v[1][0] << 24 | (ULONG)l.v[1][1] << 16 | (ULONG)l.v[1][2] << 8 | l.v[1][3]);
            TRACE("tf: cylinder", (ULONG)l.v[2][0] << 24 | (ULONG)l.v[2][1] << 16 | (ULONG)l.v[2][2] << 8 | l.v[2][3]);
            TRACE("tf: drive/head", l.devhead);
            if (v >= LOOK_BUSY) break;
            is_sleep(10000);
        }
        if (i < 3) TF_INTENA = 0;                    /* polled, like the Gayle port */
        else ide_base = (volatile UBYTE *)BASE_GAYLE;
        TRACE("port", ide_base);
    }
#endif
    diag.base = (ULONG)ide_base;
    for (k = 0; k < 2; k++) {
        struct IDEUnit *un = &ide_unit[k];
        memset(un, 0, sizeof(*un));
        un->drive = (UBYTE)k;
        un->u.unit_MsgPort.mp_Node.ln_Type = NT_MSGPORT;
        un->u.unit_MsgPort.mp_Flags = PA_IGNORE;
        IS_NEWLIST(&un->u.unit_MsgPort.mp_MsgList);
        IS_NEWLIST(&un->chgints);
        if (!there) continue;
        un->present = (UBYTE)ide_probe(un, &diag.p[k]);
        /* At boot, a master that is not there gets one more look a quarter
         * of a second later: a drive that has just been powered up may not
         * drive the bus yet, and nothing boots without it. */
        if (rom_boot && !k && diag.p[0].result == RES_NONE) {
            is_sleep(250000);
            memset(&diag.p[0], 0, sizeof(diag.p[0]));
            un->present = (UBYTE)ide_probe(un, &diag.p[0]);
            diag.p[0].waited_ms += 250;
        }
    }
    TRACE("scan done", ide_unit[0].present | ide_unit[1].present << 1);
    /* leave the master selected, as after a reset */
    if (there) IDE(I_DEV) = 0xa0;
    ReleaseSemaphore(&buslock);
}
