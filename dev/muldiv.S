| IDESCSI - 32-bit multiply and divide for the 68000 build, where the compiler calls for them.
| GPL-3.0-only, see LICENSE. Two longs on the stack, the answer in d0; d0/d1/a0/a1 are free.
    .text
    .even
    .globl  ___mulsi3
___mulsi3:
    move.w  4(sp),d0            | a high * b low
    mulu.w  10(sp),d0
    move.w  6(sp),d1            | a low * b high
    mulu.w  8(sp),d1
    add.w   d1,d0
    swap    d0
    clr.w   d0
    move.w  6(sp),d1            | a low * b low
    mulu.w  10(sp),d1
    add.l   d1,d0
    rts

    .globl  ___udivsi3
___udivsi3:
    move.l  4(sp),d0
    move.l  8(sp),d1
    bsr.s   udiv
    rts

    .globl  ___umodsi3
___umodsi3:
    move.l  4(sp),d0
    move.l  8(sp),d1
    bsr.s   udiv
    move.l  d1,d0
    rts

| d0 / d1: the quotient in d0, the rest in d1
udiv:
    movem.l d2-d4,-(sp)
    cmp.l   #0x10000,d1
    bcc.s   1f
    move.l  d0,d2               | by a word: the high half first, its rest goes on with the low one
    clr.w   d2
    swap    d2
    divu.w  d1,d2
    move.l  d2,d3
    move.w  d0,d3               | rest : low half
    divu.w  d1,d3
    move.w  d2,d0
    swap    d0
    move.w  d3,d0
    clr.w   d3
    swap    d3
    move.l  d3,d1
    bra.s   3f
1:  moveq   #0,d2               | by more than a word: the quotient has 16 bits at most
    move.w  d0,d3
    clr.w   d0
    swap    d0
    move.l  d0,d2               | the rest so far
    moveq   #0,d0
    moveq   #15,d4
2:  add.w   d3,d3               | the next bit
    addx.l  d2,d2
    bcs.s   4f
    add.w   d0,d0
    cmp.l   d1,d2
    bcs.s   5f
    sub.l   d1,d2
    addq.w  #1,d0
    bra.s   5f
4:  add.w   d0,d0               | 33 bits: always enough
    sub.l   d1,d2
    addq.w  #1,d0
5:  dbra    d4,2b
    move.l  d2,d1
3:  movem.l (sp)+,d2-d4
    rts
