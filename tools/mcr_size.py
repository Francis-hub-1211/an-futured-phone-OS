#!/usr/bin/env python3
"""Sum .text/.rodata/.data/.bss of every object in a directory.

Used to report MCR's own code and static RAM cost for the ARM target, which is
the only measurement that is not a guess: the objects are built with the same
flags as the payload (arm-freestanding-eabi, -O2).
"""
import glob
import os
import struct
import sys


def sections(path):
    d = open(path, "rb").read()
    if d[:4] != b"\x7fELF":
        return {}
    shoff = struct.unpack_from("<I", d, 0x20)[0]
    es = struct.unpack_from("<H", d, 0x2E)[0]
    n = struct.unpack_from("<H", d, 0x30)[0]
    si = struct.unpack_from("<H", d, 0x32)[0]

    def sh(i):
        return struct.unpack_from("<IIIIIIIIII", d, shoff + i * es)

    st, ss = sh(si)[4], sh(si)[5]
    names = d[st:st + ss]
    out = {}
    for i in range(n):
        name, typ, _flags, _addr, _off, size = sh(i)[:6]
        end = names.find(b"\0", name)
        nm = names[name:end].decode("latin1")
        if nm in (".text", ".rodata", ".data", ".bss"):
            out[nm] = out.get(nm, 0) + size
        elif typ == 8:      # SHT_NOBITS without a name match
            out[".bss"] = out.get(".bss", 0) + size
    return out


def main() -> int:
    d = sys.argv[1] if len(sys.argv) > 1 else "build/mcrarm"
    tot = {".text": 0, ".rodata": 0, ".data": 0, ".bss": 0}
    rows = []
    for p in sorted(glob.glob(os.path.join(d, "*.o"))):
        s = sections(p)
        rows.append((os.path.basename(p), s))
        for k in tot:
            tot[k] += s.get(k, 0)
    for name, s in rows:
        print(f"{name:22s} text={s.get('.text',0):5d} rodata={s.get('.rodata',0):5d} "
              f"data={s.get('.data',0):4d} bss={s.get('.bss',0):6d}")
    print(f"objects={len(rows)} text={tot['.text']} rodata={tot['.rodata']} "
          f"data={tot['.data']} bss={tot['.bss']}")
    print(f"flash(.text+.rodata+.data)={tot['.text'] + tot['.rodata'] + tot['.data']} "
          f"static_ram(.data+.bss)={tot['.data'] + tot['.bss']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
