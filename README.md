# IDESCSI

An open `scsi.device` for the Amiga's motherboard IDE port. It takes the place of the one in Kickstart 3.1 or 3.2.

**This is a test version.** It can write to your disks: have a backup before you try it.

- For the A4000's, A1200's and A600's own IDE port. No accelerator card is needed
- Also for the IDE port of a TF1230/TF1232 (A1200), TF330 (CD32) or TF536 (A2000)
- Goes into a Kickstart ROM, or is loaded by the Startup-Sequence, without a new ROM
- Drives larger than 4 GB (TD64, NSD, `HD_SCSICMD`), CD drives through ATAPI
- Starts from the ROM: partitions and file systems come from the drive's RDB
- An empty port costs about 0.3 s at power-on, not half a minute
- Hold the left mouse button at power-on and it leaves the port alone

## Where it runs

| Machine and port | |
|---|---|
| A4000, its own port | from the ROM and loaded with `LoadModule`; also with a TF4060 in the machine |
| A4000, the TF4060's port | **not supported**: that port belongs to the card's own `ehide.device` |
| A1200, its own port | reads and writes right on the real machine, opened from disk; at the start only in an emulator |
| A1200, a TF1232's port | from an OpenKick image in place of `ehide.device`; Workbench starts from it. The same in a 3.2.3 image without `ehide.device`, from flash memory: ten warm restarts out of ten |
| A2000, a TF536's port | from an OpenKick image and loaded with `LoadModule`; Workbench starts from it |
| CD32, a TF330's port | from an OpenKick image; Workbench starts from it |
| A600 | in an emulator only, 68000 and 68030 |
| CD drives | read on a real A4000 (LG GCR-8520B, slave on its own port) |

48.12 has run on all of these machines but the A600. 48.13 in the sources is the same driver with one more build option (`GIVEBACK=1`, [inside.md](docs/inside.md)). A plain Kickstart ROM with IDESCSI put in has only been started in an emulator so far.

Missing: starting from a CD, the second port of four-unit adapters.

## Speed

48.12 on real machines, reading 16 MB in pieces of 64 KB and 4 MB in pieces of 4 KB straight from the drive, the same blocks with both drivers:

| Machine and port | Other driver | 64 KB | 4 KB | IDESCSI, 64 KB | 4 KB |
|---|---|---|---|---|---|
| CD32, TF330 | `scsi.device` 40.4 | 3.0 MB/s | 2.0 MB/s | **8.3 MB/s** | **3.8 MB/s** |
| A1200, TF1232 | `ehide.device` 1.2 | 2.7 MB/s | 1.9 MB/s | **8.0 MB/s** | **3.7 MB/s** |
| A2000, TF536 | `scsi.device` 47.4 | 3.0 MB/s | 1.4 MB/s | **7.0 MB/s** | **3.5 MB/s** |
| A4000, its own port | `scsi.device` 47.4 | 2.4 MB/s | 2.2 MB/s | **2.6 MB/s** | **2.4 MB/s** |
| A1200, its own port | `scsi.device` 47.4 | 2.7 MB/s | 2.2 MB/s | 2.7 MB/s | 2.2 MB/s |

- Both drivers read the same data everywhere, and what was written read back equal.
- On the A1200's own port writing is 2.0 and 1.6 MB/s with either driver.
- Both drivers ran under 3.2.3, but for the CD32: there IDESCSI ran under a 3.1 system (OpenKick), so a part of the difference may come from
  there.
- While a drive is being read, other programs get little or nothing of the processor. That is so with the original drivers too, and
  IDESCSI is done sooner:

| Reading 8 MB in pieces of 64 KB, another program busy | Other driver: time | Processor left | IDESCSI: time | Processor left |
|---|---|---|---|---|
| CD32, TF330 | 2.8 s | 0 % | **1.0 s** | 0 % |
| A1200, TF1232 | 3.1 s | 0 % | **1.0 s** | 0 % |
| A2000, TF536 | 4.0 s | 37 to 42 % | **1.2 s** | 0 % |
| A4000, its own port | 3.4 s | 0 % | **3.1 s** | 0 % |

In pieces of 4 KB the original drivers leave 6 to 11 %, on the A2000 82 to 86 %, but there they get only 0.4 MB/s then; IDESCSI leaves 0 %.
The processor itself fetches the data from an IDE port, there is no DMA.

Amigas with a SCSI controller need another driver. IDESCSI is not for these:

