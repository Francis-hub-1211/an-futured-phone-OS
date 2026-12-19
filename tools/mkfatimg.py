#!/usr/bin/env python3
"""MasstelOS - make a FAT12/16/32 image for the memory card tests.

Written from Microsoft's FAT specification (fatgen103), independently of the
C driver (src/core/mos_fat.c), so the tests check one implementation against
the other. The layout follows what card formatters produce: an MBR with one
partition starting at sector 2048 (or, with --superfloppy, the file system at
sector 0), two FATs, long file names (LFN) for names that are not plain
upper-case 8.3.

    python tools/mkfatimg.py --fat 16 --mb 16 --out build/fat/f16.img \
        --file README.TXT=hello --file "Tank City.vxp=@path/to/file" \
        --file empty.dat=

A value starting with @ is read from that file; otherwise it is the content.
"""
import argparse
import struct
import sys

SECTOR = 512


def lfn_checksum(short11):
    s = 0
    for b in short11:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def short_name(name, taken):
    """(11-byte SFN, needs_lfn). Plain upper-case 8.3 names need no LFN."""
    base, dot, ext = name.rpartition(".")
    if not dot:
        base, ext = name, ""
    ok83 = (0 < len(base) <= 8 and len(ext) <= 3 and name == name.upper()
            and all(c.isalnum() or c in "_-~!#$%&'(){}^@`" for c in base + ext))
    if ok83:
        sfn = (base.ljust(8) + ext.ljust(3)).encode("ascii")
        return sfn, False

    def clean(s):
        out = ""
        for c in s.upper():
            if c.isascii() and (c.isalnum() or c in "_-~!#$%&'(){}^@`"):
                out += c
            elif c in " .":
                continue
            else:
                out += "_"
        return out
    b, e = clean(base)[:6] or "_", clean(ext)[:3]
    for n in range(1, 100000):
        tail = "~%d" % n
        cand = (b[:8 - len(tail)] + tail).ljust(8) + e.ljust(3)
        cand = cand.encode("ascii")
        if cand not in taken:
            return cand, True
    raise SystemExit("too many similar names")


def lfn_entries(name, chk):
    units = list(name.encode("utf-16-le"))
    chars = [units[i] | units[i + 1] << 8 for i in range(0, len(units), 2)]
    if len(chars) % 13:
        chars.append(0)
    while len(chars) % 13:
        chars.append(0xFFFF)
    n = len(chars) // 13
    out = []
    for i in range(n, 0, -1):
        part = chars[(i - 1) * 13:i * 13]
        e = bytearray(32)
        e[0] = i | (0x40 if i == n else 0)
        struct.pack_into("<5H", e, 1, *part[0:5])
        e[11] = 0x0F
        e[13] = chk
        struct.pack_into("<6H", e, 14, *part[5:11])
        struct.pack_into("<2H", e, 28, *part[11:13])
        out.append(bytes(e))
    return out


def dir_entry(sfn, attr, cluster, size):
    e = bytearray(32)
    e[0:11] = sfn
    e[11] = attr
    # 2026-01-01 12:00:00
    date = ((2026 - 1980) << 9) | (1 << 5) | 1
    time = 12 << 11
    struct.pack_into("<H", e, 14, time)          # CrtTime
    struct.pack_into("<H", e, 16, date)          # CrtDate
    struct.pack_into("<H", e, 18, date)          # LstAccDate
    struct.pack_into("<H", e, 20, cluster >> 16)  # FstClusHI
    struct.pack_into("<H", e, 22, time)          # WrtTime
    struct.pack_into("<H", e, 24, date)          # WrtDate
    struct.pack_into("<H", e, 26, cluster & 0xFFFF)  # FstClusLO
    struct.pack_into("<I", e, 28, size)          # FileSize
    return bytes(e)


def geometry(fat, total):
    """Pick cluster size and FAT size so the cluster count fits the type."""
    if fat == 32:
        rsvd, root_ents = 32, 0
        spc_choices = [1, 2, 4, 8]
    else:
        rsvd, root_ents = 1, 512 if fat == 16 else 224
        spc_choices = [1, 2, 4, 8, 16, 32, 64]
    root_secs = (root_ents * 32 + SECTOR - 1) // SECTOR
    for spc in spc_choices:
        # iterate the FAT size to a fixed point
        fatsz = 1
        for _ in range(50):
            data = total - rsvd - 2 * fatsz - root_secs
            clusters = data // spc
            need = {12: (clusters + 2) * 3 // 2, 16: (clusters + 2) * 2,
                    32: (clusters + 2) * 4}[fat]
            nf = (need + SECTOR - 1) // SECTOR
            if nf == fatsz:
                break
            fatsz = nf
        if fat == 12 and clusters < 4085:
            return rsvd, root_ents, root_secs, spc, fatsz, clusters
        if fat == 16 and 4085 <= clusters < 65525:
            return rsvd, root_ents, root_secs, spc, fatsz, clusters
        if fat == 32 and clusters >= 65525:
            return rsvd, root_ents, root_secs, spc, fatsz, clusters
    raise SystemExit("no geometry for FAT%d with %d sectors" % (fat, total))


