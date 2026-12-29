/*
 * IDESCSI - a scsi.device for the motherboard IDE port (A4000; A600/A1200).
 * What device.c (the exec device) and ata.c (the port) share.
 * GPL-3.0-only, see LICENSE.
 */
#ifndef IDESCSI_H
#define IDESCSI_H

#include <exec/types.h>
#include <exec/devices.h>
#include <exec/io.h>
#include <exec/lists.h>
#include <exec/semaphores.h>
#include "look.h"

/* make TRACE=1: the boot's steps on the debug serial port (exec's RawPutChar;
 * a TF4060 sends it to its Pi, /run/a314d/serial.log there) */
#ifdef IDESCSI_TRACE
void is_trace(const char *what, ULONG value);
#define TRACE(s, v) is_trace(s, (ULONG)(v))
#else
#define TRACE(s, v) do { } while (0)
#endif

#define REG(r, decl) register decl __asm(#r)

#define CIA_PRA     (*(volatile UBYTE *)0xBFE001UL)   /* a read takes about 1.4 us on every CPU */

/* the port: the data register, the byte registers at + n * 4 + 2, device
 * control / alternate status at + $101A (the same layout on both boards) */
#define BASE_A4000  0xDD2020UL
#define BASE_GAYLE  0xDA2000UL
/* The IDE port of a TerribleFire TF1230/TF1232 (an A1200's accelerator): the
 * same registers at the same distances, in a part of Gayle's range that the
 * motherboard leaves alone. Its interrupt enable is TF_INTENA, bit 7. */
#define BASE_TF1230 0xDA4000UL
#define TF_INTENA   (*(volatile UBYTE *)0xDAE000UL)

/* a command's result besides a status byte: no drive answered, or the data
 * went against the caller's direction / past its buffer / ran out of time */
#define IS_NODEV    (-1)
#define IS_PHASE    (-2)

/* opens with no drive behind it, for IS_STATS, IS_DIAG, IS_BOOT and IS_TUNE only. An
 * odd number on purpose: test tools open units like 999 and expect a refusal
 * (devsoak's open-bad-unit check found the first choice, 999). */
#define DIAG_UNIT   0x49445343UL    /* 'IDSC' */

struct IDEUnit {
    struct Unit u;
    UBYTE drive;                     /* 0 master, 1 slave */
    UBYTE present;
    UBYTE atapi;                     /* packet commands = SCSI command blocks */
    UBYTE removable, devtype;
    UBYTE flush;                     /* FLUSH CACHE from IDENTIFY word 83 (1 = $E7, 2 = EXT $EA), 0 = none */
    UBYTE wp;                        /* write protected (TD_PROTSTATUS) */
    UBYTE lba, lba48;
    UBYTE multi, maxmulti;           /* sectors per data block: in use (0 = one), and the drive's most */
    UBYTE medium;                    /* the last poll: 0 unknown, 1 a medium in, 2 none */
    UBYTE quiet;                     /* polls left in which an attention alone is not a new change */
    UBYTE skey, asc, ascq;           /* sense of the last ATA command */
    ULONG blocks, bsize;             /* 0 = not read yet, or no medium */
    ULONG changes;
    struct List chgints;             /* pending TD_ADDCHANGEINT requests (io_Data = the Interrupt) */
    UWORD cyl, heads, secs;
    char model[41], fw[9];
};

/* an empty exec list (no NewList() without amiga.lib) */
#define IS_NEWLIST(l) do { (l)->lh_Head = (struct Node *)&(l)->lh_Tail; (l)->lh_Tail = NULL; \
                           (l)->lh_TailPred = (struct Node *)&(l)->lh_Head; } while (0)

/* IS_STATS ($7FF0): request statistics; io_Length 0 just clears them */
#define IS_STATS 0x7ff0
struct ISStats {
    ULONG reads, writes, rbytes, wbytes, cmds;
    ULONG size[8];       /* requests by size: <=512, <=2K, <=8K, <=32K, <=64K, <=128K, <=512K, more */
    ULONG polls;         /* wait-loop polls (each ~1.4 us) */
    ULONG timeouts;
    ULONG sleeps;        /* 250 us timer sleeps inside waits */
    ULONG latedrq;       /* BSY went before DRQ came (48.7) */
};

/* IS_DIAG ($7FF2): what the scan of the port saw */
#define IS_DIAG 0x7ff2
#define RES_NONE    0    /* nothing drives the bus */
#define RES_STUCK   1    /* busy for the whole spin-up time */
#define RES_SILENT  2    /* registers answer, IDENTIFY does not (a master answering for an absent slave) */
#define RES_ATA     3
#define RES_ATAPI   4
struct ISProbe {
    struct IDELook first, last;      /* the first look and the last one */
    UBYTE looks;                     /* how many */
    UBYTE result;
    UWORD waited_ms;                 /* slept between looks / for BSY */
    UBYTE status, error;             /* after IDENTIFY, or at the end */
    UWORD pad;
};
struct ISDiag {
    ULONG base;
    struct ISProbe p[2];
};

