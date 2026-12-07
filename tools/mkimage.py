#!/usr/bin/env python3
"""MasstelOS - build a MOSIMG01 game image.

The image is loaded next to the payload at 0x80800000 (see src/include/mos_image.h
for the on-disk layout). Each game is one class blob right now; when the MIDP
layer lands it becomes a JAR-derived bundle with a manifest.

    python tools/mkimage.py --out build/games.img \
        --game "SNAKE:tests/data/sample.class" \
        --game "BLOCKS:tests/data/noentry.class"
"""
import argparse
import os
import struct

MAGIC = b"MOSIMG01"
VERSION = 1
HEADER_SIZE = 24
NAME_LEN = 32
ENTRY_SIZE = 40


def build_image(games):
    """games: list of (name, blob). Returns the image bytes."""
    entries = bytearray()
    blobs = bytearray()
    data_start = HEADER_SIZE + ENTRY_SIZE * len(games)

    for name, blob in games:
        offset = data_start + len(blobs)
        encoded = name.encode("ascii", "replace")[: NAME_LEN - 1]
        entries += encoded.ljust(NAME_LEN, b"\x00")
        entries += struct.pack("<II", offset, len(blob))
        blobs += blob
        # Keep each blob 4-byte aligned so the loader can hand out aligned RAM.
        padding = (-len(blobs)) % 4
        blobs += b"\x00" * padding

    total = HEADER_SIZE + len(entries) + len(blobs)
    header = MAGIC + struct.pack("<IIII", VERSION, len(games), HEADER_SIZE, total)
    return header + bytes(entries) + bytes(blobs)


def parse_image(data):
    """Minimal reader used by the tests; mirrors src/ui/image.c."""
    if len(data) < HEADER_SIZE or data[:8] != MAGIC:
        raise ValueError("not a MOSIMG01 image")
    version, count, entries_off, total = struct.unpack("<IIII", data[8:24])
    if version != VERSION:
        raise ValueError("unsupported version %d" % version)
    if total != len(data):
        raise ValueError("size field %d does not match %d bytes" % (total, len(data)))
    games = []
    for index in range(count):
        base = entries_off + index * ENTRY_SIZE
        name = data[base:base + NAME_LEN].split(b"\x00", 1)[0].decode("ascii", "replace")
        offset, size = struct.unpack("<II", data[base + 32:base + 40])
        games.append({"name": name, "offset": offset, "size": size,
                      "blob": data[offset:offset + size]})
    return {"version": version, "count": count, "games": games}


def main():
    parser = argparse.ArgumentParser(description="Build a MasstelOS game image")
    parser.add_argument("--out", required=True)
    parser.add_argument("--game", action="append", default=[], metavar="NAME:PATH",
                        help="game name and class file, repeatable")
    args = parser.parse_args()

    games = []
    for spec in args.game:
        if ":" not in spec:
            parser.error("--game expects NAME:PATH, got %r" % spec)
        name, path = spec.split(":", 1)
        with open(path, "rb") as handle:
            blob = handle.read()
        if path.endswith(".class") and blob[:4] != b"\xca\xfe\xba\xbe":
            print("warning: %s does not start with a class file magic" % path)
        games.append((name, blob))

    image = build_image(games)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as handle:
        handle.write(image)
    print("%s: %d game(s), %d bytes" % (args.out, len(games), len(image)))


if __name__ == "__main__":
    main()
