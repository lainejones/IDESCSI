# IDESCSI

An open `scsi.device` for the Amiga's motherboard IDE port. It takes the place of the one in Kickstart 3.1 or 3.2.

**This is a test version.** It can write to your disks: have a backup before you try it.

- A4000, A1200 and A600; on a TF1230/TF1232, TF330 or TF536 the accelerator's IDE port
- Drives larger than 4 GB (TD64, NSD, `HD_SCSICMD`), CD drives through ATAPI
- Starts from the ROM: partitions and file systems come from the drive's RDB
- An empty port costs about 0.3 s at power-on, not half a minute
- Hold the left mouse button at power-on and it leaves the port alone

## Where it runs

| Machine and port | |
|---|---|
| A4000, its own port | runs from the ROM, also with a TF4060 in the machine |
| A4000, the TF4060's port | **not supported**: that port belongs to the card's own `ehide.device` |
| A1200, a TF1232's port | runs from the ROM in place of `ehide.device`; Workbench starts from it |
| A1200, its own port | reads and writes right on the real machine, loaded from disk; from the ROM only in an emulator |
| A2000, a TF536's port | runs from an OpenKick image; Workbench starts from it |
| CD32, a TF330's port | runs from an OpenKick image; Workbench starts from it |
| A600, 68000 | in an emulator only |
| CD drives | in an emulator only |

The real machines ran 48.7 to 48.10, the A1200's own port 48.11. A plain Kickstart ROM with IDESCSI put in has only been started in an
emulator so far. 48.10 is too large for a plain Kickstart 3.1; take 48.11 there.

Missing: starting from a CD, the second port of four-unit adapters.

## Speed

Measured on real machines, reading straight from the drive:

| Machine and port | Other driver | 64 KB pieces | 4 KB pieces | IDESCSI | 64 KB pieces | 4 KB pieces |
|---|---|---|---|---|---|---|
| CD32, TF330 | `scsi.device` 40.4 | 2.9 MB/s | 1.8 MB/s | 48.10 | **6.4 MB/s** | **3.3 MB/s** |
| A2000, TF536 | `scsi.device` 47.4 | 3.1 MB/s | 1.4 MB/s | 48.10 | **5.5 MB/s** | **3.1 MB/s** |
| A1200, TF1232 | `ehide.device` 1.2 | 2.4 MB/s | 1.7 MB/s | 48.8 | **4.9 MB/s** | **2.6 MB/s** |
| A1200, its own port | `scsi.device` 47.4 | **2.7 MB/s** | **2.2 MB/s** | 48.11 | 2.5 MB/s | 2.0 MB/s |

- On the A1200's own port writing is 2.0 and 1.6 MB/s with either driver.
- On the CD32 and the A2000 the other driver ran under Kickstart 3.2.3 and IDESCSI under a 3.1 system (OpenKick), so a part of the
  difference may come from there. On the A1200 both ran under 3.2.3.
- IDESCSI leaves other programs less of the processor while it reads: on the A2000 nothing, `scsi.device` 47.4 about 4 % with large and 40 %
  with small pieces.
- Wherever two drivers read data that does not change, they read the same. What was written read back equal.
- Not measured: the A4000's own port against the stock driver.

Amigas with a SCSI controller need another driver. IDESCSI is not for these:

| Controller | Original driver | Ours | |
|---|---|---|---|
| A1200, DataFlyer SCSI+ | `ExpXDS.device` | [DataFlyerSCSI](https://github.com/lainejones/DataFlyerSCSI) | a 20 MB file: writing 550 instead of 337 KB/s, reading the same (605 and 610) |
| A500, GVP A530 | GVP 4.15 | [GVPSCSI](https://github.com/lainejones/GVPSCSI) | reading 64 KB pieces 1,560 instead of 1,410 KB/s, 256 KB pieces 2,000 instead of 2,120; files about the same |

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
| the same | A2000 with a TF536 | 3.2.3 (47.115 for A500, A600 and A2000) |
| `scsi.device-A600.module` | A600 with any processor | 3.2.3 (47.115); too large for 3.1 (40.63) |

To put one in with a program that changes ROMs: open your own ROM image, choose `scsi.device`, replace it with the file, save under a new name.
OpenKick's Amiga ROM tool does this. Try the result in an emulator before you burn it, and keep your old ROM.

## More

- [docs/inside.md](docs/inside.md): how it looks for drives, the ROM module, interrupts, `atapi.device`
- [docs/testing.md](docs/testing.md): the test tools, the WinUAE machines, results

## Where the knowledge comes from

- **`scsi.device` 47.4 of Kickstart 3.2** was disassembled to learn which addresses it uses, how it looks for a drive and what programs
  expect. No code was copied, and the test for a drive works in another way. It is therefore not a clean-room project.
- **[DataFlyerSCSI](https://github.com/lainejones/DataFlyerSCSI)**: the ATA/ATAPI code and the request layer. That driver was written with the
  help of a disassembly of the original `ExpXDS.device`.
- **[GVPSCSI](https://github.com/lainejones/GVPSCSI)**: the partition mounter, the ROM loader and the packer.

How it works inside: [docs/inside.md](docs/inside.md).

## Licence

GPL-3.0-only, see [LICENSE](LICENSE). It contains no Commodore or Hyperion code and no ROM images.
