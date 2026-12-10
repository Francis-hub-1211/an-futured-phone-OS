#!/usr/bin/env python3
"""MCR host-side VXP/MRE diagnostic harness (PC only, never on the phone).

Reads a packed VXP container, extracts the RO/RW images with Python zlib,
maps a guest ARM32 memory image, sets up the entry ABI that the binary itself
requires (r9 = data base, 5-word context at data_base-0x80, valid SP), and runs
the guest under Unicorn with logging.

It is a diagnostic tool, not a runtime:
  * every vm_* call is logged with raw registers and then answered by a stub
    whose return value is invented and marked as such;
  * semihosting SVCs (0x123456) are decoded per the Arm specification;
  * SVC numbers >= 0x700000 belong to this harness only (import bridge);
  * no network, no host filesystem bridge, no device access.

Run:  PYTHONPATH=.tools/py py -3 tools/mcr_host/mcr_host.py --vxp <file> [opts]
      PYTHONPATH=.tools/py py -3 tools/mcr_host/mcr_host.py --selftest
"""

import argparse
import hashlib
import json
import os
import struct
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import mcr_gfx
except ImportError as _gfx_exc:   # Pillow missing: graphics APIs stay stubs
    mcr_gfx = None
    _GFX_IMPORT_ERROR = str(_gfx_exc)
else:
    _GFX_IMPORT_ERROR = None

try:
    from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_INTR, \
        UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_MEM_READ_UNMAPPED, \
        UC_HOOK_MEM_WRITE_UNMAPPED, UC_HOOK_MEM_FETCH_UNMAPPED, UC_PROT_ALL
    from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                                   UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
                                   UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
                                   UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
                                   UC_ARM_REG_CPSR)
except ImportError as exc:  # pragma: no cover
    sys.stderr.write("unicorn is required: %s\nPYTHONPATH=.tools/py py -3 -m pip install --target .tools/py unicorn\n" % exc)
    raise SystemExit(2)

# ---------------------------------------------------------------- container ---

INFO_KEYS = ("ro_off", "ro_size", "ro_out", "rw_off", "rw_size", "rw_out",
             "zi_size", "res_off", "res_size")


def read_tag(buf, pos):
    if pos + 8 > len(buf):
        raise ValueError("tag at 0x%x out of range" % pos)
    tid, size = struct.unpack_from("<II", buf, pos)
    pos += 8
    data = buf[pos:pos + size]
    if len(data) != size:
        raise ValueError("tag 0x%x truncated" % tid)
    return tid, data, pos + size


def parse_container(path):
    buf = open(path, "rb").read()
    out = {"file": path, "size": len(buf), "sha256": hashlib.sha256(buf).hexdigest()}

    # Trailer (86 B): b"\xb4VDE10", u32 1, 64-byte signature, u32 tags_pos, 8 zero bytes.
    magic = b"\xb4VDE10"
    tpos = buf.rfind(magic)
    if tpos < 0 or tpos + 86 > len(buf):
        raise ValueError("VDE10 trailer not found")
    out["trailer_pos"] = tpos
    out["trailer_magic"] = buf[tpos:tpos + 6]
    out["trailer_version"] = struct.unpack_from("<I", buf, tpos + 6)[0]
    tags_pos = struct.unpack_from("<I", buf, tpos + 74)[0]
    out["tags_pos"] = tags_pos

    # Info: 9 u32 immediately before the u32 struct-size word (36) at tags_pos-4.
    struct_size = struct.unpack_from("<I", buf, tags_pos - 4)[0]
    if struct_size != 36:
        raise ValueError("info struct size %d != 36 at 0x%x" % (struct_size, tags_pos - 4))
    info_start = tags_pos - 4 - 36
    info = dict(zip(INFO_KEYS, struct.unpack_from("<9I", buf, info_start)))
    out["info"] = info
    out["info_offset"] = info_start
    out["struct_size"] = struct_size

    tags = []
    pos = tags_pos
    for _ in range(64):
        tid, data, pos = read_tag(buf, pos)
        if tid == 0:
            break
        tags.append(tid)
    out["tags"] = tags

    def inflate(off, comp, expected):
        raw = zlib.decompress(buf[off:off + comp])
        if len(raw) != expected:
            raise ValueError("stream at 0x%x: %d != %d" % (off, len(raw), expected))
        return raw

    ro = inflate(info["ro_off"], info["ro_size"], info["ro_out"])
    rw = inflate(info["rw_off"], info["rw_size"], info["rw_out"])
    out["ro"] = ro
    out["rw"] = rw
    out["ro_sha256"] = hashlib.sha256(ro).hexdigest()

    resdir = info["res_off"]
    resources = []
    p = resdir
    for _ in range(64):
        end = buf.find(b"\x00", p)
        if end < 0:
            raise ValueError("resource name unterminated")
        name = buf[p:end].decode("latin1")
        if not name:
            break
        roff, rsize = struct.unpack_from("<II", buf, end + 1)
        # Directory offsets are relative to the resource area base (res_off), and
        # the last entry's end equals info.res_size exactly. Using them as file
        # offsets reads the compressed RO stream instead of the resource.
        abs_off = resdir + roff
        resources.append({"name": name, "off": roff, "abs_off": abs_off,
                          "size": rsize, "data": buf[abs_off:abs_off + rsize]})
        p = end + 1 + 8
    out["resources"] = resources
    out["res_by_name"] = {r["name"]: r for r in resources}
    return out