| Controller | Original driver | Ours | |
|---|---|---|---|
| A1200, DataFlyer SCSI+ | `ExpXDS.device` | [DataFlyerSCSI](https://github.com/lainejones/DataFlyerSCSI) | a 20 MB file: writing 550 instead of 337 KB/s, reading the same (605 and 610) |
| A500, GVP A530 | GVP 4.15 | [GVPSCSI](https://github.com/lainejones/GVPSCSI) | reading 64 KB pieces 1,560 instead of 1,410 KB/s, 256 KB pieces 2,000 instead of 2,120; files about the same |

**Together with DataFlyerSCSI on an A1200 with a TF1230/TF1232: only from DataFlyerSCSI 1.0.10.** Older versions redirect units 0 and 1 of
`scsi.device` to the A1200's own port. With IDESCSI those units are the drives on the TF card, and what is meant for them would go to
another disk. 1.0.10 looks which port the drives are on and leaves them alone; the SCSI drives are then units of `dataflyer.device`.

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
| A4000, 3.1 (40.68) | `make SMALL=1` | `python tools/mkrom.py small IN.rom OUT.rom out/small/small.hunk out/small/scsi.device` | 10,588 of 10,592 bytes |
| A1200, 3.1 (40.68) | `make BOARD=GAYLE SMALL=1` | `python tools/mkrom.py small IN.rom OUT.rom out/gayle/small/small.hunk out/gayle/small/scsi.device` | 10,564 of 10,604 |
| A4000, 3.2.3 (47.115) | `make` | `python tools/mkrom.py replace IN.rom OUT.rom out/loader.hunk out/scsi.device` | 12,486 of 15,844 |
| A1200, 3.2.3 (47.115) | `make BOARD=GAYLE` | `python tools/mkrom.py replace IN.rom OUT.rom out/gayle/loader.hunk out/gayle/scsi.device` | 12,443 of 15,752 |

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

## Load it without a new ROM

`LoadModule`, which comes with AmigaOS 3.2, keeps the driver in memory and restarts the Amiga once. From then on IDESCSI is used in place of the
ROM's driver, until the power goes off. Every cold start takes one restart longer.

1. Copy the `scsi.device` for your machine from the archive's `LoadModule` drawer to a drawer of its own, for example `SYS:IDESCSI/`.
2. Try it once in a Shell: `LoadModule SYS:IDESCSI/scsi.device`. The Amiga restarts, and `Version scsi.device` says 48.12 (48.13 if you built it yourself).
3. To load it every time, put that line at the very beginning of `S:Startup-Sequence`.

To get rid of it, take the line out and switch the Amiga off and on. If it does not start any more: switch it off, hold both mouse buttons while
you switch it on, choose "Boot With No Startup-Sequence" and take the line out. The ROM's own driver is in use then.

- **Not with a TF1230 or TF1232.** Their `ehide.device` would use the same port at the same time.
- **`LoadModule` works only once after power-on.** If your Startup-Sequence uses it already, as 3.2 does on a 3.1 ROM, a second line does nothing.
  Do not add IDESCSI there: a CD32 whose 3.1 ROM gets 3.2.3 this way did not start with it.
- Tried on a real A4000 and A2000 with 3.2.3 in the ROM, in an emulator also on an A1200 and A600 and with a 3.1 ROM.

## CD drives

A CD or DVD drive on the IDE port needs no other driver: IDESCSI drives it as a unit of `scsi.device`, 0 for the master and 1 for the slave. No
`atapi.device` has to be installed. A mount file that asks for `atapi.device` works too. You need two things:

1. A CD file system in `L:`. `L:CDFileSystem` comes with AmigaOS 3.2.
2. A mount file. AmigaOS 3.2 has one in `SYS:Storage/DOSDrivers/CD0`: move it with its icon to `DEVS:DOSDrivers/` and set `DEVICE=scsi.device` and
   `UNIT=0` or `UNIT=1` in the icon's tool types. Or write the file `DEVS:DOSDrivers/CD0` yourself, without an icon:

```
FileSystem      = L:CDFileSystem
Device          = scsi.device
Unit            = 1
Flags           = 0
Surfaces        = 1
SectorsPerTrack = 1
SectorSize      = 2048
Mask            = 0x7ffffffe
MaxTransfer     = 0x100000
Reserved        = 0
Interleave      = 0
LowCyl          = 0
HighCyl         = 0
Buffers         = 5
BufMemType      = 0
StackSize       = 2000
Priority        = 10
GlobVec         = -1
DosType         = 0x43443031
```

It is mounted at the next start, or at once with `Mount DEVS:DOSDrivers/CD0`. Starting the Amiga from a CD is not possible yet. ISO files are not
the driver's business: they need a program that shows a file as a drive. `DAControl` of AmigaOS 3.2 takes floppy images only.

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
