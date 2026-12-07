#!/usr/bin/env python3
"""MasstelOS - wrap a payload in the UMS9117 DHTB image header.

The phone's loaders (BootROM download mode via FDL1, boot0's payload loader)
expect a 0x200-byte DHTB header at the load address and then jump to
`base + 0x200`. A flat binary therefore has to be linked at `0x80100200` and
prefixed with this header before it is uploaded or flashed - otherwise the
entry point lands 0x200 bytes into the code.

Layout used here (little-endian, matching spd_dump's parser):

    0x000  u32 magic    0x42544844 ("DHTB")
    0x004  u32 version  1
    0x030  u32 size     payload length, excluding the 0x200 header
    0x200  payload      first instruction = entry point

The signature block that follows a signed image is not emitted: our payloads are
unsigned, which is exactly what the download-mode path and a boot chain with its
checks patched open accept.

    python tools/mkdhtb.py build/masstelos.bin build/masstelos.dhtb
"""
import argparse
import struct
import sys

MAGIC = 0x42544844  # "DHTB" read as little-endian u32
VERSION = 1
HEADER_SIZE = 0x200
SIZE_OFFSET = 0x30


def build(payload):
    """Returns header + payload bytes for a raw payload image."""
    header = bytearray(HEADER_SIZE)
    struct.pack_into("<II", header, 0, MAGIC, VERSION)
    struct.pack_into("<I", header, SIZE_OFFSET, len(payload))
    return bytes(header) + payload


def main():
    parser = argparse.ArgumentParser(description="Wrap a flat payload in a DHTB image")
    parser.add_argument("raw")
    parser.add_argument("out")
    args = parser.parse_args()

    try:
        with open(args.raw, "rb") as handle:
            payload = handle.read()
    except OSError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 1
    if not payload:
        print("error: %s is empty" % args.raw, file=sys.stderr)
        return 1

    image = build(payload)
    with open(args.out, "wb") as handle:
        handle.write(image)
    print("%s: %d bytes image (%d payload + 0x%x header)"
          % (args.out, len(image), len(payload), HEADER_SIZE))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
