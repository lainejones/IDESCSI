# IDESCSI

An open `scsi.device` for the Amiga's motherboard IDE port. It takes the place of the one in Kickstart 3.1 or 3.2.

**This is a test version.** It can write to your disks: have a backup before you try it.

- A4000, and A1200 with its own port or that of a TF1230/TF1232, which it finds by itself; CD32 with a TF330
- Drives larger than 4 GB (TD64, NSD, `HD_SCSICMD`), CD drives through ATAPI
- Starts from the ROM: partitions and file systems come from the drive's RDB
- An empty port costs about 0.3 s at power-on, not half a minute
- Hold the left mouse button at power-on and it leaves the port alone

## State

48.11, December 2026. The real A4000 and A1200 with 3.2.3's Kickstart are from 48.7 and 48.8. 48.10 runs on a real A1200 and CD32 from an
OpenKick image. 48.11 differs from it only in its size and ran in an emulator only.
**48.10 is too large for a plain Kickstart 3.1; take 48.11 there.** A changed plain ROM has not been burnt or tried on a real machine yet.

| | |
|---|---|
| Real A4000, 68060 | runs from the ROM |
| Real A1200, 68030, on a TF1232's port | runs from the ROM in place of `ehide.device`; Workbench starts from it |
| Real CD32, 68030, on a TF330's port | from an OpenKick image, all partitions; data equal with both drivers |
| A1200's own port | in an emulator; not tried on a real machine |
| CD drives | in WinUAE; not tried with a disc in a real drive |
| A600 and other machines with a 68000 | `make BOARD=GAYLE SMALL=1 CPU=68000`; in an emulator (Copperline) so far, `flysuite` 120 PASS, 0 FAIL |

Missing: starting from a CD, the second port of four-unit adapters.

## Speed

Both drivers on that machine (68030, 27 December 2026), reading the same 16 MB in pieces of 64 KB, 4 MB in pieces of 4 KB:

| A1200, TF1232 IDE port | Kickstart 3.1, 64 KB | 4 KB | Kickstart 3.2.3, 64 KB | 4 KB |
|---|---|---|---|---|
| IDESCSI | 5.6 MB/s | 3.2 MB/s | 4.9 MB/s | 2.6 MB/s |
| `ehide.device` 1.2 | 3.0 MB/s | 2.1 MB/s | 2.4 MB/s | 1.7 MB/s |

Under 3.2.3 more programs run in the background; at a higher priority it is 5.2 and 2.5 MB/s there. IDESCSI was 48.7 from the ROM
under 3.1, and 48.8 loaded beside `ehide.device` under 3.2.3 in a build that cannot write. Kickstart 3.1 is an OpenKick test image.

| CD32, TF330 IDE port | 64 KB | 4 KB | 500 single blocks |
|---|---|---|---|
| IDESCSI 48.10, OpenKick 3.1 | 6.4 MB/s | 3.3 MB/s | 231 ms |
| the stock `scsi.device` 40.4, Kickstart 3.2.3 | 2.9 MB/s | 1.8 MB/s | 364 ms |

In an emulator, whose drive answers at once, it is as fast as 3.1's own driver and 28 to 44 % faster than 3.2.3's
([docs/testing.md](docs/testing.md)). How much a real drive gains depends on machine and drive. Not measured: a real A4000 or A1200 port
against the stock driver.

41 MB in 8 files written through IDESCSI on three partitions read back equal through `ehide.device`. Write speed is not
measured yet.

**Never use it and `ehide.device` on the same port at the same time.** Seen once: after IDESCSI had read from the drive, nothing came
through `ehide.device` any more until a restart.

## Build

Under Linux or WSL with [amiga-gcc](https://franke.ms/git/bebbo/amiga-gcc):

```
PATH=/opt/amiga/bin:$PATH make              # A4000, out/scsi.device
PATH=/opt/amiga/bin:$PATH make BOARD=GAYLE  # A1200, out/gayle/scsi.device
PATH=/opt/amiga/bin:$PATH make SMALL=1      # for a 3.1 ROM, out/small/scsi.device
```

`make BOARD=GAYLE NOWRITE=1` drops every write: good for a first look at a drive with something on it.

## Put it into a ROM

You need your own Kickstart image and Python 3. None is included here. The driver goes exactly where the old `scsi.device` was; nothing
else in the ROM moves, and the checksum is made right. If it does not fit there, the tool says so and writes nothing.

| ROM | Build | Command | Room |
|---|---|---|---|
| A4000, 3.1 (40.68) | `make SMALL=1` | `python tools/mkrom.py small IN.rom OUT.rom out/small/small.hunk out/small/scsi.device` | 10,584 of 10,592 bytes |
| A1200, 3.1 (40.68) | `make BOARD=GAYLE SMALL=1` | `python tools/mkrom.py small IN.rom OUT.rom out/gayle/small/small.hunk out/gayle/small/scsi.device` | 10,560 of 10,604 |
| A4000, 3.2.3 (47.115) | `make` | `python tools/mkrom.py replace IN.rom OUT.rom out/loader.hunk out/scsi.device` | 12,498 of 15,844 |
| A1200, 3.2.3 (47.115) | `make BOARD=GAYLE` | `python tools/mkrom.py replace IN.rom OUT.rom out/gayle/loader.hunk out/gayle/scsi.device` | 12,429 of 15,752 |

3.1's own driver is a third smaller than 3.2's, so 3.1 needs the small build. It is the same driver without the statistics and the
commands of our own test tools. It works in the 3.2.3 ROMs as well. All of these start from an IDE disk in an emulator
([docs/testing.md](docs/testing.md)); 3.2.3 was the only 3.2 tried.

For a program that puts ROMs together there is the driver as a module, a hunk file with one CODE hunk:

```
python tools/mkrom.py module scsi.device.module out/small/small.hunk out/small/scsi.device
```

These files are ready made under [Releases](https://github.com/lainejones/IDESCSI/releases):

| File | Machine | Plain ROMs it fits |
|---|---|---|
| `scsi.device-A4000.module` | A4000 | 3.1 (40.68), 3.2.3 (47.115) |
| `scsi.device-A1200.module` | A1200, its own port or a TF1230/TF1232's | 3.1 (40.68), 3.2.3 (47.115) |
| `scsi.device-A600.module` | A600 with any processor | 3.2.3 (47.115); too large for 3.1 (40.63) |

To put one in with a program that changes ROMs: open your own ROM image, choose `scsi.device`, replace it with the file, save under a new name.
OpenKick's Amiga ROM tool does this. Try the result in an emulator before you burn it, and keep your old ROM.

## More

- [docs/inside.md](docs/inside.md): how it looks for drives, the ROM module, interrupts, `atapi.device`
- [docs/testing.md](docs/testing.md): the test tools, the WinUAE machines, results

## Where the knowledge comes from

This is **not a clean-room project**. Before it was written, `scsi.device` 47.4 of
Kickstart 3.2 was disassembled to see why it takes an empty port for a drive, which
addresses it uses and what programs may expect. What [docs/inside.md](docs/inside.md) says about 47.4
comes from there. No code was copied; the test for a drive works in another way on
purpose. DataFlyerSCSI's driver was itself written with the help of a disassembly of
the original `ExpXDS.device` (see its credits).

## Licence

GPL-3.0-only. The ATA/ATAPI code and the request layer come from
[DataFlyerSCSI](https://github.com/lainejones/DataFlyerSCSI); the partition
mounter, the ROM loader and the packer from
[GVPSCSI](https://github.com/lainejones/GVPSCSI). No Commodore or Hyperion code is in it, and no ROM images.
