/*
 * idespeed - how fast does IDESCSI move data, and which way is fastest?
 * Part of IDESCSI. GPL-3.0-only, see LICENSE.
 *
 *   idespeed [UNIT] [MB] [BLOCK] [LONG] [WRITE] [IRQ]
 *   idespeed SETIRQ=n      0 off, 1 in long waits, 2 always, 3 strict; stays until the next boot
 *
 * Reads MB megabytes (default 4) from block BLOCK (default 2048) of the unit
 * (default 0) once per way of moving sectors - a sector per wait or the
 * drive's most (READ MULTIPLE), and with LONG also long-word moves - and
 * compares every pass with the first. WRITE also writes the same data back
 * each way and reads it back the plain way: nothing changes on the disk
 * unless a way of writing is broken; then the data is put back the plain way.
 * IRQ then reads (and with WRITE writes) once per way of using the drive's
 * interrupt: not at all, in long waits only, for every wait, and for every
 * wait without a look at the drive first.
 * The driver's setting is as it was afterwards.
 */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <devices/trackdisk.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dev/idescsi.h"

#define MB 1048576UL

struct Device *TimerBase;
static struct IOStdReq *io, *dio;
static ULONG efreq;
static struct ISTune counted;       /* the driver's counters for the pass just timed */

static ULONG now(void)
{
    struct EClockVal ev;
    efreq = ReadEClock(&ev);
    return ev.ev_lo;
}

static int do_tune(struct ISTune *t)
{
    dio->io_Command = IS_TUNE; dio->io_Data = t; dio->io_Length = sizeof(*t);
    return DoIO((struct IORequest *)dio) == 0 && dio->io_Actual == sizeof(*t);
}

static int irqmode = -1;            /* -1 = as the driver has it */
static const char *const irqname[4] = { "off", "in long waits", "always", "strict" };

static int set(int xfer, int multi, int unit)
{
    struct ISTune t;
    memset(&t, 0, sizeof(t));
    if (!do_tune(&t)) return 0;
    t.set = 1; t.xfer = (UBYTE)xfer; t.multi[unit] = (UBYTE)multi;
    if (irqmode >= 0) t.irq = (UBYTE)irqmode;
    return do_tune(&t);
}

/* MB megabytes from / to block, a megabyte per request; the ticks, 0 = failed */
static ULONG pass(int cmd, ULONG block, ULONG mb, UBYTE *buf, int same)
{
    ULONG k, t0 = now(), t;
    for (k = 0; k < mb; k++) {
        io->io_Command = cmd; io->io_Data = same ? buf : buf + k * MB; io->io_Length = MB;
        io->io_Offset = (block + k * 2048) << 9; io->io_Actual = (block + k * 2048) >> 23;
        if (DoIO((struct IORequest *)io) != 0 || io->io_Actual != MB) {
            printf("  request %lu failed: io_Error %d, %lu bytes\n", (unsigned long)k, io->io_Error,
                   (unsigned long)io->io_Actual);
            return 0;
        }
    }
    t = now() - t0;
    return t ? t : 1;
}

static void show(const char *what, int xfer, int multi, ULONG mb, ULONG ticks, const char *verdict)
{
    struct ISTune t = counted;
    ULONG kbs = (ULONG)((unsigned long long)mb * 1024 * efreq / ticks);
    ULONG ms = (ULONG)((unsigned long long)ticks * 1000 / efreq);
    printf("%-5s %-5s %3d sector%s per wait: %5lu KB/s (%lu ms), %lu waits, %lu busy reads  %s\n", what,
           xfer ? "longs" : "words", multi ? multi : 1, multi > 1 ? "s" : " ", (unsigned long)kbs,
           (unsigned long)ms, (unsigned long)t.blocks, (unsigned long)t.spins, verdict);
    if (irqmode >= 0)
        printf("      interrupts %s: %lu taken, %lu waits ended by one, %lu ran out of time%s\n", irqname[irqmode],
               (unsigned long)t.irqs, (unsigned long)t.wakes, (unsigned long)t.late,
               t.irqlost ? "  SWITCHED OFF BY THE DRIVER" : t.irq != irqmode ? "  (the driver did not take it)" : "");
}

