#!/usr/bin/env python3
"""mkuae.py - the WinUAE test configs for IDESCSI, made from an A4000 config. GPL-3.0-only, see LICENSE.
The paths below are those of the author's PC: change them.

Writes "IDESCSI none", "IDESCSI disk" and "IDESCSI cd" into WinUAE's
Configurations folder: an A4000 with KS 3.2.3 whose scsi.device is hidden
(roms/A4000.47.115.noscsi.rom, tools/mkrom.py), booting from a host
directory, so that DEVS:scsi.device (ours) is the one that loads.
"""
import os

SRC = r"C:\Users\Public\Documents\Amiga Files\WinUAE\Configurations\a4knew323.uae"
DST = r"C:\Users\Public\Documents\Amiga Files\Configurations"
ROM = r"C:\projects\IDESCSI\roms\A4000.47.115.noscsi.rom"
OURS = r"C:\projects\IDESCSI\roms\A4000.47.115.idescsi.rom"
BOOT = r"C:\Amiga\IDESCSI-disks\boot.hdf"
STOCK = r"C:\Users\Public\Documents\Amiga Files\roms\A4000.47.115.rom"
BOX = r"C:\Amiga\IDESCSI-test"
HDF = r"C:\Amiga\IDESCSI-disks\ide0.hdf"
ISO = r"C:\Amiga\PC0\rom\ClassicInstallCD-53.71.iso"

DROP = ("filesystem2", "hardfile2", "cdimage0", "kickstart_rom_file_id")
DESC = "IDESCSI test - A4000 KS 3.2.3 with scsi.device hidden in the ROM; ours loads from DEVS:. "


def make(lines, name, desc, extra, rom=None, pri=0):
    out = []
    for l in lines:
        k = l.split("=", 1)[0]
        if k in DROP or k.startswith("uaehf"):
            continue
        if k == "config_description":
            l = "config_description=" + (DESC if rom is None else ("IDESCSI test - A4000 KS 3.2.3, stock ROM. " if rom == STOCK else "IDESCSI test - A4000 KS 3.2.3 with IDESCSI in the ROM. ")) + desc
        elif k == "kickstart_rom_file":
            l = "kickstart_rom_file=" + (rom or ROM)
        elif k == "scsi":
            l = "scsi=false"
        out.append(l)
    out += ["filesystem2=rw,DH0:Workbench:%s,%d" % (BOX, pri), "uaehf0=dir,rw,DH0:Workbench:%s,%d" % (BOX, pri)] + extra
    with open(os.path.join(DST, name + ".uae"), "w", encoding="latin1", newline="\r\n") as f:
        f.write("\n".join(out) + "\n")
    print("wrote", name)


def main():
    lines = open(SRC, encoding="latin1").read().splitlines()
    disk = ["hardfile2=rw,:%s,0,0,0,512,0,,ide0" % HDF, "uaehf1=hdf,rw,:%s,0,0,0,512,0,,ide0" % HDF]
    cd = ["uaehf2=cd0,ro,:,0,0,0,2048,0,,ide1", "cdimage0=%s,image" % ISO]
    make(lines, "IDESCSI none", "No IDE drives.", [])
    make(lines, "IDESCSI disk", "IDE master = ide0.hdf.", disk)
    make(lines, "IDESCSI cd", "IDE master = ide0.hdf, slave = CD-ROM.", disk + cd)
    two = disk + ["hardfile2=rw,:%s,0,0,0,512,0,,ide1" % BOOT, "uaehf2=hdf,rw,:%s,0,0,0,512,0,,ide1" % BOOT]
    boot = ["hardfile2=rw,:%s,0,0,0,512,0,,ide0" % BOOT, "uaehf1=hdf,rw,:%s,0,0,0,512,0,,ide0" % BOOT]
    make(lines, "IDESCSI prep", "IDE master = ide0.hdf, slave = boot.hdf (to set the boot disk up).", two)
    # the ROM build: DH0: (the host directory) boots at priority 5, or stands back at -128
    make(lines, "IDESCSI rom none", "No IDE drives.", [], OURS, 5)
    make(lines, "IDESCSI rom disk", "IDE master = ide0.hdf; boots from the host directory.", disk, OURS, 5)
    make(lines, "IDESCSI rom cd", "IDE master = ide0.hdf, slave = CD-ROM; boots from the host directory.", disk + cd, OURS, 5)
    make(lines, "IDESCSI rom disk0", "IDE master = ide0.hdf (not bootable); the host directory at the same priority 0 must boot.", disk, OURS, 0)
    make(lines, "IDESCSI rom boot", "IDE master = boot.hdf, which it boots from.", boot, OURS, -128)
    make(lines, "IDESCSI rom bootlist", "IDE master = boot.hdf; boots from the host directory (to look at the boot list).", boot, OURS, 20)
    # the stock ROM, to compare against
    make(lines, "IDESCSI stock boot", "Stock ROM, IDE master = boot.hdf; boots from the host directory.", boot, STOCK, 20)


if __name__ == "__main__":
    main()
