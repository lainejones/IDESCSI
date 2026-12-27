/*
 * IDESCSI - is there a drive on the port? Shared by the driver (ata.c) and
 * tools/ideprobe. GPL-3.0-only, see LICENSE.
 *
 * The test does not expect any particular value from an empty port. It asks
 * whether the values read depend on the drive or on what the CPU did last:
 *
 *   - status, error and cylinder-low are each read four times: after two
 *     different writes to the drive/head register, and with two different
 *     opcodes following the read (peek.S).
 *   - A drive answers each register with the same value all four times:
 *     none of the three depends on the low bits of drive/head.
 *   - An undriven bus gives back the written byte or the fetched opcode, so
 *     the values move with the test. Lines pulled up or down by a terminator
 *     plug or the board stay put, the others still move.
 *   - A bus pulled to one fixed value on every line reads the same in all
 *     twelve reads. A value with bit 7 clear is not a drive (a busy
 *     drive has bit 7 set; a ready one never has status = error = cylinder).
 *
 *   - A status of $FF all four times is no drive, whatever the others say:
 *     pulled-up lines, not a busy drive.
 *
 * What is left: all twelve reads the same, bit 7 set, not $FF. That is a
 * drive that answers every register with its busy status - or a bus pulled
 * to such a value, which this test cannot tell apart.
 */
#ifndef IDESCSI_LOOK_H
#define IDESCSI_LOOK_H

#define LOOK_FLOAT 0        /* the values follow the test: nothing drives the bus */
#define LOOK_CONST 1        /* one fixed value everywhere, and not a busy status */
#define LOOK_BUSY  2        /* a drive with BSY up (or see above) */
#define LOOK_DRIVE 3        /* registers that answer */

struct IDELook {
    UBYTE v[3][4];          /* status, error, cylinder low x (write 1, write 2) x (opcode a, opcode b) */
    UBYTE verdict;
    UBYTE devhead;          /* drive/head read back at the end */
};

UBYTE ide_peek_a(volatile UBYTE *reg, volatile UBYTE *devhead, ULONG value);
UBYTE ide_peek_b(volatile UBYTE *reg, volatile UBYTE *devhead, ULONG value);

/* base = the data register; the byte registers are at base + n * 4 + 2 */
static __attribute__((unused)) UBYTE ide_look(volatile UBYTE *base, int drive, struct IDELook *r)
{
    static const UBYTE pat[2] = { 0x05, 0x4a };
    static const UBYTE regno[3] = { 7, 1, 4 };
    volatile UBYTE *dh = base + 6 * 4 + 2;
    UBYTE sel = (UBYTE)(0xa0 | (drive << 4));
    int k, c, moved[3];

    for (k = 0; k < 3; k++) {
        volatile UBYTE *reg = base + regno[k] * 4 + 2;
        moved[k] = 0;
        for (c = 0; c < 4; c++) {
            UBYTE val = (UBYTE)(sel | pat[c >> 1]);
            Disable();
            r->v[k][c] = (c & 1) ? ide_peek_b(reg, dh, val) : ide_peek_a(reg, dh, val);
            Enable();
            if (r->v[k][c] != r->v[k][0]) moved[k] = 1;
        }
    }
    *dh = sel;
    r->devhead = *dh;
    if (moved[0] && moved[1] && moved[2])
        r->verdict = LOOK_FLOAT;
    else if (!moved[0] && r->v[0][0] == 0xff)
        r->verdict = LOOK_CONST;        /* Copperline's empty ports: status $FF, the rest 0 */
    else if (!moved[0] && !moved[1] && !moved[2] &&
             r->v[0][0] == r->v[1][0] && r->v[0][0] == r->v[2][0] && !(r->v[0][0] & 0x80))
        r->verdict = LOOK_CONST;
    else if (!moved[0] && (r->v[0][0] & 0x80))
        r->verdict = LOOK_BUSY;
    else if ((r->devhead & 0x1f) != (sel & 0x10))
        r->verdict = LOOK_CONST;        /* a drive gives drive/head back as written (WinUAE's empty
                                         * A4000 port: status $7F, the rest $FF) */
    else
        r->verdict = LOOK_DRIVE;
    return r->verdict;
}

#endif
