#!/usr/bin/env python3
"""MasstelOS - convert the host runner's PPM frame to PNG.

Used to look at the UI without a phone. Pure Python (zlib + struct), so it works
on a machine without Pillow.

    python tools/fb2png.py frame.ppm frame.png
"""
import argparse
import struct
import sys
import zlib


def read_ppm(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if not data.startswith(b"P6"):
        raise ValueError("expected P6 PPM")
    fields = []
    pos = 2
    while len(fields) < 3:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            while pos < len(data) and data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1
    width, height, maxval = fields
    if maxval != 255:
        raise ValueError("only 8-bit PPM is supported")
    pixels = data[pos:pos + width * height * 3]
    if len(pixels) != width * height * 3:
        raise ValueError("truncated PPM")
    return width, height, pixels


def write_png(path, width, height, rgb):
    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)  # filter: none
        raw += rgb[y * stride:(y + 1) * stride]

    def chunk(tag, payload):
        body = tag + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as handle:
        handle.write(png)


def main():
    parser = argparse.ArgumentParser(description="PPM to PNG for MasstelOS frames")
    parser.add_argument("ppm")
    parser.add_argument("png")
    args = parser.parse_args()
    try:
        width, height, pixels = read_ppm(args.ppm)
    except ValueError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 1
    write_png(args.png, width, height, pixels)
    print("%s: %dx%d" % (args.png, width, height))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