# ------------------------------------------------------------------ layout ---

IMAGE_BASE = 0x00100000          # RO image, RW image follows at +0x3874C
STUB_PAGE = 0x00200000           # harness import bridge
IDLE_ADDR = 0x002F0000           # b . target for "app returned"
CONTEXT_PAGE = 0x01FFF000        # holds the context block at DATA_BASE-0x80
DATA_BASE = 0x02000000           # r9; RW copied here by the app itself
STACK_BASE = 0x02100000
STACK_SIZE = 0x10000
HEAP_BASE = 0x04000000
HEAP_SIZE = 0x00800000
SYM_STUB = STUB_PAGE              # vm_get_sym_entry thunk
TRAMP_BASE = STUB_PAGE + 0x100    # one 8-byte trampoline per import

SYM_SVC = 0x700001
API_SVC = 0x800000
SEMIHOST_SVC = 0x123456

# Calls with a real implementation in the host graphics backend (mcr_gfx.py).
GRAPHICS_APIS = {"vm_graphic_setcolor", "vm_graphic_set_clip",
                 "vm_graphic_active_layer", "vm_graphic_fill_rect_ex",
                 "vm_graphic_rect_ex", "vm_graphic_draw_image_from_memory",
                 "vm_graphic_create_layer", "vm_graphic_delete_layer"}


def arm_svc(imm):
    return struct.pack("<I", 0xEF000000 | (imm & 0xFFFFFF))


def arm_b_self():
    return struct.pack("<I", 0xEAFFFFFE)


# ------------------------------------------------------------------ harness --

