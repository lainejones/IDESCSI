# Testing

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

## In plain 3.1 and 3.2.3 ROMs

27 December 2026, driver 48.9, Copperline 1.1.0 (an emulator), A4000 with 68030 and A1200 with 68EC020, starting from an IDE disk made
with 3.1's file system. Each time: Workbench's disk starts, 1 MB copied to the disk and back is equal, both partitions are mounted.
`flysuite` is TESTS=conf,big,edge on unit 0.

| ROM | Driver | flysuite | Empty port |
|---|---|---|---|
| A4000 3.1 | small | 124 PASS, 0 FAIL, 9 SKIP | starts |
| A4000 3.1, 68040 | small | 124 PASS, 0 FAIL, 9 SKIP | not tried |
| A4000 3.2.3 | small | 124 PASS, 0 FAIL, 9 SKIP | starts |
| A4000 3.2.3 | normal | 124 PASS, 0 FAIL, 9 SKIP | starts |
| A4000 3.2.3 | the ROM's own, 47.4 | 114 PASS, 10 FAIL, 9 SKIP | starts |
| A1200 3.1 | small | 120 PASS, 0 FAIL, 9 SKIP | starts |
| A1200 3.2.3 | small | 120 PASS, 0 FAIL, 9 SKIP | starts |
| A1200 3.2.3 | normal | 120 PASS, 0 FAIL, 9 SKIP | starts |

The skipped tests need commands this drive does not have, or a drive of more than 2 GB. A master and a slave were both mounted
under 3.1, on both machines. As in 3.1, the slave's partitions stay away when the master's RDB has the "last disk" flag set.

48.8 took this emulator's empty port (status $FF, everything else 0) for a drive that is busy, and waited over a minute.
