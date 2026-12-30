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

## 48.12

- All six plain ROMs (A1200 and A4000 3.1; A1200, A4000, A600 and A2000 3.2.3) in the emulator: start from the disk, `flysuite` 0 FAIL, 1 MB copied
  there and back equal, start with an empty port.
- Loaded with `LoadModule` 45.16 over the unchanged ROM (A1200 and A4000 3.1 and 3.2.3, A600 3.2.3 with a 68000): the same, after one restart.
- `tools/portcmp` reads the same blocks by the word and by the long word, beside the driver in use. 8 MB on a TF536, a TF330, a TF1232 and the
  A1200's own port, 2 MB on the A4000's: no difference. **It only reads, but can stop `ehide.device`**: on the TF1232 nothing came from the drive any
  more after it, until a restart.

## 48.13

- Built with `GIVEBACK=1`, in OpenKick's images: `flysuite` 0 FAIL and 1 MB copied there and back equal on an emulated A4000 (68040), A1200 and A600
  (68000); the same three start with an empty port. Real A2000 (TF536) and CD32 (TF330): 16 MB written and read back right.
- Built without it, in the plain 3.1 ROMs of the A4000 and A1200: the same tests in the emulator.

## Real machines

48.12, blocks from 200000 on, three rounds each, within 5 %. 16 MB in pieces of 64 KB, 4 MB in pieces of 4 KB, 500 single blocks. The sums over
the first MB are equal for both drivers on every machine.

| Machine | Driver | System | 64 KB | 4 KB | 500 blocks |
|---|---|---|---|---|---|
| CD32, 68030, TF330 | `scsi.device` 40.4 | 3.2.3 | 2,968 KB/s | 1,992 KB/s | 345 ms |
| | IDESCSI | OpenKick | 8,295 KB/s | 3,761 KB/s | 217 ms |
| A1200, 68030, TF1232 | `ehide.device` 1.2 | 3.2.3 | 2,698 KB/s | 1,891 KB/s | 313 ms |
| | IDESCSI | OpenKick | 8,270 KB/s | 3,856 KB/s | 202 ms |
| | IDESCSI, 3.2.3 image without `ehide.device` | 3.2.3 | 8,011 KB/s | 3,727 KB/s | 212 ms |
| A2000, 68030, TF536 | `scsi.device` 47.4 | 3.2.3 | 3,004 KB/s | 1,355 KB/s | 386 to 427 ms |
| | IDESCSI, `LoadModule` | 3.2.3 | 6,963 KB/s | 3,546 KB/s | 207 ms |
| A4000, 68060, its own port | `scsi.device` 47.4 | 3.2.3 | 2,391 KB/s | 2,159 KB/s | 225 ms |
| | IDESCSI, `LoadModule` | 3.2.3 | 2,629 KB/s | 2,422 KB/s | 206 ms |
| A1200, 68030, its own port, CF card | `scsi.device` 47.4 | 3.2.3 | 2,698 KB/s | 2,166 KB/s | 269 ms |
| | IDESCSI, opened from disk | 3.2.3 | 2,727 KB/s | 2,221 KB/s | 259 ms |
| | 48.11, the same way | 3.2.3 | 2,471 KB/s | 2,030 KB/s | 273 ms |

Writing 8 MB on the A1200's own port, 64 KB and 4 KB pieces: 47.4 2,000 and 1,560 KB/s, IDESCSI 2,050 and 1,600 KB/s; all of it read back equal.
3 MB written to a partition of the A2000 and of the A4000 read back equal.

CD drive on the A4000's own port (LG GCR-8520B, unit 1), a disc with 5,581 files: the complete directory and the four largest files (1.9 to 3.1 MB)
are the same with 47.4 and with IDESCSI.

A 3.2.3 image for the A1200 without `ehide.device`, with IDESCSI for the TF1232 (started from disk with SoftKick): up after 20 s, three files read
the same as with `ehide.device`, 3 MB written to each of three partitions read back equal. After a warm restart it
started again and then froze once; the cause is unknown. **From flash memory (a KickSmash) the same image came back from ten warm restarts out
of ten**, the file read right after each. An OpenKick image: ten out of ten as well.

With DataFlyerSCSI 1.0.10 beside it on that A1200: both cards read at the same time, 3 MB written to three partitions, all of it right.

devsoak (`-K -X`, 45 s, 4 workers) on the emulated drive: 4 full passes, 0 failures, 0 warnings, the final audit clean.

Writes stay word moves. Long ones were about 10 % faster on the A1200's own port, but froze a real A1200 once.