class Harness:
    def __init__(self, container, max_insns=20_000_000, timeout_s=30,
                 trace_insns=0, log_path=None, trace_reads=False,
                 gfx_dir=None):
        self.c = container
        self.max_insns = max_insns
        self.timeout_us = int(timeout_s * 1_000_000)
        self.trace_limit = trace_insns
        self.trace_reads = trace_reads
        self.log_path = log_path
        self.mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.insns = 0
        self.insn_trace = []
        self.api_calls = []
        self.call_counts = {}
        self.svc_hits = []
        self.semihost = []
        self.faults = []
        self.writes = {}
        self.reads = {}
        self.stop_reason = "not started"
        self.return_values_invented = True
        self.stub_addrs = {}
        self.tramp_by_idx = {}
        self.string_stub_used = 0
        self.heap_ptr = HEAP_BASE
        self.alloc_sizes = {}
        self.alloc_failures = 0
        self.timers = []
        self.callbacks = {}
        self.event_runs = []
        self.resource_loads = []
        self.res_by_name = {r["name"]: r for r in container.get("resources", [])}
        self.gfx = None
        self.gfx_error = _GFX_IMPORT_ERROR
        if gfx_dir is not None:
            if mcr_gfx is None:
                raise SystemExit("graphics backend needs Pillow in .tools/py: %s"
                                 % _GFX_IMPORT_ERROR)
            self.gfx = mcr_gfx.GraphicsBackend(snap_dir=gfx_dir)
        self._map()

    # -- memory map ---------------------------------------------------------
    def _map(self):
        mu = self.mu
        ro, rw, zi = self.c["ro"], self.c["rw"], self.c["info"]["zi_size"]
        self.ro_base, self.ro_size = IMAGE_BASE, len(ro)
        self.rw_base = IMAGE_BASE + len(ro)
        self.zi_base = self.rw_base + len(rw)
        self.ctx_base = CONTEXT_PAGE
        self.heap_base = HEAP_BASE
        self.heap_size = HEAP_SIZE

        def region(addr, size):
            mu.mem_map(addr, (size + 0xFFF) & ~0xFFF, UC_PROT_ALL)

        # One contiguous image mapping: Unicorn needs page-aligned base/size.
        image_span = len(ro) + len(rw) + zi + 0x1000
        region(self.ro_base, image_span)
        region(CONTEXT_PAGE, 0x1000)
        region(DATA_BASE, 0x1_0000)          # RW/ZI destination, guarded
        region(STACK_BASE, STACK_SIZE)
        region(HEAP_BASE, HEAP_SIZE)
        region(STUB_PAGE, 0x10000)
        region(IDLE_ADDR & ~0xFFF, 0x2000)

        mu.mem_write(self.ro_base, ro)
        mu.mem_write(self.rw_base, rw)
        mu.mem_write(IDLE_ADDR, arm_b_self())
        # import bridge: vm_get_sym_entry thunk + one trampoline per import
        mu.mem_write(SYM_STUB, arm_svc(SYM_SVC) + arm_b_self())
        for i, name in enumerate(sorted(self.c["names"] if "names" in self.c else [])):
            pass
        # stack pattern for the high-water mark
        mu.mem_write(STACK_BASE, b"\xAB" * STACK_SIZE)

    # -- hooks --------------------------------------------------------------
    def install(self):
        mu = self.mu
        mu.hook_add(UC_HOOK_CODE, self._code)
        mu.hook_add(UC_HOOK_INTR, self._intr)
        mu.hook_add(UC_HOOK_MEM_WRITE, self._write)
        mu.hook_add(UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED |
                    UC_HOOK_MEM_FETCH_UNMAPPED, self._unmapped)
        if self.trace_reads:
            mu.hook_add(UC_HOOK_MEM_READ, self._read)

    def _regs(self):
        mu = self.mu
        return {n: mu.reg_read(r) for n, r in (
            ("r0", UC_ARM_REG_R0), ("r1", UC_ARM_REG_R1), ("r2", UC_ARM_REG_R2),
            ("r3", UC_ARM_REG_R3), ("r4", UC_ARM_REG_R4), ("r5", UC_ARM_REG_R5),
            ("r6", UC_ARM_REG_R6), ("r7", UC_ARM_REG_R7), ("r8", UC_ARM_REG_R8),
            ("r9", UC_ARM_REG_R9), ("r10", UC_ARM_REG_R10), ("r11", UC_ARM_REG_R11),
            ("r12", UC_ARM_REG_R12), ("sp", UC_ARM_REG_SP), ("lr", UC_ARM_REG_LR),
            ("pc", UC_ARM_REG_PC), ("cpsr", UC_ARM_REG_CPSR))}

    @staticmethod
    def _region_of(addr):
        if IMAGE_BASE <= addr < IMAGE_BASE + 0x40000:
            return "image"
        if CONTEXT_PAGE <= addr < CONTEXT_PAGE + 0x1000:
            return "context"
        if DATA_BASE <= addr < DATA_BASE + 0x1_0000:
            return "data"
        if STACK_BASE <= addr < STACK_BASE + STACK_SIZE:
            return "stack"
        if HEAP_BASE <= addr < HEAP_BASE + HEAP_SIZE:
            return "heap"
        if STUB_PAGE <= addr < STUB_PAGE + 0x10000:
            return "bridge"
        if (IDLE_ADDR & ~0xFFF) <= addr < (IDLE_ADDR & ~0xFFF) + 0x2000:
            return "idle"
        return "other"

    def _code(self, uc, address, size, user):
        self.insns += 1
        if self.trace_limit and len(self.insn_trace) < self.trace_limit:
            try:
                raw = bytes(uc.mem_read(address, size))
            except UcError:
                raw = b""
            self.insn_trace.append({"n": self.insns, "pc": address,
                                    "bytes": raw.hex(), "region": self._region_of(address)})

    def _write(self, uc, access, address, size, value, user):
        r = self._region_of(address)
        w = self.writes.setdefault(r, {"count": 0, "min": address, "max": address})
        w["count"] += 1
        w["min"] = min(w["min"], address)
        w["max"] = max(w["max"], address + size)

    def _read(self, uc, access, address, size, value, user):
        r = self._region_of(address)
        rd = self.reads.setdefault(r, {"count": 0, "min": address, "max": address})
        rd["count"] += 1
        rd["min"] = min(rd["min"], address)
        rd["max"] = max(rd["max"], address + size)

    def _unmapped(self, uc, access, address, size, value, user):
        regs = self._regs()
        kind = {1: "read", 2: "write", 4: "fetch"}.get(access, str(access))
        self.faults.append({"kind": kind, "address": address, "size": size,
                            "pc": regs["pc"], "lr": regs["lr"], "sp": regs["sp"],
                            "insn": self.insns})
        self.stop_reason = "invalid memory %s at 0x%08x" % (kind, address)
        return False   # let Unicorn stop with an error

    # -- SVC / interrupt -----------------------------------------------------
    def _intr(self, uc, intno, user):
        # Unicorn reports the PC after the 4-byte ARM SVC, so the instruction is
        # at pc-4 and that same value is the return address on the next line.
        next_pc = uc.reg_read(UC_ARM_REG_PC)
        pc = next_pc - 4
        try:
            word = struct.unpack("<I", uc.mem_read(pc, 4))[0]
        except UcError:
            self.stop_reason = "SVC at unmapped 0x%08x" % pc
            uc.emu_stop()
            return
        imm = word & 0xFFFFFF
        regs = self._regs()
        self.svc_hits.append({"pc": pc, "imm": imm, "handled": True})
        if imm == SEMIHOST_SVC:
            self._semihost(pc, word, regs)
            return
        if imm == SYM_SVC:
            name_ptr = regs["r0"]
            name = self._read_cstr(name_ptr)
            self.string_stub_used += 1
            addr = self._trampoline_for(name)
            uc.reg_write(UC_ARM_REG_R0, addr)
            uc.reg_write(UC_ARM_REG_PC, regs["lr"] & ~1)
            return
        idx = imm & 0xFFFF
        if 0x800000 <= imm <= 0x80FFFF and idx in self.tramp_by_idx:
            self._api_call(idx, pc, regs)
            uc.reg_write(UC_ARM_REG_PC, regs["lr"] & ~1)
            return
        # unknown SVC: record, stop, do not pretend
        self.svc_hits.append({"pc": pc, "word": "0x%08x" % word, "imm": imm,
                              "regs": regs, "handled": False})
        self.stop_reason = "unknown SVC 0x%x at 0x%08x" % (imm, pc)
        uc.emu_stop()

    def _read_cstr(self, addr, limit=256):
        out = bytearray()
        for i in range(limit):
            try:
                b = self.mu.mem_read(addr + i, 1)[0]
            except UcError:
                break
            if b == 0:
                break
            out.append(b)
        return out.decode("latin1", "replace")

    def _trampoline_for(self, name):
        if name not in self.stub_addrs:
            i = len(self.stub_addrs)
            addr = TRAMP_BASE + i * 8
            self.mu.mem_write(addr, arm_svc(API_SVC | i) + arm_b_self())
            self.stub_addrs[name] = addr
            self.tramp_by_idx[i] = name
        return self.stub_addrs[name]

    # -- semihosting ---------------------------------------------------------
    def _semihost(self, pc, word, regs):
        op = regs["r0"]
        rec = {"pc": pc, "word": "0x%08x" % word, "op": op, "r1": regs["r1"],
               "regs": regs, "handled": True}
        if op == 0x18:
            rec["name"] = "SYS_EXIT"
            rec["reason"] = regs["r1"]
            self.semihost.append(rec)
            self.stop_reason = "SYS_EXIT reason 0x%08x" % regs["r1"]
            self.mu.emu_stop()
            return
        if op == 0x03:
            ch = None
            try:
                ch = self.mu.mem_read(regs["r1"], 1)[0]
            except UcError:
                pass
            rec["name"] = "SYS_WRITEC"
            rec["char"] = ch
            self.semihost.append(rec)
            # Unicorn already points PC at the instruction after the SVC; the
            # spec says R0 is corrupted, so write a defined marker.
            self.mu.reg_write(UC_ARM_REG_R0, 0)
            return
        if op == 0x16:
            rec["name"] = "SYS_HEAPINFO"
            rec["note"] = "not emulated; R0 left unchanged, no block written"
            self.semihost.append(rec)
            return
        rec["name"] = "unknown semihosting op 0x%x" % op
        self.semihost.append(rec)
        self.stop_reason = "unknown semihosting op 0x%x at 0x%08x" % (op, pc)
        self.mu.emu_stop()

    # -- API logging ---------------------------------------------------------
    def _api_call(self, idx, pc, regs):
        name = self.tramp_by_idx[idx]
        count = self.call_counts.get(name, 0) + 1
        self.call_counts[name] = count
        rec = {"seq": len(self.api_calls) + 1, "api": name,
               "index": idx, "svc_pc": pc,
               "lr": regs["lr"], "sp": regs["sp"],
               "r0": regs["r0"], "r1": regs["r1"],
               "r2": regs["r2"], "r3": regs["r3"],
               "stack": self._stack_args(regs["sp"], 4)}
        if name == "vm_app_log":
            rec["cstr_candidates"] = [self._read_cstr(v) for v in
                                      (regs["r0"], regs["r1"], regs["r2"])
                                      if 0x1000 <= v < 0x10000000]
        self.api_calls.append(rec)
        self.svc_hits.append({"pc": pc, "imm": API_SVC | idx, "api": name, "handled": True})
        if name in ("vm_create_timer", "vm_create_timer_ex"):
            self.timers.append({"interval": regs["r0"], "cb": regs["r1"]})
            pid = len(self.timers)
            self.api_calls[-1]["recorded"] = {"interval": regs["r0"], "cb": regs["r1"]}
            self.mu.reg_write(UC_ARM_REG_R0, pid)
            return
        if name in ("vm_reg_sysevt_callback", "vm_reg_keyboard_callback",
                    "vm_reg_pen_callback"):
            self.callbacks[name] = regs["r0"]
            self.api_calls[-1]["recorded"] = {"cb": regs["r0"]}
        if name in GRAPHICS_APIS and self.gfx is not None:
            ret = self._gfx_call(name, regs, self.api_calls[-1])
            self.mu.reg_write(UC_ARM_REG_R0, ret)
            return
        ret = self._stub_return(name, regs)
        self.mu.reg_write(UC_ARM_REG_R0, ret)

    def _arg(self, regs, n):
        """ARM AAPCS argument n: r0-r3, then the caller's stack."""
        if n < 4:
            return regs["r%d" % n]
        try:
            return struct.unpack("<I", self.mu.mem_read(regs["sp"] + (n - 4) * 4, 4))[0]
        except UcError:
            return None

    def _gfx_call(self, name, regs, rec):
        """Run a real graphics operation and record what it changed."""
        g = self.gfx
        a = [self._arg(regs, i) for i in range(5)]
        info = {}
        ret = mcr_gfx.VM_GDI_FAILED
        if name == "vm_graphic_setcolor":
            try:
                raw = bytes(self.mu.mem_read(a[0], 8))
                w565, w888 = struct.unpack("<II", raw)
            except UcError:
                w565 = w888 = 0
                info["read_error"] = True
            ret, info = g.setcolor(w565, w888)
        elif name == "vm_graphic_set_clip":
            ret, info = g.set_clip(*[v if v is not None else 0 for v in a[:4]])
        elif name == "vm_graphic_active_layer":
            ret, info = g.active_layer(a[0])
        elif name == "vm_graphic_create_layer":
            ret, info = g.create_layer(*[v if v is not None else 0 for v in a[:5]])
        elif name == "vm_graphic_delete_layer":
            ret, info = g.delete_layer(a[0])
        elif name == "vm_graphic_fill_rect_ex":
            ret, info = g.fill_rect(*[v if v is not None else 0 for v in a[:5]])
        elif name == "vm_graphic_rect_ex":
            ret, info = g.rect_ex(*[v if v is not None else 0 for v in a[:5]])
        elif name == "vm_graphic_draw_image_from_memory":
            img_len = a[4] or 0
            try:
                data = bytes(self.mu.mem_read(a[3], img_len)) if img_len else b""
                info["buffer_region"] = self._region_of(a[3])
            except UcError:
                data = b""
                info["read_error"] = True
            ret, extra = g.draw_image_from_memory(a[0], a[1], a[2], data, img_len)
            info.update(extra)
            info["buffer_addr"] = a[3]
        else:
            info = {"note": "no implementation"}
        info["args"] = [v if v is not None else None for v in a]
        info["stack_args_used"] = name in ("vm_graphic_fill_rect_ex",
                                          "vm_graphic_rect_ex",
                                          "vm_graphic_draw_image_from_memory",
                                          "vm_graphic_create_layer")
        info["ret"] = ret
        snap = g._snap(name)
        if snap:
            info["snapshot"] = snap["file"]
        rec["gfx"] = info
        g.trace.append({"seq": rec["seq"], "api": name, "lr": rec["lr"],
                        "args": info.get("args"),
                        "pixels_changed": info.get("pixels_changed", 0),
                        "ret": ret,
                        "detail": {k: v for k, v in info.items()
                                   if k not in ("args", "ret")}})
        return ret

    def _alloc(self, size):
        size = (size + 7) & ~7
        if size <= 0 or self.heap_ptr + size > HEAP_BASE + HEAP_SIZE:
            self.alloc_failures += 1
            return 0
        p = self.heap_ptr
        self.heap_ptr += size
        self.alloc_sizes[p] = size
        return p

    def _stub_return(self, name, regs):
        # Harness stub answers. They are diagnostic, not a claim about the real
        # runtime. Memory APIs get a real bump allocator so the guest can run.
        if name == "vm_graphic_get_screen_width":
            return self.gfx.fb.w if self.gfx else 240
        if name == "vm_graphic_get_screen_height":
            return self.gfx.fb.h if self.gfx else 320
        if name in ("vm_graphic_create_layer", "vm_graphic_create_canvas",
                    "vm_graphic_create_layer_ex"):
            return 1
        if name == "vm_calloc":
            return self._alloc(regs["r0"] & 0xFFFFFFFF if regs["r0"] < 0x80000000 else 0)
        if name == "vm_realloc":
            return self._alloc(regs["r1"] & 0x7FFFFFFF)
        if name == "vm_free":
            return 0
        if name == "vm_load_resource":
            nm = self._read_cstr(regs["r0"])
            r = self.res_by_name.get(nm)
            if r is None:
                self.resource_loads.append({"name": nm, "found": False})
                return 0
            p = self._alloc(len(r["data"]))
            if not p:
                self.resource_loads.append({"name": nm, "found": True, "error": "heap"})
                return 0
            self.mu.mem_write(p, r["data"])
            if regs["r1"]:
                self.mu.mem_write(regs["r1"], struct.pack("<I", len(r["data"])))
            self.resource_loads.append({"name": nm, "found": True,
                                        "size": len(r["data"]), "ptr": p})
            return p
        if name in ("vm_file_open", "vm_midi_play_by_bytes"):
            return 0          # failure / no handle
        return 0

    def _stack_args(self, sp, n):
        vals = []
        for i in range(n):
            try:
                vals.append(struct.unpack("<I", self.mu.mem_read(sp + i * 4, 4))[0])
            except UcError:
                vals.append(None)
        return vals

    # -- entry ---------------------------------------------------------------
    def setup_entry(self, entry_off=0):
        mu = self.mu
        sp = STACK_BASE + STACK_SIZE - 8
        mu.reg_write(UC_ARM_REG_R9, DATA_BASE)
        mu.reg_write(UC_ARM_REG_SP, sp)
        mu.reg_write(UC_ARM_REG_LR, IDLE_ADDR)
        mu.reg_write(UC_ARM_REG_PC, self.ro_base + entry_off)
        cpsr = mu.reg_read(UC_ARM_REG_CPSR)
        mu.reg_write(UC_ARM_REG_CPSR, cpsr & ~(1 << 5))   # ARM state
        # context block at data_base-0x80: SP, sym entry, heap_base, heap_limit, stack_size
        ctx = DATA_BASE - 0x80
        mu.mem_write(ctx, struct.pack("<5I", sp, SYM_STUB, self.heap_base,
                                      self.heap_base + self.heap_size, 3072))
        # The ADS start-up returns through the new stack: two words as MREmu leaves
        # them, [SP] = 0 and [SP+4] = idle target, so the first "return" parks.
        mu.mem_write(sp, struct.pack("<II", 0, IDLE_ADDR))
        self.ctx = ctx
        self.initial_sp = sp
        self.entry = self.ro_base + entry_off

    def run(self):
        t0 = time.time()
        try:
            self.mu.emu_start(self.entry, IDLE_ADDR, timeout=self.timeout_us,
                              count=self.max_insns)
            if self.stop_reason == "not started":
                pc = self.mu.reg_read(UC_ARM_REG_PC)
                self.stop_reason = ("stopped at idle/return pc=0x%08x" % pc
                                    if pc in (IDLE_ADDR, IDLE_ADDR + 4)
                                    else "stopped at pc=0x%08x" % pc)
        except UcError as exc:
            self.stop_reason = "%s (%s)" % (self.stop_reason if self.stop_reason != "not started" else "UcError", exc)
        self.elapsed = time.time() - t0
        self._stack_profile()

    def fire_events(self, rounds=1):
        """Call the registered timer callbacks once per round, then park again.

        Timer callbacks are the only callbacks whose address and interval the
        app hands to the runtime explicitly; no event id is guessed.
        """
        for rd in range(rounds):
            for i, t in enumerate(list(self.timers)):
                cb = t["cb"]
                thumb = cb & 1
                addr = cb & ~1
                if not addr:
                    continue
                sp = STACK_BASE + STACK_SIZE - 8
                self.mu.mem_write(sp, struct.pack("<II", 0, IDLE_ADDR))
                self.mu.reg_write(UC_ARM_REG_SP, sp)
                self.mu.reg_write(UC_ARM_REG_LR, IDLE_ADDR)
                self.mu.reg_write(UC_ARM_REG_PC, addr)
                cpsr = self.mu.reg_read(UC_ARM_REG_CPSR) & ~(1 << 5)
                if thumb:
                    cpsr |= 1 << 5
                self.mu.reg_write(UC_ARM_REG_CPSR, cpsr)
                pc_before = addr
                before = len(self.api_calls)
                try:
                    self.mu.emu_start(addr, IDLE_ADDR, timeout=self.timeout_us,
                                      count=self.max_insns)
                    res = "returned"
                except UcError as exc:
                    res = "fault: %s" % exc
                self.event_runs.append({"timer": i + 1, "cb": cb,
                                        "pc": pc_before,
                                        "api_delta": len(self.api_calls) - before,
                                        "result": res})

    def _stack_profile(self):
        data = bytes(self.mu.mem_read(STACK_BASE, STACK_SIZE))
        touched = [i for i in range(0, STACK_SIZE, 4) if data[i:i + 4] != b"\xAB" * 4]
        self.stack_lowest = STACK_BASE + (min(touched) if touched else STACK_SIZE)
        self.stack_used = STACK_BASE + STACK_SIZE - self.stack_lowest

    # -- report --------------------------------------------------------------
    def summary(self):
        regs = self._regs()
        return {
            "container": {k: self.c[k] for k in ("file", "size", "sha256", "ro_sha256")},
            "info": self.c["info"],
            "resources": len(self.c["resources"]),
            "tags": self.c["tags"],
            "entry": self.entry,
            "context_addr": self.ctx,
            "data_base": DATA_BASE,
            "initial_sp": self.initial_sp,
            "layout": {"ro": [self.ro_base, self.ro_size], "rw": [self.rw_base, len(self.c["rw"])],
                       "zi": [self.zi_base, self.c["info"]["zi_size"]],
                       "stack": [STACK_BASE, STACK_SIZE], "heap": [HEAP_BASE, HEAP_SIZE],
                       "context": [CONTEXT_PAGE, 0x1000]},
            "insns": self.insns,
            "elapsed_s": round(self.elapsed, 3),
            "stop_reason": self.stop_reason,
            "regs_at_stop": regs,
            "api_calls": len(self.api_calls),
            "api_unique": len(self.call_counts),
            "call_counts": self.call_counts,
            "semihosting": [{k: v for k, v in s.items() if k != "regs"} for s in self.semihost],
            "svc_unknown": [s for s in self.svc_hits if not s.get("handled")],
            "faults": self.faults,
            "stack_used": self.stack_used,
            "stack_lowest": self.stack_lowest,
            "writes": {k: {"count": v["count"], "min": v["min"], "max": v["max"]}
                       for k, v in self.writes.items()},
            "reads": {k: {"count": v["count"], "min": v["min"], "max": v["max"]}
                      for k, v in self.reads.items()} if self.trace_reads else "not traced",
            "stub_returns_invented": True,
            "timers": self.timers,
            "callbacks": self.callbacks,
            "event_runs": self.event_runs,
            "heap_used": self.heap_ptr - HEAP_BASE,
            "heap_allocations": len(self.alloc_sizes),
            "heap_failures": self.alloc_failures,
            "resource_loads": self.resource_loads,
            "graphics": self._gfx_summary(),
        }

    def _gfx_summary(self):
        if self.gfx is None:
            return {"enabled": False,
                    "reason": self.gfx_error or "not requested"}
        g = self.gfx
        return {
            "enabled": True,
            "canvas": [g.fb.w, g.fb.h],
            "canvas_format": "RGBA8888 host canvas (not the panel format)",
            "pixels_written": g.fb.px_writes,
            "clip_final": [g.fb.clip.x1, g.fb.clip.y1, g.fb.clip.x2, g.fb.clip.y2],
            "color_final": list(g.fb.color),
            "snapshots": g.snaps,
            "decode_errors": g.errors,
            "layers": {str(k): v for k, v in g.layers.items()},
            "final_digest": g.fb.region_digest(),
        }


