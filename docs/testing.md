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

29 December 2026, driver 48.11, the same emulator and tests. The small build, put in with `mkrom.py small` (3.1) or as a module with OpenKick's
ROM tool (3.2.3); 3.2.3 also with the normal build. All: 0 FAIL, 1 MB to the disk and back equal.

| ROM | flysuite | 64 KB pieces | 4 KB pieces | the ROM's own driver |
|---|---|---|---|---|
| A1200 3.1 | 120 PASS | 2,712 KB/s | 1,724 KB/s | 40.12: 2,752 / 1,789 |
| A4000 3.1 | 124 PASS | 3,196 KB/s | 2,508 KB/s | 40.12: 3,062 / 2,417 |
| A1200 3.2.3 | 120 PASS | 2,713 KB/s | 1,728 KB/s | 47.4: 2,126 / 1,494 |
| A4000 3.2.3 | 124 PASS | 3,197 KB/s | 2,511 KB/s | 47.4: 2,218 / 1,847 |

Both 3.1 ROMs start with an empty port, the A4000's with a 68040 too. 48.10 did not fit them: 124 and 80 bytes too much. The small build now leaves
out the detour for odd addresses where a 68020 is certain; reading and writing there is still right.

The skipped tests need commands this drive does not have, or a drive of more than 2 GB. A master and a slave were both mounted
under 3.1, on both machines. As in 3.1, the slave's partitions stay away when the master's RDB has the "last disk" flag set.

48.8 took this emulator's empty port (status $FF, everything else 0) for a drive that is busy, and waited over a minute.
