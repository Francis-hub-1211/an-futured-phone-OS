#!/usr/bin/env python3
"""Probe Nokia Series 30+ (MediaTek MAUI) firmware files in the MMM / GFH format.

Phase 5 background research only: this tool reads the flash package that ships
for a Nokia 215 (RM-1111), it does not run or modify anything. It answers one
question: can the MRE runtime on the phone be read out of this package?

Usage:
    py -3 tools/mcr_host/mcr_fwprobe.py --dir "D:/Downloads/Nokia_215.../Firmware"
    py -3 tools/mcr_host/mcr_fwprobe.py --dir ... --json out.json

The output records, for each file:
  * the readable GFH / FILE_INFO header fields,
  * the offset where the header stops and the body starts,
  * Shannon entropy of the body (8.0 = no compressible structure left),
  * duplicate 16-byte blocks and their distance (repeated plaintext under a
    block cipher, or a fixed keystream, would show up here),
  * magic signatures of known packers (ALICE, CAKE, CATD, gzip, bzip2, lzma).

Standard library only: no unicorn, no Pillow.
"""

import argparse
import collections
import glob
import json
import math
import os
import sys

GFH_MAGIC = b"MMM\x01"
SIGNATURES = {
    "alice_1": b"ALICE_1",
    "alice_2": b"ALICE_2",
    "cake": b"CAKE",
    "catd": b"CATD",
    "gzip": b"\x1f\x8b",
    "bzip2": b"BZh",
    "lzma_alone": b"\x5d\x00\x00",
    "7z": b"7z\xbc\xaf",
}


def entropy(data):
    if not data:
        return 0.0
    counts = collections.Counter(data)
    n = len(data)
    return -sum(c / n * math.log2(c / n) for c in counts.values())


def parse_gfh(data):
    """Read the FILE_INFO header. Offsets are CONFIRMED by the bytes seen."""
    info = {}
    if data[:4] != GFH_MAGIC:
        return None
    info["magic"] = data[:4].hex()
    info["header_size"] = int.from_bytes(data[4:8], "little")
    info["tag"] = data[8:24].split(b"\x00")[0].decode("latin1")
    info["total_size"] = int.from_bytes(data[0x20:0x24], "little")
    info["file_size"] = len(data)
    # 0x28 holds the offset of the payload; the second GFH at 0x38 has a
    # 12-byte header, so the encrypted/compressed body starts at 0x44.
    info["payload_offset_field"] = int.from_bytes(data[0x28:0x2c], "little")
    info["second_gfh"] = data[0x38:0x44].hex()
    body_at = 0x38 + int.from_bytes(data[0x3c:0x3e], "little")
    info["body_offset"] = body_at
    return info


def probe(path):
    data = open(path, "rb").read()
    header = parse_gfh(data)
    body = data[header["body_offset"]:] if header else data
    result = {
        "file": os.path.basename(path),
        "size": len(data),
        "header": header,
        "body_size": len(body),
        "body_entropy": round(entropy(body), 4),
        "signatures": {
            name: data.find(sig) for name, sig in SIGNATURES.items() if data.find(sig) >= 0
        },
    }
    seen = {}
    diffs = collections.Counter()
    dups = 0
    for off in range(0, len(body) - 15, 16):
        block = body[off:off + 16]
        if block in seen:
            dups += 1
            diffs[off - seen[block]] += 1
        else:
            seen[block] = off
    result["blocks_16"] = len(body) // 16
    result["duplicate_blocks_16"] = dups
    result["duplicate_deltas"] = {str(k): v for k, v in diffs.most_common(6)}
    return result


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", required=True, help="folder that holds the RM-1111 MMM files")
    ap.add_argument("--pattern", default="RM-1111_*", help="glob inside --dir (default RM-1111_*)")
    ap.add_argument("--json", default=None, help="write the result JSON here")
    args = ap.parse_args(argv)

    paths = sorted(glob.glob(os.path.join(args.dir, args.pattern)))
    if not paths:
        print("no file matched", os.path.join(args.dir, args.pattern), file=sys.stderr)
        return 2

    report = {"tool": "mcr_fwprobe", "dir": args.dir, "files": [probe(p) for p in paths]}
    for entry in report["files"]:
        h = entry["header"] or {}
        print(f'{entry["file"]}: size={entry["size"]} body@{h.get("body_offset")} '
              f'entropy={entry["body_entropy"]} dup16={entry["duplicate_blocks_16"]} '
              f'sigs={entry["signatures"] or "-"}')
    if args.json:
        os.makedirs(os.path.dirname(os.path.abspath(args.json)), exist_ok=True)
        with open(args.json, "w", encoding="utf-8") as fh:
            json.dump(report, fh, indent=2, sort_keys=True)
            fh.write("\n")
        print("wrote", args.json)
    return 0


if __name__ == "__main__":
    sys.exit(main())
