| IDESCSI - reading a task-file register for the "is anything there" test.
| GPL-3.0-only, see LICENSE.
|
| Each routine writes a value to the drive/head register and reads one
| register straight after it. With no drive, what comes back is whatever was
| on the data bus last: the byte just written (a bus that holds its charge),
| or the opcode the CPU fetched in between (a 68000/68020 without cache).
| The two routines differ only in the opcode that follows the read ($4E71
| against $B201), so that an undriven bus gives two different answers.
|
| UBYTE ide_peek_a(volatile UBYTE *reg, volatile UBYTE *devhead, ULONG value)
| UBYTE ide_peek_b(volatile UBYTE *reg, volatile UBYTE *devhead, ULONG value)

    .text
    .even
    .globl  _ide_peek_a
_ide_peek_a:
    move.l  4(sp),a0
    move.l  8(sp),a1
    move.l  12(sp),d1
    moveq   #0,d0
    move.b  d1,(a1)
    move.b  (a0),d0
    nop
    nop
    nop
    rts

    .even
    .globl  _ide_peek_b
_ide_peek_b:
    move.l  4(sp),a0
    move.l  8(sp),a1
    move.l  12(sp),d1
    moveq   #0,d0
    move.b  d1,(a1)
    move.b  (a0),d0
    cmp.b   d1,d1
    cmp.b   d1,d1
    cmp.b   d1,d1
    rts
