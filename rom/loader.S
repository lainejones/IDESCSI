| IDESCSI - the ROM module: a loader that puts the driver in RAM.
| GPL-3.0-only, see LICENSE. LoadHunk and Unpack come from GVPSCSI (rom/diag.S).
|
| The driver keeps its variables in its own data and bss, so it cannot run
| in place. In the ROM it is an ordinary hunk file, packed (tools/pack.py):
| its unpacked length as a long, then the packed bytes, right behind this
| code. tools/mkrom.py writes the ROMTag and the strings in front of it; the
| tag's rt_Init is the first instruction here. Everything is PC-relative.
|
| Init unpacks the file into a buffer, loads it into memory of its own
| (LoadHunk), frees the buffer and calls the driver's own rt_Init with no
| segment list: that tells the driver it came from the ROM (it stays, and it
| mounts the drives' partitions for the boot).

        .text
        .set    RT_INIT, 22
        .set    _LVOAllocMem, -198
        .set    _LVOFreeMem, -210
        .set    _LVOCacheClearU, -636

| d0 = 0, a0 = segment list (none), a6 = ExecBase
Init:
        movem.l d2-d7/a2-a5,-(sp)
        lea     RomEnd(pc),a4
        move.l  (a4)+,d5            | the driver's unpacked length
        move.l  d5,d0
        moveq   #1,d1               | MEMF_PUBLIC
        jsr     _LVOAllocMem(a6)
        move.l  d0,d4               | the buffer for the hunk file
        beq     InitFail
        move.l  d0,a1
        bsr     Unpack
        moveq   #0,d2
        sub.l   d4,a1
        cmp.l   d5,a1               | as long as the ROM says?
        bne.s   1f
        move.l  d4,a0
        bsr     LoadHunk
        move.l  d0,d2               | the seglist (BPTR)
1:      move.l  d4,a1
        move.l  d5,d0
        jsr     _LVOFreeMem(a6)
        move.l  d2,d0
        beq.s   InitFail
        jsr     _LVOCacheClearU(a6) | code written through the data cache
        move.l  d2,d0
        lsl.l   #2,d0
        move.l  d0,a4               | the first segment: length before it, next, code
        move.l  -4(a4),d3
        subq.l  #8,d3               | the code's length
        addq.l  #4,a4
        move.l  a4,a5
FindTag:                            | the ROMTag: $4AFC with its own address after it
        cmp.w   #0x4AFC,(a5)
        bne.s   NextTag
        cmpa.l  2(a5),a5
        beq.s   GotTag
NextTag:
        addq.l  #2,a5
        subq.l  #2,d3
        bhi.s   FindTag
        bra.s   InitFail
GotTag:
        move.l  RT_INIT(a5),a1
        moveq   #0,d0               | no segment list: "from the ROM"
        sub.l   a0,a0
        jsr     (a1)
        tst.l   d0
        bne.s   InitDone
1:      lsl.l   #2,d2                   | no port in this machine: the memory back
        beq.s   InitFail
        move.l  d2,a1
        move.l  (a1),d2
        move.l  -(a1),d0
        jsr     _LVOFreeMem(a6)
        bra.s   1b
InitFail:
        moveq   #0,d0
InitDone:
        movem.l (sp)+,d2-d7/a2-a5
        rts

| LoadHunk - a0 = a hunk file (longword aligned), a6 = ExecBase. d0 = the
| seglist (BPTR), or 0 when the file is not plain CODE/DATA/BSS/RELOC32 (up
| to 8 hunks) or memory ran out (what was allocated stays: a boot failure).
| Each segment: length (for UnLoadSeg), next (BPTR), the hunk's data.
LoadHunk:
        movem.l d2-d7/a2-a5,-(sp)
        lea     -32(sp),sp
        move.l  sp,a2               | the segments (APTR), by hunk number
        move.l  a0,a4               | the file (a0 is AllocMem's to trash)
        cmp.l   #0x3F3,(a4)+        | HUNK_HEADER
        bne     LoadFail
        tst.l   (a4)+               | no resident library names
        bne     LoadFail
        move.l  (a4)+,d2            | hunks
        beq     LoadFail
        cmp.l   #8,d2
        bhi     LoadFail
        move.l  d2,d6
        addq.l  #8,a4               | first, last
        moveq   #0,d3               | hunk number * 4
        sub.l   a3,a3               | the segment before this one
AllocLoop:
        move.l  (a4)+,d1            | size in longs, memory flags on top
        move.l  d1,d0
        and.l   #0x3FFFFFFF,d0
        lsl.l   #2,d0
        addq.l  #8,d0
        move.l  d0,d4
        move.l  #0x10001,d5         | MEMF_PUBLIC | MEMF_CLEAR
        btst    #30,d1
        beq.s   1f
        addq.l  #2,d5               | MEMF_CHIP
1:      move.l  d5,d1
        jsr     _LVOAllocMem(a6)
        tst.l   d0
        beq     LoadFail
        move.l  d0,a1
        move.l  d4,(a1)
        clr.l   4(a1)
        move.l  d0,0(a2,d3.w)
        move.l  a3,d0
        beq.s   2f
        move.l  a1,d0               | the one before points here
        addq.l  #4,d0
        lsr.l   #2,d0
        move.l  d0,4(a3)
2:      move.l  a1,a3
        addq.w  #4,d3
        subq.l  #1,d2
        bne.s   AllocLoop
        moveq   #0,d3               | the hunk being filled
BlockLoop:
        move.l  (a4)+,d0
        and.l   #0x3FFFFFFF,d0
        move.l  0(a2,d3.w),a3
        addq.l  #8,a3               | its data
        cmp.l   #0x3E9,d0           | HUNK_CODE
        beq.s   CopyBlock
        cmp.l   #0x3EA,d0           | HUNK_DATA
        beq.s   CopyBlock
        cmp.l   #0x3EB,d0           | HUNK_BSS: cleared already
        beq.s   SkipLong
        cmp.l   #0x3EC,d0           | HUNK_RELOC32
        beq.s   Reloc
        cmp.l   #0x3F2,d0           | HUNK_END
        beq.s   HunkEnd
        cmp.l   #0x3F1,d0           | HUNK_DEBUG
        beq.s   SkipBlock
        cmp.l   #0x3F0,d0           | HUNK_SYMBOL
        beq.s   SkipSymbols
        bra     LoadFail
SkipLong:
        addq.l  #4,a4
        bra.s   BlockLoop
CopyBlock:
        move.l  (a4)+,d1
        beq.s   BlockLoop
1:      move.l  (a4)+,(a3)+
        subq.l  #1,d1
        bne.s   1b
        bra.s   BlockLoop
SkipBlock:
        move.l  (a4)+,d1
        lsl.l   #2,d1
        add.l   d1,a4
        bra.s   BlockLoop
SkipSymbols:
        move.l  (a4)+,d1            | name length in longs, 0 = the end
        beq.s   BlockLoop
        addq.l  #1,d1               | + the value
        lsl.l   #2,d1
        add.l   d1,a4
        bra.s   SkipSymbols
Reloc:
        move.l  (a4)+,d1            | offsets to come, 0 = the end
        beq.s   BlockLoop
        move.l  (a4)+,d4            | the hunk they point into
        cmp.l   d6,d4
        bhs     LoadFail
        lsl.l   #2,d4
        move.l  0(a2,d4.w),d4
        addq.l  #8,d4
1:      move.l  (a4)+,d5
        add.l   d4,0(a3,d5.l)
        subq.l  #1,d1
        bne.s   1b
        bra.s   Reloc
HunkEnd:
        addq.w  #4,d3
        move.l  d3,d0
        lsr.l   #2,d0
        cmp.l   d6,d0
        blo     BlockLoop
        move.l  (a2),d0             | the first segment, as a BPTR
        addq.l  #4,d0
        lsr.l   #2,d0
        bra.s   LoadDone
LoadFail:
        moveq   #0,d0
LoadDone:
        lea     32(sp),sp
        movem.l (sp)+,d2-d7/a2-a5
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
