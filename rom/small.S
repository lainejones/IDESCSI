| IDESCSI - the ROM module's loader for a ROM where room is short (Kickstart 3.1).
| GPL-3.0-only, see LICENSE. Unpack comes from GVPSCSI (rom/diag.S).
|
| tools/mkrom.py joins the driver's hunks to one piece, its bss at the end, and packs that together with a table of the places that
| hold an address. This loader unpacks it into memory of its own, the table lying in the bss, and starts the driver there as "from the ROM".
| Behind this code: length with bss, length without, the driver's start, how many addresses (4 longs), then the packed bytes.
| The table: distance from the place before in words, one byte each; 0 = 255 words on, nothing there.
        .text
        .set    _LVOAllocMem, -198
        .set    _LVOFreeMem, -210
        .set    _LVOCacheClearU, -636
| a6 = ExecBase
Init:
        movem.l d2-d7/a2-a5,-(sp)
        lea     RomEnd(pc),a4
        movem.l (a4)+,d2/d4-d6
        move.l  d2,d0
        move.l  #0x10001,d1             | MEMF_PUBLIC | MEMF_CLEAR
        jsr     _LVOAllocMem(a6)
        tst.l   d0
        beq.s   Fail
        move.l  d0,a2
        move.l  d0,a1
        bsr.s   Unpack
        move.l  a2,a0
        lea     0(a2,d4.l),a3           | the table
        move.l  a2,d1
1:      moveq   #0,d0
        move.b  (a3),d0
        clr.b   (a3)+                   | bss again
        tst.b   d0
        bne.s   2f
        lea     510(a0),a0
        bra.s   1b
2:      add.l   d0,d0
        add.l   d0,a0
        add.l   d1,(a0)
        subq.l  #1,d6
        bne.s   1b
        jsr     _LVOCacheClearU(a6)     | code written through the data cache
        moveq   #0,d0                   | no segment list: "from the ROM"
        sub.l   a0,a0
        jsr     0(a2,d5.l)
| only these builds may refuse the machine
#if defined(IDE_68000) || defined(IDE_GIVEBACK)
        tst.l   d0
        bne.s   Done
        move.l  a2,a1                   | no port or no drive: the memory back
        move.l  d2,d0
        jsr     _LVOFreeMem(a6)
        moveq   #0,d0
#endif
Fail:                                   | d0 is 0
Done:   movem.l (sp)+,d2-d7/a2-a5
        rts

| Unpack - a4 = the packed data in the ROM, a1 = where
| to. Returns a1 behind the last byte written. The format and a model of
| this code are in tools/pack.py, which checks every ROM against the model.
| d7 = the bit queue (a sentinel bit below the bits left), d3 = minus the
| last offset. Trashes d0/d3/d7/a0/a4.
Unpack:
        moveq   #-128,d7            | no bits yet
        moveq   #-1,d3              | the last offset: 1
UnLits:
        bsr.s   UnGamma             | so many literal bytes
1:      move.b  (a4)+,(a1)+
        subq.l  #1,d0
        bne.s   1b
        bsr.s   UnBit               | then the last offset again (0) or a new one
        bcs.s   UnNew
        bsr.s   UnGamma
        bra.s   UnCopy
UnNew:
        bsr.s   UnGamma             | the offset's high part, 256 = the end
        cmp.w   #256,d0
        beq.s   UnDone
        subq.l  #1,d0
        lsl.l   #8,d0
        move.b  (a4)+,d0            | its low byte
        not.l   d0                  | -(offset): the offset is this + 1
        move.l  d0,d3
        bsr.s   UnGamma
        addq.l  #1,d0
UnCopy:
        lea     0(a1,d3.l),a0
1:      move.b  (a0)+,(a1)+
        subq.l  #1,d0
        bne.s   1b
        bsr.s   UnBit               | then literals (0) or a new offset
        bcc.s   UnLits
        bra.s   UnNew
UnDone:
        rts

| the next bit, in the carry and in X
UnBit:
        add.b   d7,d7
        bne.s   1f
        move.b  (a4)+,d7            | only the sentinel went out: 8 new bits,
                                    | the sentinel (X) in below them
        addx.b  d7,d7
1:      rts

| d0 = 1, then a bit pair at a time: 0 and the next bit of the number, or 1 to stop
UnGamma:
        moveq   #1,d0
1:      bsr.s   UnBit
        bcs.s   2f
        bsr.s   UnBit
        addx.l  d0,d0
        bra.s   1b
2:      rts

        .balign 4
RomEnd:
