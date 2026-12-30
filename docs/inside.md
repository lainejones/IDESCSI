# How it works

## Looking for drives

The 47.4 driver decides "no drive" by writing one value to the drive/head
register and expecting exactly that value back, or that value with bits 7 and
6 set, from four registers. On a board where another data line is pulled, the
test fails, the port counts as "maybe a drive", and the driver waits 32 s for
BSY to clear on the master.

IDESCSI's test (`dev/look.h`) expects no particular value. It reads status,
error and cylinder-low four times each, after two different writes and with
two different opcodes behind the read. A drive gives the same answer each
time; an undriven bus gives back what the CPU did last. A status of $FF
each time is no drive either: those are pulled-up lines. An empty port costs
about 30 ms per drive. The long wait is kept for a drive that shows a steady
busy status.

At boot a master that is not found gets a second look 250 ms later, so an empty port costs about 0.3 s in all.

## The ROM module

The driver keeps its variables in its own data section, so it cannot run in
place. In the ROM it is a packed hunk file behind a small loader
(`rom/loader.S`) that unpacks it into RAM at boot and starts it. Started that
way, the driver scans the port, puts each RDB partition on the boot list and
gives the boot nodes a ConfigDev and DiagArea like the ones the ROM's own
driver makes; strap passes a hard-disk node without them over.

In a machine that cannot have the port (the Gayle build in an A2000, say) the driver gives up at once and the loader frees the memory it was unpacked into.

Kickstart 3.1 has less room for it: about 10,600 bytes. The small form (`mkrom.py small`, `rom/small.S`) joins the driver to one piece
with its variables at the end, and packs that with a table of the places that hold an address, one byte for most of them. The loader
then has no hunk file to read. `make SMALL=1` leaves out the counters behind `IS_STATS`, the commands `IS_STATS`, `IS_TUNE`, `IS_DIAG`
and `IS_BOOT` that only our tools use (`idespeed`, `ideinfo`, `ideprobe`), `idespeed`'s other ways to move data (reads by the word, writes by the long word), and the
`$VER` string. `mkrom.py` unpacks and relocates what it made before it writes the ROM, and stops if the result is not the driver.

## Interrupts

On the A4000 the driver takes the port's interrupt (INT2, register `$DD3020`). Short waits
are still polled with the drive's interrupt switched off; a wait that has looked for about
a millisecond switches it on and the driver task sleeps until it comes. Every such sleep
has a time limit of 20 ms, after which the driver looks for itself, and three waits in a
row that end with the drive ready and no interrupt switch interrupts off: a port where
they do not arrive works as before. `idespeed ... IRQ` times the other ways (off, always,
strict) and `idespeed SETIRQ=n` sets one until the next boot. The scan at boot is polled.
The Gayle build (A600/A1200) is polled only.

## atapi.device

From the ROM the driver also answers as `atapi.device` (unit 0 master, 1 slave), so a `CD0`
mount entry written for IDEfix keeps working. IDEfix's own `atapi.device` hooks into the
stock ROM driver and does not open with this one in its place.

## The version number

The ROM tag says version 48, one above the ROM's 47, so that exec prefers
this module when both are present. That is a development choice and may
change.

## 48.10

- The loop that moves a sector is 132 bytes long and stays in the cache of a 68020 or 68030. An A1200 as it was built (68EC020, no fast
  RAM, emulated) reads 2,891 KB/s instead of 1,534.
- `CPU=68000`: compiled for the 68000 with its own multiply and divide (`dev/muldiv.S`). On a 68000 or 68010 exec's `ReadGayle()` is asked
  before the port is touched; the TF1230's port is looked for only with a 68020 or better.
- Sectors to and from odd addresses go through a buffer: a 68000 cannot move words there.

## 48.12

- Reads take the data register by the long word, two word cycles of the 16-bit port in one instruction. Writes stay words: a long write to the
  Gayle port froze a real A1200.

## 48.13

- `SMALL=1 GIVEBACK=1`, started from a ROM: when neither unit has a drive, the driver ends its task and gives back everything it took, about 35 KB. CD32
  games that start from the CD need every KB of an unexpanded machine. It takes
  about 100 bytes more, too many for a plain 3.1 ROM, so it is an option; OpenKick uses it.
