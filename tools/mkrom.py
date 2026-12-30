#!/usr/bin/env python3
"""mkrom.py - Kickstart ROM images for IDESCSI. GPL-3.0-only.

  mkrom.py list    IN.rom
  mkrom.py remove  IN.rom OUT.rom [module]
  mkrom.py replace IN.rom OUT.rom LOADER.hunk DRIVER [module]
  mkrom.py small   IN.rom OUT.rom SMALL.hunk DRIVER [module]
  mkrom.py module  OUT.module SMALL.hunk DRIVER

'remove' hides a resident module (default scsi.device) from exec by clearing
its match word, and fixes the ROM checksum. Nothing else in the image moves.

'replace' puts IDESCSI where that module was: a ROMTag, the name and id
strings, the loader (rom/loader.S, PC-relative) and behind it the driver's
hunk file, packed (pack.py). The rest of the old module's room is cleared.
The ROM keeps its size and every other module its place.

'small' does the same with less room (rom/small.S): the driver joined to one
piece with a short table of its addresses. Kickstart 3.1 needs it.

'module' writes what 'small' puts into the ROM as a module of its own, a hunk
file with one CODE hunk, for programs that put ROMs together.

The input is never written to.
"""
import os
import struct
import sys

NAME = b"scsi.device\0"
VERSION = 48


def tags(d):
    base = 0x1000000 - len(d)
    for o in range(0, len(d) - 26, 2):
        if d[o:o + 2] == b"\x4a\xfc" and struct.unpack(">I", d[o + 2:o + 6])[0] == base + o:
            end, fl, ver, ty, pri, name, ids, init = struct.unpack(">IBBBbIII", d[o + 6:o + 26])
            n = name - base
            s = d[n:d.index(b"\0", n)].decode("latin1") if 0 <= n < len(d) else "?"
            yield o, end - base, ver, pri, s


def checksum(d):
    """the value for the checksum long (at size - 24) that makes the image sum to $FFFFFFFF"""
    total = 0
    for i in range(0, len(d), 4):
        if i == len(d) - 24:
            continue
        total += struct.unpack(">I", d[i:i + 4])[0]
        if total > 0xFFFFFFFF:
            total = (total & 0xFFFFFFFF) + 1
    return 0xFFFFFFFF - total


def find(d, want):
    hit = [t for t in tags(d) if t[4] == want]
    if len(hit) != 1:
        sys.exit("mkrom: found %d modules named %s" % (len(hit), want))
    return hit[0][0], hit[0][1]


def check_ide(d):
    """the A3000's scsi.device is for its SCSI chip: with a driver for IDE in its place the machine has no disks"""
    if any("A3000 bonus" in t[4] or t[4] == "scsi.device" and t[2] == 36 for t in tags(d)):
        sys.exit("mkrom: this ROM is for the A3000, which has SCSI. IDESCSI is for IDE: it would lose its disks")


def code_hunk(path):
    """the one CODE hunk of a linked file that must have no relocations"""
    d = open(path, "rb").read()
    pos = [0]

    def L():
        v = struct.unpack(">I", d[pos[0]:pos[0] + 4])[0]
        pos[0] += 4
        return v

    assert L() == 0x3F3 and L() == 0, "not a hunk file"
    n = L(); L(); L()
    for _ in range(n):
        L()
    assert n == 1, "one hunk expected, got %d" % n
    code = None
    while pos[0] < len(d):
        t = L() & 0x3FFFFFFF
        if t == 0x3E9:
            k = L(); code = d[pos[0]:pos[0] + k * 4]; pos[0] += k * 4
        elif t == 0x3EC:
            if L():
                sys.exit("mkrom: the loader has absolute relocations - it must be PC-relative")
        elif t == 0x3F2:
            break
        else:
            sys.exit("mkrom: unexpected hunk %x in the loader" % t)
    assert code, "no code hunk"
    return code


