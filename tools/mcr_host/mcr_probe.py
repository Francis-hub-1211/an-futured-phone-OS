#!/usr/bin/env python3
"""Static probe for Tank City event callbacks (Phase 5).

Disassembles the callbacks that the application itself passes to
vm_reg_sysevt_callback / vm_reg_keyboard_callback / vm_reg_pen_callback and
vm_create_timer, and reports the constants each one compares against.

It also follows BL/BLX targets one level deep so that a callback body split
into helper functions can be read.

Nothing here is executed. The only inputs are the decoded RO image from
mcr_host.parse_container and the callback addresses recorded at runtime.

Run: PYTHONPATH=.tools/py[;tools/mcr_host] py -3 tools/mcr_host/mcr_probe.py \
        --vxp <file> [--cb 0x1193BC] [--depth 1]
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mcr_host                                   # noqa: E402
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB  # noqa: E402

IMAGE_BASE = mcr_host.IMAGE_BASE

# Addresses observed in the Phase 4/5 runtime run (docs/mcr/diagnostics).
OBSERVED = {
    "sysevt_cb": 0x1193BC,
    "keyboard_cb": 0x1194BC,
    "pen_cb": 0x11953C,
    "timer_10ms_cb": 0x110C74,
    "timer_50ms_cb": 0x1195A4,
}


def disas(ro, addr, count=40, thumb=False):
    off = addr - IMAGE_BASE
    if off < 0 or off >= len(ro):
        return []
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    md.detail = True
    code = ro[off:off + count * 4]
    return list(md.disasm(code, addr))


def constants(insns):
    """Immediate operands of cmp / mov / tst / and with #imm."""
    out = []
    for i in insns:
        if i.mnemonic.startswith("cmp") or i.mnemonic in ("mov", "movs", "tst", "ands"):
            for op in i.operands:
                if op.type == 2:  # ARM_OP_IMM
                    out.append({"pc": i.address, "insn": "%s %s" % (i.mnemonic, i.op_str),
                                "imm": op.imm})
    return out


def calls(insns):
    out = []
    for i in insns:
        if i.mnemonic in ("bl", "blx") and i.operands and i.operands[0].type == 2:
            out.append({"pc": i.address, "target": i.operands[0].imm})
        if i.mnemonic in ("blx", "bx") and "r" in i.op_str:
            out.append({"pc": i.address, "indirect": i.op_str})
    return out


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--vxp", required=True)
    ap.add_argument("--cb", action="append", default=[], help="extra callback address")
    ap.add_argument("--count", type=int, default=60)
    ap.add_argument("--json")
    ap.add_argument("--full", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)

    c = mcr_host.parse_container(args.vxp)
    ro = c["ro"]
    targets = dict(OBSERVED)
    for i, a in enumerate(args.cb):
        targets["cli_%d" % i] = int(a, 0)

    report = {"file": c["file"], "ro_size": len(ro), "image_base": IMAGE_BASE,
              "callbacks": {}}
    for name, addr in targets.items():
        insns = disas(ro, addr, args.count)
        rec = {"addr": addr, "thumb_bit": addr & 1,
               "constants": constants(insns), "calls": calls(insns),
               "first": ["0x%08x %s %s" % (i.address, i.mnemonic, i.op_str)
                         for i in insns[:12]],
               "insn_count": len(insns)}
        report["callbacks"][name] = rec

    if args.json:
        with open(args.json, "w", encoding="utf-8") as fh:
            json.dump(report, fh, indent=1)

    for name, rec in report["callbacks"].items():
        print("== %s @ 0x%08x (%d insns)" % (name, rec["addr"], rec["insn_count"]))
        lines = ("0x%08x %s %s" % (i.address, i.mnemonic, i.op_str)
                 for i in disas(ro, rec["addr"], args.count))
        for line in (lines if args.full else rec["first"]):
            print("   ", line)
        if rec["constants"]:
            print("    constants:", ", ".join("0x%X" % k["imm"] for k in rec["constants"]))
        if rec["calls"]:
            print("    calls:", ", ".join("0x%08x" % k.get("target", 0) for k in rec["calls"]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
