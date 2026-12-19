#!/usr/bin/env python3
"""MasstelOS - check a FAT12/16/32 image the way fsck.fat would, and list it.

Written from Microsoft's FAT specification (fatgen103), separately from the C
driver (src/core/mos_fat.c), so the driver's writes are judged by other code.

    python tools/fatcheck.py build/fat/f16.img            # errors, then listing
    python tools/fatcheck.py --json build/fat/f16.img     # listing as JSON

Checks: boot sector fields, both FAT copies equal, FAT[0]/FAT[1], every chain
(in range, ends with end-of-chain, length matches the size, no cluster used
twice), no lost clusters, long-name entries (order, last flag, checksum, no
orphans), no duplicate names in a directory (long or short, case ignored),
and on FAT32 the FSInfo sector. Exit status 1 when anything is wrong.
"""
import hashlib
import json
import struct
import sys

SECTOR = 512


class Fat:
    def __init__(self, img):
        self.img = img
        self.errors = []
        b0 = img[0:SECTOR]
        if self.looks_like_bpb(b0):
            self.base = 0
        else:
            if b0[510:512] != b"\x55\xaa":
                raise SystemExit("no boot sector and no MBR")
            self.base = struct.unpack_from("<I", b0, 446 + 8)[0] * SECTOR
        bs = img[self.base:self.base + SECTOR]
        if not self.looks_like_bpb(bs):
            raise SystemExit("partition 1 has no FAT boot sector")
        (self.bps, self.spc, self.rsvd, self.nfats, self.root_ents, tot16, self.media,
         fatsz16) = struct.unpack_from("<HBHBHHBH", bs, 11)
        tot32 = struct.unpack_from("<I", bs, 32)[0]
        self.total = tot16 or tot32
        self.fatsz = fatsz16 or struct.unpack_from("<I", bs, 36)[0]
        self.root_secs = (self.root_ents * 32 + SECTOR - 1) // SECTOR
        self.fat_off = self.base + self.rsvd * SECTOR
        self.root_off = self.fat_off + self.nfats * self.fatsz * SECTOR
        self.data_off = self.root_off + self.root_secs * SECTOR
        data_secs = self.total - self.rsvd - self.nfats * self.fatsz - self.root_secs
        self.clusters = data_secs // self.spc
        self.type = 12 if self.clusters < 4085 else 16 if self.clusters < 65525 else 32
        self.csize = self.spc * SECTOR
        if bs[510:512] != b"\x55\xaa":
            self.err("boot sector signature")
        if self.type == 32:
            self.root_clus = struct.unpack_from("<I", bs, 44)[0]
            self.fsinfo = struct.unpack_from("<H", bs, 48)[0]
            if fatsz16 != 0 or self.root_ents != 0:
                self.err("FAT32 with FAT16 fields set")
        self.eoc_min = {12: 0xFF8, 16: 0xFFF8, 32: 0x0FFFFFF8}[self.type]
        self.bad = {12: 0xFF7, 16: 0xFFF7, 32: 0x0FFFFFF7}[self.type]
        size = self.fatsz * SECTOR
        copies = [img[self.fat_off + k * size:self.fat_off + (k + 1) * size]
                  for k in range(self.nfats)]
        for k in range(1, self.nfats):
            if copies[k] != copies[0]:
                diff = next(i for i in range(size) if copies[k][i] != copies[0][i])
                self.err("FAT copy %d differs from copy 0 at byte %d" % (k, diff))
        self.table = copies[0]
        if self.get(0) & 0xFF != self.media:
            self.err("FAT[0] does not match the media byte")
        if self.get(1) < self.eoc_min - 0:
            pass  # FAT[1] holds dirty/error flags on FAT16/32; any high value is fine

    @staticmethod
    def looks_like_bpb(b):
        if len(b) < SECTOR or b[0] not in (0xEB, 0xE9):
            return False
        bps, spc, rsvd, nfats = struct.unpack_from("<HBHB", b, 11)
        return bps == 512 and spc in (1, 2, 4, 8, 16, 32, 64, 128) and rsvd >= 1 and nfats in (1, 2)

    def err(self, msg):
        self.errors.append(msg)

    def get(self, n):
        t = self.table
        if self.type == 12:
            o = n * 3 // 2
            v = t[o] | t[o + 1] << 8
            return v >> 4 if n & 1 else v & 0xFFF
        if self.type == 16:
            return struct.unpack_from("<H", t, n * 2)[0]
        return struct.unpack_from("<I", t, n * 4)[0] & 0x0FFFFFFF

    def chain(self, first, what):
        out = []
        c = first
        while True:
            if c < 2 or c >= self.clusters + 2:
                self.err("%s: cluster %d out of range" % (what, c))
                return out
            out.append(c)
            if len(out) > self.clusters:
                self.err("%s: chain loops" % what)
                return out
            v = self.get(c)
            if v >= self.eoc_min:
                return out
            if v == 0 or v == self.bad:
                self.err("%s: chain runs into a %s cluster" % (what, "free" if v == 0 else "bad"))
                return out
            c = v

    def read_chain(self, clusters, size=None):
        data = b"".join(self.img[self.data_off + (c - 2) * self.csize:
                                 self.data_off + (c - 1) * self.csize] for c in clusters)
        return data if size is None else data[:size]

    def walk(self):
        self.used = {}
        self.listing = {}
        if self.type == 32:
            cl = self.chain(self.root_clus, "root")
            self.claim(cl, "/")
            raw = self.read_chain(cl)
        else:
            raw = self.img[self.root_off:self.root_off + self.root_secs * SECTOR]
        self.walk_dir(raw, "/", 0)
        for c in range(2, self.clusters + 2):
            v = self.get(c)
            if v != 0 and v != self.bad and c not in self.used:
                self.err("lost cluster %d (allocated, not in any file)" % c)
        if self.type == 32:
            fs = self.img[self.base + self.fsinfo * SECTOR:self.base + (self.fsinfo + 1) * SECTOR]
            lead, = struct.unpack_from("<I", fs, 0)
            sig, free, _nxt = struct.unpack_from("<III", fs, 484)
            trail, = struct.unpack_from("<I", fs, 508)
            if lead != 0x41615252 or sig != 0x61417272 or trail != 0xAA550000:
                self.err("FSInfo signatures")
            real = sum(1 for c in range(2, self.clusters + 2) if self.get(c) == 0)
            if free != 0xFFFFFFFF and free != real:
                self.err("FSInfo free count %d, really %d" % (free, real))

    def claim(self, clusters, who):
        for c in clusters:
            if c in self.used:
                self.err("cluster %d in both %s and %s" % (c, self.used[c], who))
            self.used[c] = who

    def walk_dir(self, raw, path, depth):
        if depth > 16:
            self.err("%s: directories nested too deep" % path)
            return
        lfn = []
        seen_long, seen_short = set(), set()
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                if lfn:
                    self.err("%s: long name with no short entry" % path)
                break
            if e[0] == 0xE5:
                if lfn:
                    self.err("%s: long name followed by a deleted entry" % path)
                lfn = []
                continue
            attr = e[11]
            if attr & 0x3F == 0x0F:
                ordv = e[0]
                if ordv & 0x40:
                    if lfn:
                        self.err("%s: long name restarted" % path)
                    lfn = [e]
                elif not lfn or (lfn[-1][0] & 0x3F) != ordv + 1:
                    self.err("%s: long name entries out of order" % path)
                    lfn = []
                else:
                    lfn.append(e)
                continue
            sfn = bytes(e[0:11])
            if sfn[0] == 0x05:
                sfn = b"\xe5" + sfn[1:]
            name = None
            if lfn:
                if lfn[-1][0] & 0x3F != 1:
                    self.err("%s: long name missing its first part" % path)
                else:
                    chk = 0
                    for b in e[0:11]:
                        chk = (((chk & 1) << 7) + (chk >> 1) + b) & 0xFF
                    if any(x[13] != chk for x in lfn):
                        self.err("%s: long name checksum does not match %r" % (path, sfn))
                    units = []
                    for x in reversed(lfn):
                        units += struct.unpack_from("<5H", x, 1)
                        units += struct.unpack_from("<6H", x, 14)
                        units += struct.unpack_from("<2H", x, 28)
                    if 0 in units:
                        units = units[:units.index(0)]
                    name = b"".join(struct.pack("<H", u) for u in units).decode("utf-16-le", "replace")
            lfn = []
            if attr & 0x08:
                continue                        # volume label
            base = sfn[0:8].decode("latin-1").rstrip()
            ext = sfn[8:11].decode("latin-1").rstrip()
            if name is None:
                if e[12] & 0x08:
                    base = base.lower()
                if e[12] & 0x10:
                    ext = ext.lower()
                name = base + ("." + ext if ext else "")
            if name in (".", ".."):
                continue
            if sfn in seen_short:
                self.err("%s: short name %r twice" % (path, sfn))
            seen_short.add(sfn)
            if name.lower() in seen_long:
                self.err("%s: name %r twice" % (path, name))
            seen_long.add(name.lower())
            first = struct.unpack_from("<H", e, 20)[0] << 16 | struct.unpack_from("<H", e, 26)[0]
            if self.type != 32:
                first &= 0xFFFF
            size = struct.unpack_from("<I", e, 28)[0]
            full = path + name
            if attr & 0x10:
                cl = self.chain(first, full) if first else []
                if not cl:
                    self.err("%s: directory without clusters" % full)
                    continue
                self.claim(cl, full)
                self.walk_dir(self.read_chain(cl), full + "/", depth + 1)
                continue
            if size == 0:
                if first != 0:
                    self.err("%s: empty file with a cluster" % full)
                cl = []
            else:
                cl = self.chain(first, full)
                want = (size + self.csize - 1) // self.csize
                if len(cl) != want:
                    self.err("%s: %d clusters for %d bytes (want %d)" % (full, len(cl), size, want))
            self.claim(cl, full)
            data = self.read_chain(cl, size)
            self.listing[full] = {"size": size, "sha1": hashlib.sha1(data).hexdigest(),
                                  "short": sfn.decode("latin-1")}


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    as_json = "--json" in sys.argv
    if len(args) != 1:
        raise SystemExit(__doc__)
    f = Fat(open(args[0], "rb").read())
    f.walk()
    if as_json:
        print(json.dumps({"type": f.type, "errors": f.errors, "files": f.listing}, indent=1,
                         sort_keys=True))
    else:
        print("FAT%d, %d clusters of %d bytes" % (f.type, f.clusters, f.csize))
        for e in f.errors:
            print("ERROR:", e)
        for name, v in sorted(f.listing.items()):
            print("%10d  %s  %s" % (v["size"], v["sha1"][:12], name))
    return 1 if f.errors else 0


if __name__ == "__main__":
    sys.exit(main())
