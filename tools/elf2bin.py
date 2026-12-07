#!/usr/bin/env python3
"""MasstelOS - ELF32 (ARM) to flat binary converter + sanity checks.

The payload is uploaded as raw bytes to a fixed address, so the ELF has to be
flattened. Doing it here (instead of objcopy) keeps the build working on a
machine with no binutils installed.

    python tools/elf2bin.py build/masstelos.elf build/masstelos.bin
"""
import argparse
import struct
import sys

PT_LOAD = 1
EM_ARM = 40


class ElfError(Exception):
    pass


def parse(data):
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ElfError("not an ELF file")
    if data[4] != 1:
        raise ElfError("only ELF32 is supported")
    if data[5] != 1:
        raise ElfError("only little-endian ELF is supported")

    e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags, \
        e_ehsize, e_phentsize, e_phnum = struct.unpack_from("<HHIIIIIHHH", data, 16)

    if e_machine != EM_ARM:
        raise ElfError("expected EM_ARM (40), found %d" % e_machine)
    if e_phentsize != 32:
        raise ElfError("unexpected program header size %d" % e_phentsize)

    segments = []
    for index in range(e_phnum):
        base = e_phoff + index * e_phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = \
            struct.unpack_from("<IIIIIIII", data, base)
        if p_type == PT_LOAD and p_filesz > 0:
            segments.append({"offset": p_offset, "vaddr": p_vaddr, "paddr": p_paddr,
                             "filesz": p_filesz, "memsz": p_memsz})
    if not segments:
        raise ElfError("no loadable segments")
    return {"entry": e_entry, "segments": segments, "flags": e_flags}


def flatten(data, elf):
    low = min(s["paddr"] for s in elf["segments"])
    high = max(s["paddr"] + s["filesz"] for s in elf["segments"])
    image = bytearray(high - low)
    for seg in elf["segments"]:
        start = seg["paddr"] - low
        image[start:start + seg["filesz"]] = data[seg["offset"]:seg["offset"] + seg["filesz"]]
    return low, bytes(image)


def main():
    parser = argparse.ArgumentParser(description="Flatten an ARM ELF into an uploadable binary")
    parser.add_argument("elf")
    parser.add_argument("out")
    args = parser.parse_args()

    with open(args.elf, "rb") as handle:
        data = handle.read()
    try:
        elf = parse(data)
    except ElfError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 1

    low, image = flatten(data, elf)
    with open(args.out, "wb") as handle:
        handle.write(image)

    print("entry:      0x%08x" % elf["entry"])
    print("load base:  0x%08x" % low)
    print("image size: %d bytes" % len(image))
    if not (low <= elf["entry"] < low + len(image)):
        print("error: entry point is outside the loaded image", file=sys.stderr)
        return 1
    # UMS9117: the image is loaded at 0x80100000 and entered at +0x200, after
    # the DHTB header that tools/mkdhtb.py prepends.
    if low != 0x80100200:
        print("warning: base is not 0x80100200 (link.ld + DHTB); see docs/BUILD_AND_FLASH.md",
              file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