def make(fat, mb, files, superfloppy=False, label=b"MOSTEST    "):
    disk_secs = mb * 1024 * 1024 // SECTOR
    start = 0 if superfloppy else 2048
    total = disk_secs - start
    rsvd, root_ents, root_secs, spc, fatsz, clusters = geometry(fat, total)
    img = bytearray(disk_secs * SECTOR)
    if not superfloppy:
        ptype = {12: 0x01, 16: 0x06, 32: 0x0C}[fat]
        mbr = bytearray(SECTOR)
        part = bytearray(16)
        part[0] = 0
        part[4] = ptype
        struct.pack_into("<II", part, 8, start, total)
        part[1:4] = b"\xfe\xff\xff"
        part[5:8] = b"\xfe\xff\xff"
        mbr[446:462] = part
        mbr[510:512] = b"\x55\xaa"
        img[0:SECTOR] = mbr
    base = start * SECTOR
    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x58\x90" if fat == 32 else b"\xeb\x3c\x90"
    bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, spc, rsvd, 2, root_ents,
                     total if total < 0x10000 and fat != 32 else 0, 0xF8,
                     0 if fat == 32 else fatsz, 63, 255, start,
                     0 if (total < 0x10000 and fat != 32) else total)
    if fat == 32:
        struct.pack_into("<IHHIHH", bs, 36, fatsz, 0, 0, 2, 1, 6)
        bs[64] = 0x80
        bs[66] = 0x29
        struct.pack_into("<I", bs, 67, 0x1234ABCD)
        bs[71:82] = label
        bs[82:90] = b"FAT32   "
    else:
        bs[36] = 0x80
        bs[38] = 0x29
        struct.pack_into("<I", bs, 39, 0x1234ABCD)
        bs[43:54] = label
        bs[54:62] = b"FAT12   " if fat == 12 else b"FAT16   "
    bs[510:512] = b"\x55\xaa"
    img[base:base + SECTOR] = bs
    fat_off = base + rsvd * SECTOR
    root_off = fat_off + 2 * fatsz * SECTOR
    data_off = root_off + root_secs * SECTOR
    csize = spc * SECTOR
    entries = [0] * (clusters + 2)
    eoc = {12: 0xFFF, 16: 0xFFFF, 32: 0x0FFFFFFF}[fat]
    entries[0] = {12: 0xFF8, 16: 0xFFF8, 32: 0x0FFFFFF8}[fat]
    entries[1] = eoc
    nxt = 2
    if fat == 32:
        entries[2] = eoc        # root directory, one cluster to start
        nxt = 3

    def alloc(n):
        nonlocal nxt
        first = nxt
        for i in range(n):
            entries[nxt + i] = nxt + i + 1 if i < n - 1 else eoc
        nxt += n
        if nxt > clusters + 2:
            raise SystemExit("image full")
        return first

    dirents = [dir_entry(label, 0x08, 0, 0)]
    taken = set()
    for name, data in files:
        sfn, need_lfn = short_name(name, taken)
        taken.add(sfn)
        n = (len(data) + csize - 1) // csize
        first = alloc(n) if n else 0
        for i in range(n):
            off = data_off + (first + i - 2) * csize
            chunk = data[i * csize:(i + 1) * csize]
            img[off:off + len(chunk)] = chunk
        if need_lfn:
            dirents.extend(lfn_entries(name, lfn_checksum(sfn)))
        dirents.append(dir_entry(sfn, 0x20, first, len(data)))
    raw = b"".join(dirents)
    if fat == 32:
        if len(raw) > csize:
            more = (len(raw) - csize + csize - 1) // csize
            first = alloc(more)
            entries[2] = first
        chain = [2]
        while entries[chain[-1]] != eoc:
            chain.append(entries[chain[-1]])
        for i, c in enumerate(chain):
            part = raw[i * csize:(i + 1) * csize]
            off = data_off + (c - 2) * csize
            img[off:off + len(part)] = part
    else:
        if len(raw) > root_secs * SECTOR:
            raise SystemExit("root directory full")
        img[root_off:root_off + len(raw)] = raw
    table = bytearray(fatsz * SECTOR)
    if fat == 12:
        for i, v in enumerate(entries):
            o = i * 3 // 2
            if i & 1:
                table[o] = (table[o] & 0x0F) | (v << 4 & 0xF0)
                table[o + 1] = v >> 4 & 0xFF
            else:
                table[o] = v & 0xFF
                table[o + 1] = (table[o + 1] & 0xF0) | (v >> 8 & 0x0F)
    else:
        fmt = "<H" if fat == 16 else "<I"
        w = 2 if fat == 16 else 4
        for i, v in enumerate(entries):
            struct.pack_into(fmt, table, i * w, v)
    for k in range(2):
        o = fat_off + k * fatsz * SECTOR
        img[o:o + len(table)] = table
    if fat == 32:
        fsi = bytearray(SECTOR)
        struct.pack_into("<I", fsi, 0, 0x41615252)
        struct.pack_into("<III", fsi, 484, 0x61417272, clusters - (nxt - 2), nxt)
        struct.pack_into("<I", fsi, 508, 0xAA550000)
        img[base + SECTOR:base + 2 * SECTOR] = fsi
        img[base + 6 * SECTOR:base + 7 * SECTOR] = bs     # backup boot sector
        img[base + 7 * SECTOR:base + 8 * SECTOR] = fsi
    return bytes(img)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--fat", type=int, choices=(12, 16, 32), required=True)
    ap.add_argument("--mb", type=int, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--superfloppy", action="store_true")
    ap.add_argument("--file", action="append", default=[], help="NAME=content or NAME=@path")
    args = ap.parse_args()
    files = []
    for spec in args.file:
        name, _, val = spec.partition("=")
        data = open(val[1:], "rb").read() if val.startswith("@") else val.encode()
        files.append((name, data))
    img = make(args.fat, args.mb, files, args.superfloppy)
    with open(args.out, "wb") as f:
        f.write(img)


if __name__ == "__main__":
    sys.exit(main())
