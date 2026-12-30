# IDESCSI - a scsi.device for the motherboard IDE port.
# Build under WSL with amiga-gcc:  PATH=/opt/amiga/bin:$PATH make
#   make                A4000 build  (port at $DD2020)
#   make TRACE=1        A4000, says what it does at boot on the debug serial port -> out/trace/
#   make BOARD=GAYLE    A600/A1200   (port at $DA2000, or a TF1230/TF1232's at $DA4000 if a drive answers there) -> out/gayle/
#   ... SMALL=1         the same without statistics and the tools' commands, for a 3.1 ROM -> .../small/
#   ... GIVEBACK=1      with SMALL=1, about 100 bytes more: ends itself and gives back its memory (35 KB) when no drive is there -> .../giveback/
#   ... CPU=68000       the same for every processor from the 68000 on -> .../68000/
#   ... NOWRITE=1       the same, every write dropped -> out/nowrite/
CC      = m68k-amigaos-gcc
CFLAGS  = -Os -noixemul -Wall -Wno-pointer-sign -fomit-frame-pointer
BOARD  ?= A4000
ifeq ($(BOARD),GAYLE)
OUT     = out/gayle
CFLAGS += -DIDE_TF
ifdef NOWRITE
OUT     = out/nowrite
CFLAGS += -DIDE_NOWRITE
ifdef TRACE
OUT     = out/nwtrace
CFLAGS += -DIDESCSI_TRACE -DIDESCSI_TRACE_IO
endif
endif
else ifdef TRACE
OUT     = out/trace
CFLAGS += -DIDESCSI_TRACE
else
OUT     = out
endif
ifdef SMALL
OUT    := $(OUT)/small
CFLAGS += -DIDE_SMALL
ifdef GIVEBACK
OUT    := $(OUT)/giveback
CFLAGS += -DIDE_GIVEBACK
LOADERF += -DIDE_GIVEBACK
endif
endif
# CPU=68000: for an A600 as it was built. Runs on all of them, a little slower than the usual one
ifeq ($(CPU),68000)
OUT    := $(OUT)/68000
CFLAGS += -DIDE_68000 -fno-ivopts -fno-auto-inc-dec
DEVCPU  = -m68000
LOADERF += -DIDE_68000
MULDIV  = dev/muldiv.S
else
DEVCPU  = -m68060
endif
DEVSRC  = dev/start.S dev/peek.S dev/device.c dev/ata.c $(MULDIV)
DEVHDR  = dev/idescsi.h dev/look.h dev/rdbmountcore.h

all: $(OUT)/scsi.device $(OUT)/ideprobe $(OUT)/loader.hunk $(OUT)/small.hunk $(OUT)/ideinfo $(OUT)/cddump $(OUT)/idespeed $(OUT)/portcmp

# the ROM module's loader (PC-relative); tools/mkrom.py puts it and the packed driver into a ROM
$(OUT)/loader.hunk: rom/loader.S
	@mkdir -p $(OUT)
	$(CC) -m68000 -nostartfiles -nostdlib -s -o $@ rom/loader.S

$(OUT)/small.hunk: rom/small.S Makefile
	@mkdir -p $(OUT)
	$(CC) -m68000 $(LOADERF) -nostartfiles -nostdlib -s -o $@ rom/small.S

# 68020: both boards the first builds are for have one (an A600 build comes later).
# -m68060: integer code that a 68020-68040 runs as well. At boot nobody emulates what a 68060
# lacks: a division by a constant became a 64 bit MULU.L and crashed an A4000 with an empty port.
$(OUT)/scsi.device: $(DEVSRC) $(DEVHDR)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(DEVCPU) -DIDESCSI_DEVICE -DIDE_BASE=BASE_$(BOARD) -ffreestanding -fno-builtin -nostartfiles -nostdlib -s -o $@ $(DEVSRC) -lgcc

$(OUT)/ideprobe: tools/ideprobe.c dev/peek.S $(DEVHDR)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -m68000 -s -o $@ tools/ideprobe.c dev/peek.S

# test aids: what a unit is (read-only); the boot nodes' ConfigDevs
$(OUT)/ideinfo: tools/ideinfo.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -m68000 -s -o $@ $<

$(OUT)/idespeed: tools/idespeed.c $(DEVHDR)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -m68000 -s -o $@ $<

$(OUT)/portcmp: tools/portcmp.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -m68000 -fno-auto-inc-dec -s -o $@ $<

$(OUT)/cddump: tools/cddump.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -m68000 -s -o $@ $<

clean:
	rm -rf out