/* IS_BOOT ($7FF3): what the boot-time mount did (all 0: loaded from disk) */
#define IS_BOOT 0x7ff3
struct ISBoot {
    ULONG step;          /* 9 = skipped (left mouse button), 5 = done */
    LONG  rdb[2];        /* per drive: partitions mounted, -1 = no RDB, -2 = no drive */
    ULONG mounted;
    ULONG nodes;         /* boot nodes of ours made ready for strap */
    ULONG node_type;     /* the first one's ln_Type as AddBootNode left it, + $100 */
};

/* IS_TUNE ($7FF4): how sectors are moved. set = 1 changes it; the answer is
 * what is in use, with the counters since the last IS_TUNE */
#define IS_TUNE 0x7ff4
struct ISTune {
    UBYTE set;
    UBYTE xfer;          /* 0 = words, 1 = reads as long words (the default), 2 = writes too (froze an A1200) */
    UBYTE multi[2];      /* per drive: sectors per data block (READ/WRITE MULTIPLE), 0 = one */
    UBYTE maxmulti[2];   /* the most each drive takes (IDENTIFY word 47) */
    UBYTE irq;           /* IRQ_OFF ... IRQ_STRICT */
    UBYTE irqlost;       /* 1 = switched off by the driver: waits kept ending without an interrupt */
    ULONG spins;         /* status reads that found BSY */
    ULONG blocks;        /* data blocks waited for */
    ULONG irqs;          /* interrupts taken from the port */
    ULONG wakes;         /* waits an interrupt ended */
    ULONG late;          /* waits that ran out of time (IRQ_WAIT_US) and looked for themselves */
};

/* The drive's interrupt. Polling is always underneath: a wait for an
 * interrupt has a time limit, and three in a row that end with the drive
 * ready and no interrupt switch it off.
 *   IRQ_LAZY    (the default) the drive's INTRQ stays off (nIEN) while a
 *               wait is short; after about a millisecond of looking it is
 *               switched on and the task sleeps until it comes
 *   IRQ_ALWAYS  INTRQ on for every command, every wait that expects one sleeps
 *   IRQ_STRICT  and does not look at the status before it: a test of the path */
#define IRQ_OFF     0
#define IRQ_LAZY    1
#define IRQ_ALWAYS  2
#define IRQ_STRICT  3
#define IRQ_WAIT_US 20000

/* what the interrupt server works with (start.S has the offsets) */
struct ISIrq {
    volatile UBYTE *reg;     /*  0: bit 7 = the port's interrupt (A4000: $DD3020; reading clears it) */
    volatile UBYTE *stat;    /*  4: the drive's status register: reading takes INTRQ back */
    struct Task *task;       /*  8: who to wake, NULL = nobody */
    ULONG mask;              /* 12 */
    ULONG count;             /* 16 */
};
extern struct ISIrq irq;
ULONG is_intserver(void);    /* start.S */

#define IRQ_A4000   0xDD3020UL
#define SPIN_POLLS  700      /* CIA reads (~1 ms) before a wait sleeps */

extern struct ExecBase *SysBase;
extern struct SignalSemaphore buslock;
/* IDE_SMALL: the build for a ROM where room is short. No statistics, no IS_STATS, IS_TUNE, IS_DIAG, IS_BOOT for the tools */
#ifdef IDE_SMALL
#define COUNT(x) do { } while (0)
#else
#define COUNT(x) x
#endif

extern struct ISStats stats;
extern struct ISDiag diag;
extern struct ISTune tune;
extern volatile UBYTE *ide_base;
extern UBYTE rom_boot;           /* 1 = started from the ROM, at boot */
extern struct IDEUnit ide_unit[2];

#ifdef IDESCSI_DEVICE          /* the device has its own; a tool has libnix */
void *memcpy(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
#endif

/* device.c */
ULONG is_pause(ULONG spins);       /* one wait step: a CIA read, or a 250 us sleep; the budget used, in CIA reads */
void  is_sleep(ULONG us);
int   is_sigwait(ULONG mask, ULONG us);   /* 1 = a signal of mask, 0 = the time is up, -1 = can't sleep here */
ULONG is_budget(UBYTE op);         /* how long a packet command may take, in CIA reads */

/* ata.c */
int ide_none(void);
void ide_scan(void);
void ide_tune(struct ISTune *t);
void ide_irq_off(void);
int  ide_cmd(struct IDEUnit *un, const UBYTE *cdb, int cdblen, UBYTE *data, ULONG len, int out,
             ULONG *actual);

/* start.S */
void ide_in(APTR p, volatile UBYTE *port);       /* one 512-byte sector from the data register */
void ide_out(const void *p, volatile UBYTE *port);
void ide_in_w(APTR p, volatile UBYTE *port);     /* for idespeed: reads by the word, writes by the long */
void ide_out_l(const void *p, volatile UBYTE *port);

#endif
