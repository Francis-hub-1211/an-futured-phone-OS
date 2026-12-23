#!/usr/bin/env python3
"""MasstelOS - fails the build when the compiler may emit unaligned accesses.

With the MMU off every address is strongly ordered memory to a Cortex-A7, and
an unaligned load there is a data abort: the payload would stop the phone.
Reads the build attributes (ARM "Addenda to the ABI", Tag_CPU_unaligned_access)
of one object compiled with the payload's flags. It has to be an object: the
linker keeps only the first file's attributes.

    python tools/check_align.py build/align_probe.o
"""
import struct
import sys

SHT_ARM_ATTRIBUTES = 0x70000003
TAG_UNALIGNED = 34


def uleb(b, i):
    v = shift = 0
    while True:
        c = b[i]
        i += 1
        v |= (c & 0x7f) << shift
        shift += 7
        if not c & 0x80:
            return v, i


def unaligned_access(data):
    """The tag's value; 0 (the ABI's default) when it is absent."""
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("not a little-endian ELF32 object")
    shoff, = struct.unpack_from("<I", data, 32)
    shentsize, shnum = struct.unpack_from("<HH", data, 46)
    for n in range(shnum):
        typ, _, _, off, size = struct.unpack_from("<5I", data, shoff + n * shentsize + 4)
        if typ != SHT_ARM_ATTRIBUTES:
            continue
        b = data[off:off + size]
        if b[:1] != b"A":
            raise ValueError("unknown attribute format")
        i = 5                                   # version, vendor section length
        i = b.index(0, i) + 1                   # "aeabi"
        if b[i] != 1:                           # Tag_File
            raise ValueError("no file attributes")
        i += 5
        value = 0
        while i < len(b):
            tag, i = uleb(b, i)
            if tag == 32:                       # compatibility: number and string
                _, i = uleb(b, i)
                i = b.index(0, i) + 1
            elif tag in (4, 5) or (tag > 32 and tag & 1):
                i = b.index(0, i) + 1           # strings
            else:
                v, i = uleb(b, i)
                if tag == TAG_UNALIGNED:
                    value = v
        return value
    raise ValueError("no ARM attributes")


def main():
    with open(sys.argv[1], "rb") as f:
        value = unaligned_access(f.read())
    if value:
        sys.exit("error: this compiler emits unaligned accesses for the payload; "
                 "they abort with the MMU off (see ARM_TARGET in build.sh)")
    print("payload: aligned accesses only")


if __name__ == "__main__":
    main()
