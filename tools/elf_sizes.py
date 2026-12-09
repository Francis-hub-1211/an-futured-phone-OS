#!/usr/bin/env python3
"""Print section sizes of an ELF32 file, and whether a byte string is in it.

Used to report the real cost of MCR in the ARM payload: run it on a build with
MCR and on a build without, and compare .text/.rodata/.bss.
"""
import struct
import sys


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    needle = sys.argv[2].encode() if len(sys.argv) > 2 else None
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF":
        print("not an ELF")
        return 1
    shoff = struct.unpack_from("<I", data, 0x20)[0]
    shentsize = struct.unpack_from("<H", data, 0x2E)[0]
    shnum = struct.unpack_from("<H", data, 0x30)[0]
    shstrndx = struct.unpack_from("<H", data, 0x32)[0]

    def sh(i):
        return struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize)

    strtab = sh(shstrndx)[4]
    strsz = sh(shstrndx)[5]
    names = data[strtab:strtab + strsz]
    total = 0
    rows = []
    for i in range(shnum):
        name, _type, _flags, addr, off, size = sh(i)[:6]
        end = names.find(b"\0", name)
        nm = names[name:end].decode("latin1")
        rows.append((nm, addr, size))
        if _type != 8 and nm not in (".bss", ".comment"):
            total += size
    for nm, addr, size in rows:
        print(f"{nm:24s} addr=0x{addr:08X} size={size}")
    print(f"file={path} bytes={len(data)} loadable_total={total}")
    if needle is not None:
        print(f"contains {needle!r}: {needle in data}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
