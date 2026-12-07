#!/usr/bin/env python3
"""MasstelOS - upload helper for the phone (spreadtrum_flash front-end).

Nothing here talks to USB itself: it drives the `spreadtrum_flash` tool from
ilyakurdyukov (or a compatible build) that you install on the PC. The exact
sub-command syntax differs between builds, so the argument templates below are
data, not magic. Check them against your build first:

    spreadtrum_flash --help

Safety rules built into this script:
  * `backup` must be run before `payload` unless you pass --allow-no-backup.
  * Nothing is written to flash by this tree: `payload` only uploads code into
    RAM and, with --execute, jumps to it.
  * Without --run every command is printed instead of executed.

Usage:
    python tools/flash.py backup  --out dumps --tool path/to/spreadtrum_flash
    python tools/flash.py payload --bin build/masstelos.dhtb \
        --image build/games.img --execute --run

The payload layout used by the uploader:
    0x80100000  masstelos.dhtb (0x200 DHTB header, code entered at 0x80100200)
    0x80800000  games.img      (MOSIMG01 image, must be <= 8 MiB)

The DHTB wrapper is required: the FDL exec command jumps to address + 0x200, so
a flat binary would start 0x200 bytes into the code.
"""
import argparse
import os
import struct
import subprocess
import sys

PAYLOAD_ADDR = 0x80100000
PAYLOAD_CODE_ADDR = 0x80100200  # entry: DHTB header is 0x200 bytes
IMAGE_ADDR = 0x80800000
MAX_IMAGE = 8 * 1024 * 1024
DHTB_MAGIC = 0x42544844
DHTB_HEADER = 0x200

# Verified against the partition list in docs/hardware/MASSTELOS_HARDWARE_REPORT.md:
# the Nokia TA-1272 firmware ships boot0/boot1/kernel/user with the flasher's
# partition flags 0x80000001..0x80000004.
PARTITIONS = [
    ("boot0", "0x80000001"),
    ("boot1", "0x80000002"),
    ("kernel", "0x80000003"),
    ("user", "0x80000004"),
]

# Templates. {tool} is the executable, the rest are filled per command.
# NOTE: verify each argument against `spreadtrum_flash --help` before trusting it;
# upstream renamed options between releases.
BACKUP_TEMPLATE = ["{tool}", "read_flash", "{partition_flag}", "{out_path}"]
LOAD_TEMPLATE = ["{tool}", "write_memory", "{addr}", "{path}"]
EXEC_TEMPLATE = ["{tool}", "exec", "{addr}"]


def run_or_print(cmd, execute):
    printable = " ".join(cmd)
    print(("$ " if execute else "# ") + printable)
    if not execute:
        return 0
    try:
        return subprocess.call(cmd)
    except FileNotFoundError:
        print("error: tool not found: %s" % cmd[0], file=sys.stderr)
        return 127


def cmd_backup(args):
    os.makedirs(args.out, exist_ok=True)
    failures = 0
    for name, flag in PARTITIONS:
        out_path = os.path.join(args.out, "%s.bin" % name)
        if os.path.exists(out_path) and not args.force:
            print("# keeping existing %s (use --force to re-read)" % out_path)
            continue
        cmd = [part.format(tool=args.tool, partition_flag=flag, out_path=out_path)
               for part in BACKUP_TEMPLATE]
        failures += 1 if run_or_print(cmd, args.run) else 0
    if failures:
        print("%d backup command(s) failed" % failures, file=sys.stderr)
        return 1
    if args.run:
        print("backup complete: %s" % args.out)
    return 0


def backup_present(directory):
    return all(os.path.exists(os.path.join(directory, "%s.bin" % name)) for name, _ in PARTITIONS)


def check_payload(path):
    """The loader jumps to +0x200, so the payload must carry a DHTB header."""
    with open(path, "rb") as handle:
        head = handle.read(0x34)
    if len(head) < 0x34 or struct.unpack_from("<I", head, 0)[0] != DHTB_MAGIC \
            or struct.unpack_from("<I", head, 4)[0] != 1:
        print("error: %s is not a DHTB image (build/masstelos.dhtb)." % path, file=sys.stderr)
        print("       Run ./build.sh; the flat .bin has no header and would start"
              " 0x200 bytes into the code.", file=sys.stderr)
        return False
    declared = struct.unpack_from("<I", head, 0x30)[0]
    actual = os.path.getsize(path) - DHTB_HEADER
    if declared > actual:
        print("error: %s declares 0x%x payload bytes but holds 0x%x"
              % (path, declared, actual), file=sys.stderr)
        return False
    return True


