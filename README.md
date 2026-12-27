# IDESCSI

A `scsi.device` for the Amiga's motherboard IDE port, written to replace the
one in Kickstart 3.2 (`IDE_scsidisk 47.4`). First target: the A4000. The
A600/A1200 Gayle port has the same register layout and is a build option.

## Status

48.8, December 2026. Runs in the ROM of a real A4000 (68060; also from 3.1 in OpenKick test images) and of a real A1200 with a
TF1230/TF1232, whose IDE port it finds by itself, and in WinUAE.

On that A1200 (24 December 2026) it takes the place of `ehide.device`, the driver that comes with the card: Workbench starts
from the TF1232's port with nothing else loaded.

Both drivers on that machine (68030, 27 December 2026), reading the same 16 MB in pieces of 64 KB, 4 MB in pieces of 4 KB:

| A1200, TF1232 IDE port | Kickstart 3.1, 64 KB | 4 KB | Kickstart 3.2.3, 64 KB | 4 KB |
|---|---|---|---|---|
| IDESCSI | 5.6 MB/s | 3.2 MB/s | 4.9 MB/s | 2.6 MB/s |
| `ehide.device` 1.2 | 3.0 MB/s | 2.1 MB/s | 2.4 MB/s | 1.7 MB/s |

Under 3.2.3 more programs run in the background; at a higher priority it is 5.2 and 2.5 MB/s there. IDESCSI was 48.7 from the ROM
under 3.1, and 48.8 loaded beside `ehide.device` under 3.2.3 in a build that cannot write. Kickstart 3.1 is an OpenKick test image.

41 MB in 8 files written through IDESCSI on three partitions read back equal through `ehide.device`. Write speed is not
measured yet.

Do not use both drivers on the port at the same time: seen once, after IDESCSI had read from the drive nothing came through
`ehide.device` any more until a restart.

What is there: the port scan, ATA disks (CHS, LBA, LBA48, READ/WRITE MULTIPLE), ATAPI devices, `CMD_READ`/`CMD_WRITE`, TD64, NSD,
`HD_SCSICMD`, `TD_GETGEOMETRY`, disk-change interrupts for ATAPI, the drive's interrupt on the A4000, the ROM module with boot-time
RDB mounting (file systems from the RDB included).

What is missing: booting from a CD, a 68000 build for the A600, the second port of four-unit adapters. Not tested: reading a real
disc in a CD drive, a drive that takes several sectors per interrupt on a real machine.

## The ROM module

The driver keeps its variables in its own data section, so it cannot run in
place. In the ROM it is a packed hunk file behind a small loader
(`rom/loader.S`) that unpacks it into RAM at boot and starts it. Started that
way, the driver scans the port, puts each RDB partition on the boot list and
gives the boot nodes a ConfigDev and DiagArea like the ones the ROM's own
driver makes; strap passes a hard-disk node without them over.

```
python tools/mkrom.py replace <A4000 3.2.3 ROM> roms/A4000.47.115.idescsi.rom out/loader.hunk out/scsi.device
```

The module goes exactly where `scsi.device` 47.4 was (15,844 bytes; ours
uses about 11,200). Nothing else in the ROM moves, and the checksum is fixed.

Holding the left mouse button at power-on makes the driver leave the port
alone: nothing is scanned or mounted at boot.

At boot a master that is not found gets a second look 250 ms later, so an
empty port costs about 0.3 s in all.

## Why

The 47.4 driver decides "no drive" by writing one value to the drive/head
register and expecting exactly that value back, or that value with bits 7 and
6 set, from four registers. On a board where another data line is pulled, the
test fails, the port counts as "maybe a drive", and the driver waits 32 s for
BSY to clear on the master.

IDESCSI's test (`dev/look.h`) expects no particular value. It reads status,
error and cylinder-low four times each, after two different writes and with
two different opcodes behind the read. A drive gives the same answer each
time; an undriven bus gives back what the CPU did last. An empty port costs
about 30 ms per drive. The long wait is kept for a drive that shows a steady
busy status.