def joined(path):
    """the driver's hunks as one piece, bss last: (bytes without bss, length with it, start, table, how many addresses)"""
    d = open(path, "rb").read()
    pos = 0

    def L():
        nonlocal pos
        v = struct.unpack(">I", d[pos:pos + 4])[0]
        pos += 4
        return v

    assert L() == 0x3F3 and L() == 0, "the driver is not a hunk file"
    n = L(); L(); L()
    size = [(L() & 0x3FFFFFFF) * 4 for _ in range(n)]
    base = [sum(size[:i]) for i in range(n)]
    img = bytearray(sum(size))
    used = h = 0
    rel = []
    while h < n:
        t = L() & 0x3FFFFFFF
        if t in (0x3E9, 0x3EA):
            k = L() * 4
            img[base[h]:base[h] + k] = d[pos:pos + k]
            pos += k
            used = max(used, base[h] + k)
        elif t == 0x3EB:
            L()
        elif t == 0x3EC:
            while True:
                k = L()
                if not k:
                    break
                to = L()
                rel += [(base[h] + L(), base[to]) for _ in range(k)]
        elif t == 0x3F2:
            h += 1
        else:
            sys.exit("mkrom: unexpected hunk %x in the driver" % t)
    table = bytearray()
    last = 0
    for at, add in sorted(rel):
        img[at:at + 4] = struct.pack(">I", struct.unpack(">I", img[at:at + 4])[0] + add)
        step, last = at - last, at
        assert step % 2 == 0 and step > 0, "an address at an odd place"
        while step > 510:
            table.append(0)
            step -= 510
        table.append(step // 2)
    start = [struct.unpack(">I", img[o + 22:o + 26])[0] for o in range(0, used - 26, 2)
             if img[o:o + 2] == b"\x4a\xfc" and struct.unpack(">I", img[o + 2:o + 6])[0] == o]
    assert len(start) == 1, "no ROMTag in the driver"
    assert used + len(table) <= len(img), "the table does not fit into the bss"
    return bytes(img[:used]), len(img), start[0], bytes(table), len(rel)


def unjoined(blob, total):
    """what rom/small.S makes of it, at address 0"""
    from pack import unpack
    size, used, start, count = struct.unpack(">4I", blob[:16])
    m = bytearray(unpack(blob[16:], total))
    m += b"\0" * (size - len(m))
    a, t = 0, used
    while count:
        if m[t]:
            a += m[t] * 2
            count -= 1
        else:
            a += 510
        m[t] = 0
        t += 1
    return bytes(m), start


def smallblob(loader, driver, base, flags=1, pri=10):
    """ROMTag, strings, loader and packed driver for the address base; and the places in it that hold an address"""
    from pack import pack
    code = code_hunk(loader)
    img, size, start, table, count = joined(driver)
    data = struct.pack(">4I", size, len(img), start, count) + pack(img + table)
    assert unjoined(data, len(img) + len(table)) == (img + b"\0" * (size - len(img)), start), "the packed driver does not unpack"
    at = img.find(b"IDESCSI ")
    assert at >= 0, "no id string in the driver"
    strings = NAME + img[at:img.index(b"\0", at) + 1]
    strings += b"\0" * (-(26 + len(strings) + base) % 4)
    blob = strings + code + data
    blob += b"\0" * (-(26 + len(blob)) % 4)
    tag = struct.pack(">HIIBBBBIII", 0x4AFC, base, base + 26 + len(blob), flags, VERSION, 3, pri,
                      base + 26, base + 26 + len(NAME), base + 26 + len(strings))
    return tag + blob, (2, 6, 14, 18, 22)


def small(a):
    want = a[5] if len(a) > 5 else "scsi.device"
    d = bytearray(open(a[1], "rb").read())
    check_ide(d)
    o, end = find(d, want)
    blob, _ = smallblob(a[3], a[4], 0x1000000 - len(d) + o, d[o + 10] & 0x7F, d[o + 13])
    if len(blob) > end - o:
        sys.exit("mkrom: %d bytes - %d more than the old module's %d" % (len(blob), len(blob) - end + o, end - o))
    d[o:end] = blob + b"\0" * (end - o - len(blob))
    if len([t for t in tags(d) if o <= t[0] < end]) != 1:
        sys.exit("mkrom: the packed driver looks like a ROMTag somewhere - change it and build again")
    d[len(d) - 24:len(d) - 20] = struct.pack(">I", checksum(d))
    open(a[2], "wb").write(d)
    print("mkrom: %s at $%06x: %d of %d bytes used (%d free)" % (a[2], o, len(blob), end - o, end - o - len(blob)))
    return 0


def module(a):
    blob, at = smallblob(a[2], a[3], 0)
    n = len(blob) // 4
    open(a[1], "wb").write(struct.pack(">8I", 0x3F3, 0, 1, 0, 0, n, 0x3E9, n) + blob
                           + struct.pack(">%dI" % (len(at) + 5), 0x3EC, len(at), 0, *at, 0, 0x3F2))
    print("mkrom: %s, %d bytes in the ROM" % (a[1], len(blob)))
    return 0


def replace(a):
    from pack import pack
    want = a[5] if len(a) > 5 else "scsi.device"
    d = bytearray(open(a[1], "rb").read())
    base = 0x1000000 - len(d)
    check_ide(d)
    o, end = find(d, want)
    flags, pri = d[o + 10] & 0x7F, d[o + 13]          # as the old module's, without RTF_AUTOINIT
    code = code_hunk(a[3])
    drv = open(a[4], "rb").read()
    assert drv[:4] == b"\x00\x00\x03\xf3" and len(drv) % 4 == 0, "the driver is not a hunk file"
    packed = pack(drv)
    at = drv.find(b"IDESCSI ")                        # the driver's own id string, up to its NUL
    assert at >= 0, "no id string in the driver"
    strings = NAME + drv[at:drv.index(b"\0", at) + 1]
    strings += b"\0" * (-(o + 26 + len(strings)) % 4)   # the loader starts on a long
    name_at = o + 26
    id_at = name_at + len(NAME)
    init_at = name_at + len(strings)
    tag = struct.pack(">HIIBBBBIII", 0x4AFC, base + o, base + end, flags, VERSION, 3, pri,
                      base + name_at, base + id_at, base + init_at)
    blob = tag + strings + code + struct.pack(">I", len(drv)) + packed
    room = end - o
    if len(blob) > room:
        sys.exit("mkrom: %d bytes - %d more than the old module's %d" % (len(blob), len(blob) - room, room))
    d[o:end] = blob + b"\0" * (room - len(blob))
    if len([t for t in tags(d) if o <= t[0] < end]) != 1:
        sys.exit("mkrom: the packed driver looks like a ROMTag somewhere - change it and build again")
    d[len(d) - 24:len(d) - 20] = struct.pack(">I", checksum(d))
    open(a[2], "wb").write(d)
    print("mkrom: %s at $%06x: %d of %d bytes used (%d free): tag+strings %d, loader %d, driver %d packed to %d"
          % (a[2], o, len(blob), room, room - len(blob), 26 + len(strings), len(code), len(drv), len(packed)))
    return 0


def main(a):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    if len(a) >= 5 and a[0] == "small":
        return small(a)
    if len(a) >= 4 and a[0] == "module":
        return module(a)
    if len(a) >= 5 and a[0] == "replace":
        return replace(a)
    if len(a) >= 2 and a[0] == "list":
        d = open(a[1], "rb").read()
        for o, end, ver, pri, s in tags(d):
            print("%06x-%06x v%-3d pri %4d  %s" % (o, end, ver, pri, s))
        return 0
    if len(a) >= 3 and a[0] == "remove":
        want = a[3] if len(a) > 3 else "scsi.device"
        d = bytearray(open(a[1], "rb").read())
        o, end = find(d, want)
        d[o:o + 2] = b"\0\0"
        d[len(d) - 24:len(d) - 20] = struct.pack(">I", checksum(d))
        open(a[2], "wb").write(d)
        print("%s hidden at $%06x (%d bytes), checksum $%08x -> %s" % (want, o, end - o, checksum(d), a[2]))
        return 0
    print(__doc__)
    return 20


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