# ----------------------------------------------------------------- selftest --

def selftest():
    checks = []

    def ok(name, cond, detail=""):
        checks.append((name, bool(cond), detail))

    # 1. ARM arithmetic + SVC hook
    mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    mu.mem_map(0x10000, 0x1000)
    mu.mem_write(0x10000, bytes.fromhex("0100a0e3" "030080e2" "563412ef" "feffffea"))
    seen = []

    def intr(uc, n, u):
        seen.append((n, uc.reg_read(UC_ARM_REG_PC)))
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_PC) + 4)

    mu.hook_add(UC_HOOK_INTR, intr)
    mu.emu_start(0x10000, 0x10000 + 16, count=10)
    ok("arm add executes", mu.reg_read(UC_ARM_REG_R0) == 4, hex(mu.reg_read(UC_ARM_REG_R0)))
    ok("svc interrupt seen", seen and seen[0][0] == 2, repr(seen))
    # Unicorn reports PC after the SVC; the instruction is 4 bytes lower.
    ok("svc pc is next insn", seen and seen[0][1] == 0x1000C, repr(seen))

    # 2. memory hook + unmapped fault
    mu2 = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    mu2.mem_map(0x20000, 0x2000)
    mu2.mem_write(0x20000, bytes.fromhex("34109fe5" "003081e5" "feffffea"))
    mu2.mem_write(0x20000 + 0x34 + 8, struct.pack("<I", 0x21000))
    w = []
    mu2.hook_add(UC_HOOK_MEM_WRITE, lambda uc, a, ad, sz, v, u: w.append(ad))
    mu2.emu_start(0x20000, 0x20008, count=10)
    ok("write hook fires", w and w[0] == 0x21000, repr(w))
    f = []
    mu2.hook_add(UC_HOOK_MEM_READ_UNMAPPED,
                 lambda uc, a, ad, sz, v, u: f.append(ad) or False)
    mu2.mem_write(0x20000, bytes.fromhex("0030a0e3" "009091e5"))  # mov r3,#0; ldr r9,[r1]
    mu2.reg_write(UC_ARM_REG_R1, 0x99000)                        # unmapped
    try:
        mu2.emu_start(0x20000, 0x20008, count=2)
    except UcError:
        pass
    ok("unmapped read reported", bool(f), repr(f))

    # 3. print & exit
    for name, cond, detail in checks:
        print("%-26s %s %s" % (name, "PASS" if cond else "FAIL", detail))
    return 0 if all(c[1] for c in checks) else 1