## Build

Under WSL with amiga-gcc:

```
PATH=/opt/amiga/bin:$PATH make              # A4000, out/scsi.device
PATH=/opt/amiga/bin:$PATH make BOARD=GAYLE  # A600/A1200, out/gayle/scsi.device
```

## Test in WinUAE

- `python tools/mkrom.py remove <A4000 3.2.3 ROM> roms/A4000.47.115.noscsi.rom`
  clears the match word of the ROM's `scsi.device` and fixes the checksum.
  `roms/` is not in the repository.
- `python tools/mkuae.py` writes the configs `IDESCSI none`, `IDESCSI disk`
  and `IDESCSI cd`. They boot from the host directory `C:\Amiga\IDESCSI-test`;
  `DEVS:scsi.device` there is ours.
- `T/ideprobe` prints what the scan saw. `ideprobe RAW A4000` looks at the
  port without any driver.
- `T/flysuite DEVICE=scsi.device UNIT=0 TESTS=conf,big,edge` (from DriveTests).

- The configs `IDESCSI rom none`, `rom disk`, `rom cd` and `rom boot` use the
  ROM with our module; `rom boot` boots from `C:\Amiga\IDESCSI-disks\boot.hdf`
  and its `S:User-Startup` writes `T/booted.txt` into the host directory.
  `IDESCSI stock boot` is the unchanged ROM, to compare against
  (`T/bootnodes`, `T/cddump`).

Results on 15 November 2026, driver from `DEVS:`: no drives, 30 ms per drive
and both "no drive"; disk, 124 PASS / 0 FAIL; CD-ROM as slave, 101 PASS /
2 FAIL, the two being the emulated CD's own (the same two as under
DataFlyerSCSI). Driver from the ROM: partition mounted at boot; flysuite
conf/big/edge 124 PASS / 0 FAIL, conc 6 PASS; Workbench boots from the IDE
disk; empty port 0.3 s.

## The version number

The ROM tag says version 48, one above the ROM's 47, so that exec prefers
this module when both are present. That is a development choice and may
change.

## Licence

GPL-3.0-only. The ATA/ATAPI code and the request layer come from
[DataFlyerSCSI](https://github.com/lainejones/DataFlyerSCSI); the partition
mounter, the ROM loader and the packer from
[GVPSCSI](https://github.com/lainejones/GVPSCSI). No Commodore or Hyperion code is in it, and no ROM images.

## Where the knowledge comes from

This is **not a clean-room project**. Before it was written, `scsi.device` 47.4 of
Kickstart 3.2 was disassembled to see why it takes an empty port for a drive, which
addresses it uses and what programs may expect. What is said about 47.4 under "Why"
comes from there. No code was copied; the test for a drive works in another way on
purpose. DataFlyerSCSI's driver was itself written with the help of a disassembly of
the original `ExpXDS.device` (see its credits).

## atapi.device

From the ROM the driver also answers as `atapi.device` (unit 0 master, 1 slave), so a `CD0`
mount entry written for IDEfix keeps working. IDEfix's own `atapi.device` hooks into the
stock ROM driver and does not open with this one in its place.

## Interrupts

On the A4000 the driver takes the port's interrupt (INT2, register `$DD3020`). Short waits
are still polled with the drive's interrupt switched off; a wait that has looked for about
a millisecond switches it on and the driver task sleeps until it comes. Every such sleep
has a time limit of 20 ms, after which the driver looks for itself, and three waits in a
row that end with the drive ready and no interrupt switch interrupts off: a port where
they do not arrive works as before. `idespeed ... IRQ` times the other ways (off, always,
strict) and `idespeed SETIRQ=n` sets one until the next boot. The scan at boot is polled.
The Gayle build (A600/A1200) is polled only.