int main(int argc, char **argv)
{
    ULONG unit = 0, mb = 4, block = 2048, k, ticks;
    int uselong = 0, wr = 0, i, n = 0, rc = 20, m, x, bad = 0, useirq = 0, q, setirq = -1;
    struct MsgPort *mp;
    struct timerequest *tr;
    struct ISTune was;
    UBYTE *orig = NULL, *buf = NULL;
    int ways[2] = { 0, 0 };

    for (i = 1; i < argc; i++) {
        if (!stricmp(argv[i], "LONG")) uselong = 1;
        else if (!stricmp(argv[i], "WRITE")) wr = 1;
        else if (!stricmp(argv[i], "IRQ")) useirq = 1;
        else if (!strnicmp(argv[i], "SETIRQ=", 7)) setirq = atoi(argv[i] + 7) & 3;
        else if (n == 0) { unit = strtoul(argv[i], NULL, 10); n++; }
        else if (n == 1) { mb = strtoul(argv[i], NULL, 10); n++; }
        else { block = strtoul(argv[i], NULL, 10); n++; }
    }
    if (unit > 1 || !mb || mb > 64) { printf("idespeed [UNIT 0|1] [MB 1-64] [BLOCK] [LONG] [WRITE] [IRQ]\n"); return 20; }
    if (!(mp = CreateMsgPort())) return 20;
    io = (struct IOStdReq *)CreateIORequest(mp, sizeof(*io));
    dio = (struct IOStdReq *)CreateIORequest(mp, sizeof(*dio));
    tr = (struct timerequest *)CreateIORequest(mp, sizeof(*tr));
    if (!io || !dio || !tr) return 20;
    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK, (struct IORequest *)tr, 0) != 0) return 20;
    TimerBase = tr->tr_node.io_Device;
    if (OpenDevice((STRPTR)"scsi.device", DIAG_UNIT, (struct IORequest *)dio, 0) != 0) {
        printf("scsi.device's diagnostic unit does not open: not IDESCSI\n");
        goto out0;
    }
    memset(&was, 0, sizeof(was));
    if (!do_tune(&was)) { printf("no IS_TUNE: this IDESCSI is not 48.4 or later\n"); goto out1; }
    if (setirq >= 0) {                  /* SETIRQ=n: just that, and it stays */
        was.set = 1; was.irq = (UBYTE)setirq;
        do_tune(&was);
        printf("interrupts: %s\n", irqname[was.irq & 3]);
        rc = was.irq == setirq ? 0 : 5;
        goto out1;
    }
    if (OpenDevice((STRPTR)"scsi.device", unit, (struct IORequest *)io, 0) != 0) {
        printf("unit %lu does not open: error %d\n", (unsigned long)unit, io->io_Error);
        goto out1;
    }
    orig = AllocMem(mb * MB, MEMF_PUBLIC);
    buf = AllocMem(MB, MEMF_PUBLIC);
    if (!orig || !buf) { printf("no memory for %lu MB\n", (unsigned long)(mb + 1)); goto out2; }
    printf("%s", (char *)io->io_Device->dd_Library.lib_IdString);
    printf("unit %lu, %lu MB from block %lu; the drive takes %d sector(s) per wait, %d in use, %s moves\n",
           (unsigned long)unit, (unsigned long)mb, (unsigned long)block, was.maxmulti[unit], was.multi[unit],
           was.xfer ? "long" : "word");
    printf("interrupts: %s%s\n", irqname[was.irq & 3], was.irqlost ? " (switched off by the driver)" : "");
    printf("buffers at $%08lx and $%08lx\n", (unsigned long)orig, (unsigned long)buf);

    /* the reference: the plain way */
    if (!set(0, 0, unit) || !pass(TD_READ64, block, mb, orig, 0)) goto restore;
    ways[0] = 0; ways[1] = was.maxmulti[unit] > 1 ? was.maxmulti[unit] : -1;
    for (x = 0; x <= uselong && !bad; x++)
        for (m = 0; m < 2 && !bad; m++) {
            if (ways[m] < 0) continue;
            if (!set(x, ways[m], unit)) goto restore;
            ticks = 0;
            for (k = 0; k < mb; k++) {
                ULONG t = pass(TD_READ64, block + k * 2048, 1, buf, 1);
                if (!t) goto restore;
                ticks += t;
                if (memcmp(buf, orig + k * MB, MB)) { bad = 1; break; }
            }
            memset(&counted, 0, sizeof(counted));
            do_tune(&counted);
            show("read", x, ways[m], mb, ticks ? ticks : 1, bad ? "DATA DIFFERS" : "same data");
        }
    for (x = 0; wr && x <= uselong && !bad; x++)
        for (m = 0; m < 2 && !bad; m++) {
            if (ways[m] < 0) continue;
            if (!set(x ? 2 : 0, ways[m], unit)) goto restore;
            ticks = pass(TD_WRITE64, block, mb, orig, 0);
            memset(&counted, 0, sizeof(counted));
            do_tune(&counted);
            set(0, 0, unit);
            if (!ticks) { bad = 1; break; }
            for (k = 0; k < mb; k++) {
                if (!pass(TD_READ64, block + k * 2048, 1, buf, 1)) goto restore;
                if (memcmp(buf, orig + k * MB, MB)) { bad = 1; break; }
            }
            show("write", x, ways[m], mb, ticks, bad ? "READS BACK DIFFERENT" : "reads back the same");
        }
    /* the same once per way of using the interrupt: words, the drive's most sectors */
    for (q = 0; useirq && q <= 3 && !bad; q++) {
        int mm = was.maxmulti[unit] > 1 ? was.maxmulti[unit] : 0;
        irqmode = q;
        if (!set(0, mm, unit)) goto restore;
        ticks = 0;
        for (k = 0; k < mb; k++) {
            ULONG t = pass(TD_READ64, block + k * 2048, 1, buf, 1);
            if (!t) goto restore;
            ticks += t;
            if (memcmp(buf, orig + k * MB, MB)) { bad = 1; break; }
        }
        memset(&counted, 0, sizeof(counted));
        do_tune(&counted);
        show("read", 0, mm, mb, ticks ? ticks : 1, bad ? "DATA DIFFERS" : "same data");
        if (!wr || bad) continue;
        ticks = pass(TD_WRITE64, block, mb, orig, 0);
        memset(&counted, 0, sizeof(counted));
        do_tune(&counted);
        if (!ticks) { bad = 1; break; }
        for (k = 0; k < mb; k++) {
            if (!pass(TD_READ64, block + k * 2048, 1, buf, 1)) goto restore;
            if (memcmp(buf, orig + k * MB, MB)) { bad = 1; break; }
        }
        show("write", 0, mm, mb, ticks, bad ? "READS BACK DIFFERENT" : "reads back the same");
    }
    irqmode = -1;
    if (bad && wr) {
        set(0, 0, unit);
        printf("putting the data back the plain way: %s\n", pass(TD_WRITE64, block, mb, orig, 0) ? "written" : "FAILED");
    }
    rc = bad ? 10 : 0;
restore:
    was.set = 1;
    do_tune(&was);
out2:
    if (buf) FreeMem(buf, MB);
    if (orig) FreeMem(orig, mb * MB);
    CloseDevice((struct IORequest *)io);
out1:
    CloseDevice((struct IORequest *)dio);
out0:
    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)dio);
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(mp);
    return rc;
}