# --------------------------------------------------------------------- main --

def main(argv=None):
    ap = argparse.ArgumentParser(description="MCR host diagnostic harness")
    ap.add_argument("--vxp")
    ap.add_argument("--out", default="docs/mcr/diagnostics")
    ap.add_argument("--max-insns", type=int, default=20_000_000)
    ap.add_argument("--timeout", type=float, default=30.0)
    ap.add_argument("--trace-insns", type=int, default=200)
    ap.add_argument("--trace-reads", action="store_true")
    ap.add_argument("--json", action="store_true", help="print only JSON summary")
    ap.add_argument("--events", type=int, default=0,
                    help="after the app parks, call each timer callback N times")
    ap.add_argument("--gfx", action="store_true",
                    help="enable the host framebuffer graphics backend")
    ap.add_argument("--gfx-dir", default=None,
                    help="write frame PNGs here (default <out>/frames)")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest()
    if not args.vxp:
        ap.error("--vxp or --selftest required")

    c = parse_container(args.vxp)
    # names are taken from the RO blob (the import strings live there)
    import re
    c["names"] = sorted(set(m.group(0).decode()
                            for m in re.finditer(rb"vm_[a-z0-9_]{2,40}", c["ro"])))
    gfx_dir = None
    if args.gfx:
        gfx_dir = args.gfx_dir or os.path.join(args.out, "frames")
    h = Harness(c, max_insns=args.max_insns, timeout_s=args.timeout,
                trace_insns=args.trace_insns,
                trace_reads=args.trace_reads, gfx_dir=gfx_dir)
    h.install()
    h.setup_entry(0)
    if h.gfx:
        h.gfx.initial_snapshot()
    h.run()
    if args.events:
        h.fire_events(args.events)
    if h.gfx:
        h.gfx.final_snapshot()
    s = h.summary()

    os.makedirs(args.out, exist_ok=True)
    base = os.path.join(args.out, "tankcity_run")
    with open(base + ".json", "w", encoding="utf-8") as fh:
        json.dump({"summary": s, "api_calls": h.api_calls,
                   "insn_trace": h.insn_trace,
                   "svc_hits": h.svc_hits}, fh, indent=1)
    if h.gfx:
        with open(os.path.join(args.out, "graphics_trace.json"), "w",
                  encoding="utf-8") as fh:
            json.dump({"backend": "mcr_gfx", "trace": h.gfx.trace,
                       "snapshots": h.gfx.snaps,
                       "summary": s["graphics"]}, fh, indent=1)
    with open(base + ".txt", "w", encoding="utf-8") as fh:
        fh.write("MCR host harness run\n")
        fh.write("file      : %s\n" % s["container"]["file"])
        fh.write("sha256    : %s\n" % s["container"]["sha256"])
        fh.write("ro sha256 : %s\n" % s["container"]["ro_sha256"])
        fh.write("entry     : 0x%08x  data_base 0x%08x  ctx 0x%08x\n"
                 % (s["entry"], s["data_base"], s["context_addr"]))
        fh.write("insns     : %d in %.3fs\n" % (s["insns"], s["elapsed_s"]))
        fh.write("stop      : %s\n" % s["stop_reason"])
        fh.write("stack used: %d bytes (lowest 0x%08x)\n" % (s["stack_used"], s["stack_lowest"]))
        fh.write("api calls : %d (%d unique)\n" % (s["api_calls"], s["api_unique"]))
        for k, v in sorted(s["call_counts"].items()):
            fh.write("  %-40s %d\n" % (k, v))
        for sh in s["semihosting"]:
            fh.write("semihost  : %s\n" % sh)
        for fl in s["faults"]:
            fh.write("fault     : %s\n" % fl)
        fh.write("regs at stop:\n")
        for k, v in s["regs_at_stop"].items():
            fh.write("  %-5s 0x%08x\n" % (k, v))

    if args.json:
        print(json.dumps(s, indent=1))
    else:
        print("file      :", s["container"]["file"])
        print("sha256    :", s["container"]["sha256"])
        print("ro sha256 :", s["container"]["ro_sha256"], "(expected 444f318c...936b37)")
        print("entry     : 0x%08x  data_base 0x%08x" % (s["entry"], s["data_base"]))
        print("ran       : %d instructions in %.3fs" % (s["insns"], s["elapsed_s"]))
        print("stop      :", s["stop_reason"])
        print("stack used:", s["stack_used"], "bytes, lowest 0x%08x" % s["stack_lowest"])
        print("api calls :", s["api_calls"], "(%d unique)" % s["api_unique"])
        for k, v in sorted(s["call_counts"].items()):
            print("   %-40s %d" % (k, v))
        print("semihost  :", [sh.get("name") for sh in s["semihosting"]])
        print("faults    :", s["faults"])
        gs = s["graphics"]
        if gs.get("enabled"):
            print("gfx       : canvas %dx%d, %d pixels written, %d snapshots, digest %s"
                  % (gs["canvas"][0], gs["canvas"][1], gs["pixels_written"],
                     len(gs["snapshots"]), gs["final_digest"]))
            for sp in gs["snapshots"]:
                print("   snap %-12s %s" % (sp["tag"], sp["file"]))
        print("reports   :", base + ".txt", base + ".json")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