def cmd_payload(args):
    if not os.path.exists(args.bin):
        print("error: payload not found: %s" % args.bin, file=sys.stderr)
        return 1
    if not check_payload(args.bin):
        return 1
    image_size = None
    if args.image:
        if not os.path.exists(args.image):
            print("error: image not found: %s" % args.image, file=sys.stderr)
            return 1
        image_size = os.path.getsize(args.image)
        if image_size > MAX_IMAGE:
            print("error: image is %d bytes, limit is %d" % (image_size, MAX_IMAGE), file=sys.stderr)
            return 1
        with open(args.image, "rb") as handle:
            if handle.read(8) != b"MOSIMG01":
                print("error: %s is not a MOSIMG01 image" % args.image, file=sys.stderr)
                return 1

    if not args.allow_no_backup and args.run and not backup_present(args.backup_dir):
        print("refusing to upload: no backup in %s." % args.backup_dir, file=sys.stderr)
        print("Run `python tools/flash.py backup --out %s --run` first," % args.backup_dir, file=sys.stderr)
        print("or pass --allow-no-backup if you already have dumps elsewhere.", file=sys.stderr)
        return 1

    steps = [(args.bin, PAYLOAD_ADDR)]
    if args.image:
        steps.append((args.image, IMAGE_ADDR))

    print("# %s at 0x%08x, code entered at 0x%08x"
          % (args.bin, PAYLOAD_ADDR, PAYLOAD_CODE_ADDR))
    for path, addr in steps:
        cmd = [part.format(tool=args.tool, addr="0x%08x" % addr, path=path)
               for part in LOAD_TEMPLATE]
        rc = run_or_print(cmd, args.run)
        if rc:
            return rc

    if args.execute:
        cmd = [part.format(tool=args.tool, addr="0x%08x" % PAYLOAD_ADDR) for part in EXEC_TEMPLATE]
        rc = run_or_print(cmd, args.run)
        if rc:
            return rc
    if args.run:
        print("uploaded; payload at 0x%08x, code entered at 0x%08x%s"
              % (PAYLOAD_ADDR, PAYLOAD_CODE_ADDR, " and started" if args.execute else ""))
    else:
        print("# dry run only. Add --run to actually talk to the phone.")
    return 0


def main():
    parser = argparse.ArgumentParser(description="MasstelOS upload helper")
    parser.add_argument("--tool", default="spreadtrum_flash", help="path to spreadtrum_flash")
    parser.add_argument("--run", action="store_true", help="execute the commands (default: print only)")
    sub = parser.add_subparsers(dest="command", required=True)

    def add_common(target):
        # Also accept --tool/--run after the sub-command, which is how the docs
        # show it. SUPPRESS keeps a value given before the sub-command intact.
        target.add_argument("--tool", default=argparse.SUPPRESS, help=argparse.SUPPRESS)
        target.add_argument("--run", action="store_true", default=argparse.SUPPRESS,
                            help=argparse.SUPPRESS)

    backup = sub.add_parser("backup", help="read all four partitions before doing anything else")
    add_common(backup)
    backup.add_argument("--out", default="dumps")
    backup.add_argument("--force", action="store_true", help="re-read partitions that already exist")
    backup.set_defaults(func=cmd_backup)

    payload = sub.add_parser("payload", help="upload the payload and optional game image into RAM")
    add_common(payload)
    payload.add_argument("--bin", default="build/masstelos.dhtb")
    payload.add_argument("--image", default="build/games.img")
    payload.add_argument("--execute", action="store_true", help="jump to the payload after loading")
    payload.add_argument("--backup-dir", default="dumps")
    payload.add_argument("--allow-no-backup", action="store_true")
    payload.set_defaults(func=cmd_payload)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
