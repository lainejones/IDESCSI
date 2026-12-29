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

Results, driver from `DEVS:`: no drives, 30 ms per drive
and both "no drive"; disk, 124 PASS / 0 FAIL; CD-ROM as slave, 101 PASS /
2 FAIL, the two being the emulated CD's own (the same two as under
DataFlyerSCSI). Driver from the ROM: partition mounted at boot; flysuite
conf/big/edge 124 PASS / 0 FAIL, conc 6 PASS; Workbench boots from the IDE
disk; empty port 0.3 s.

## In plain 3.1 and 3.2.3 ROMs

Driver 48.9, Copperline 1.1.0 (an emulator), A4000 with 68030 and A1200 with 68EC020, starting from an IDE disk made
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

Driver 48.11, the same emulator and tests. The small build, put in with `mkrom.py small` (3.1) or as a module with OpenKick's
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

## Real machines

Reads straight from the drive, 16 MB in pieces of 64 KB, 4 MB in pieces of 4 KB, 500 single blocks; every round within 2 %, but for the stock
driver's single blocks.

| Machine | Driver | System | 64 KB | 4 KB | 500 blocks |
|---|---|---|---|---|---|
| A2000, 68030, TF536 | `scsi.device` 47.4 | 3.2.3 | 3,070 KB/s | 1,370 KB/s | 370 to 450 ms |
| | IDESCSI 48.10 | OpenKick | 5,520 KB/s | 3,150 KB/s | 213 ms |
| CD32, 68030, TF330 | `scsi.device` 40.4 | 3.2.3 | 2,950 KB/s | 1,850 KB/s | 364 ms |
| | IDESCSI 48.10 | OpenKick | 6,390 KB/s | 3,300 KB/s | 231 ms |
| A1200, 68030, its own port, CF card | `scsi.device` 47.4 | 3.2.3 | 2,690 KB/s | 2,170 KB/s | 270 ms |
| | IDESCSI 48.11 from disk | 3.2.3 | 2,470 KB/s | 2,030 KB/s | 273 ms |

Writing 8 MB on the A1200's own port, 64 KB and 4 KB pieces: 47.4 2,000 and 1,560 KB/s, IDESCSI 2,050 and 1,600 KB/s; all of it read back equal.
On the A2000 and the CD32 both drivers read the same from the partitions nothing is written to at the start.

On the A1200's own port long-word moves read and wrote about 10 % faster than the word moves in use (2,720 and 2,250 KB/s). They stay out: a long
write to this port once froze a real A1200, and they have not been tried on the other ports.
