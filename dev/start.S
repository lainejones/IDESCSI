| IDESCSI - ROMTag and strings for our scsi.device.
| GPL-3.0-only, see LICENSE.
|
| No RTF_AUTOINIT: rt_Init points at Init, which calls the C initialiser
| (dev_init: MakeLibrary + AddDevice). Exec passes the segment list in a0 for
| a non-autoinit resident (some loaders also in d0).

    .text

| Executing the device as a program just returns -1.
Start:
    moveq   #-1,d0
    rts
    .even

RomTag:
    .word   0x4AFC              | RTC_MATCHWORD
    .long   RomTag              | rt_MatchTag
    .long   EndSkip             | rt_EndSkip
    .byte   0x01                | rt_Flags = RTF_COLDSTART (no RTF_AUTOINIT)
    .byte   48                  | rt_Version: above the ROM's 47, so exec takes this one
    .byte   3                   | rt_Type = NT_DEVICE
    .byte   10                  | rt_Pri, as the ROM's scsi.device
    .long   _is_devname         | rt_Name
    .long   _is_idstring        | rt_IdString
    .long   Init                | rt_Init
EndSkip:
    .even

    .globl  _is_devname
_is_devname:
    .ascii  "scsi.device"
    .byte   0
    .even

    .globl  _is_idstring
_is_idstring:
    .ascii  "IDESCSI 48.12 (29.12.2026)"
    .byte   13,10,0
#ifndef IDE_SMALL
    .ascii  "$VER: scsi.device 48.12 (29.12.2026) IDESCSI 0.5, motherboard IDE"
    .byte   0
#else
    .byte   0
#endif
    .even

| d0/a0 = segment list, a6 = ExecBase
Init:
    tst.l   d0
    bne.s   1f
    move.l  a0,d0
1:
    jmp     _dev_init

| ---- the data register ---------------------------------------------------
| One 512-byte sector. Reads go a long word at a time: two word cycles on the
| 16-bit port, half the instructions. WRITES STAY WORDS: a long write to the
| Gayle port froze a real A1200. The loops, 68 and 132 bytes, fit the 256 bytes
| of a 68020's or 68030's cache. 256 instructions in a row do not: from chip
| memory they took as long as the data (48.9: 1.5 MB/s on an A1200 as built).
|
| void ide_in(APTR p, volatile UBYTE *port)
    .globl  _ide_in
_ide_in:
    move.l  4(sp),a0
    move.l  8(sp),a1
    moveq   #3,d0
1:  .rept   32
    move.l  (a1),(a0)+
    .endr
    dbra    d0,1b
    rts

| void ide_out(const void *p, volatile UBYTE *port)
    .globl  _ide_out
_ide_out:
    move.l  4(sp),a0
    move.l  8(sp),a1
    moveq   #3,d0
1:  .rept   64
    move.w  (a0)+,(a1)
    .endr
    dbra    d0,1b
    rts

#ifndef IDE_SMALL
| The other way round, for tools/idespeed only (IS_TUNE): reads by the word,
| and writes by the long, which are never used otherwise.
    .globl  _ide_in_w
_ide_in_w:
    move.l  4(sp),a0
    move.l  8(sp),a1
    moveq   #3,d0
1:  .rept   64
    move.w  (a1),(a0)+
    .endr
    dbra    d0,1b
    rts

    .globl  _ide_out_l
_ide_out_l:
    move.l  4(sp),a0
    move.l  8(sp),a1
    .rept   128
    move.l  (a0)+,(a1)
    .endr
    rts

#endif
| ---- the port's interrupt (INT2 server) ------------------------------------
| a1 = struct ISIrq. Not ours unless bit 7 of the interrupt register is set
| (reading it clears it); then the drive's status is read, which takes its
| INTRQ back, and the driver task is woken. Z set = not ours.
    .globl  _is_intserver
_is_intserver:
    move.l  (a1),a0
    tst.b   (a0)
    bpl.s   2f
    move.l  4(a1),a0
    tst.b   (a0)
    addq.l  #1,16(a1)
    move.l  12(a1),d0
    move.l  8(a1),d1
    beq.s   1f
    move.l  d1,a1
    move.l  4.w,a6
    jsr     -324(a6)            | Signal
1:  moveq   #1,d0
    rts
2:  moveq   #0,d0
    rts

| ---- for the boot list ----------------------------------------------------
| A boot node of a hard disk needs a ConfigDev with a DiagArea whose
| BootPoint starts dos; strap passes a node without one over (it is then a
| floppy to strap, booted from its boot block). The ROM's own scsi.device
| hangs the same kind of DiagArea on a ConfigDev of its own making.
| a6 = ExecBase.
    .even
    .globl  _is_diagarea
_is_diagarea:
    .byte   0x90                | da_Config: DAC_WORDWIDE | DAC_CONFIGTIME
    .byte   0                   | da_Flags
    .word   0                   | da_Size
    .word   0                   | da_DiagPoint
    .word   BootPoint-_is_diagarea
    .word   _is_devname-_is_diagarea
    .word   0, 0
BootPoint:
    lea     DosName(pc),a1
    jsr     -96(a6)             | FindResident
    tst.l   d0
    beq.s   1f
    move.l  d0,a0
    move.l  22(a0),a0           | rt_Init
    jmp     (a0)
1:  rts
DosName:
    .asciz  "dos.library"
    .even
