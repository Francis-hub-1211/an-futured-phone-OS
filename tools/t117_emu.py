#!/usr/bin/env python3
"""MasstelOS - runs the phone payload (the real ARM ELF) on a model UMS9117.

The CPU is Unicorn (pip install unicorn); the registers the OS uses are
modelled here from the same facts the drivers were written from: system timer,
AON gates, GIC-400 and the pike2 timer with real IRQ entry, ADI and the
SC2720's registers, SPI/LCDC, keypad, USB log endpoint, a memory card (--card,
a FAT image; else an empty slot), and the AUD/VBC blocks with their two 320-sample FIFOs drained at 48 kHz.

What it is good for: the payload's own code, startup, exception paths, order
of register writes, and the sound that would leave the speaker (a WAV file).
A block whose clock gate is off is not mapped, so touching it aborts the CPU
as it does on the phone. What it cannot show: whether the facts themselves
are right for the TA-1272. Passing here is not DEVICE VERIFIED.

    python3 tools/t117_emu.py build/masstelos.elf --ms 6000 \\
        --keys 2500:ok,3200:down --wav /tmp/out.wav --shot 5000:/tmp/a.png
"""
import argparse
import struct
import sys
import wave
import zlib

from unicorn import (UC_ARCH_ARM, UC_ERR_FETCH_UNMAPPED, UC_ERR_READ_UNMAPPED,
                     UC_ERR_WRITE_UNMAPPED, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_ARM, Uc,
                     UcError)
from unicorn.arm_const import (UC_ARM_REG_CP_REG, UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_SP, UC_ARM_REG_SPSR, UC_CPU_ARM_CORTEX_A7)

WFI = 0xE320F003
KEYS = {"up": 0x04, "down": 0x05, "left": 0x06, "right": 0x07, "ok": 0x01, "sl": 0x08, "sr": 0x09,
        "star": 0x2A, "hash": 0x23, **{str(i): 0x30 + i for i in range(10)}}


class Emu:
    def __init__(self, elf, keymap, verbose=False, card=None, mips=60):
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A7)
        self.verbose = verbose
        self.mips = mips
        self.us = 3_000_000.0       # the boot chain ran for a while
        self.insns = 0
        self.keymap = keymap
        self.log = b""
        self.errors = []
        uc.mem_map(0x80000000, 64 << 20)
        entry = self.load(elf)
        # registers nobody models specially read back what was written
        self.regs = {}
        self.pmic = {0xC00: 0xA003, 0xC04: 0x2720, 0x280: 0x0002, 0x180: 0, 0x25C: 0x69,
                     0x200: 30, 0x204: 20, 0x208: 12, 0x20C: 17158, 0x314: 0x4, 0x234: 0x0F00,
                     0xE18: 0, 0xA0C: 0x40, 0xA18: 0x40, 0xA20: 2600, 0xC14: 0}
        self.pmic_log = []
        self.adi_addr = 0
        self.gate_on = {}
        self.remap = []
        self.fifo = [[], []]        # DAC0 right, DAC1 left
        self.fifo_pos = [[0, 0], [0, 0]]    # read, write pointers
        self.audio_t = None
        self.heard = []             # (left, right, open) at 48 kHz since the DAC first ran
        self.underruns = 0
        self.vbc_enabled_us = None
        self.pike = {"load": 0, "ctl": 0, "en": 0, "raw": 0, "next": None}
        self.irqs = 0
        self.irq_active = False
        self.frames = 0
        self.lcd_done = None
        self.usb_tr = 0
        self.kpd_raw = 0
        self.kpd_status = 0
        self.power_down = False
        self.unaligned = {}
        self.card = card            # bytearray, block addressed (SDHC)
        self.sd_st = 0
        self.sd_app = False
        for base, size in ((0x12000000, 0x10000), (0x20000000, 0x01600000),
                           (0x40200000, 0x100000), (0x40600000, 0x10000), (0x70B00000, 0x1000),
                           (0x71300000, 0x3000)):
            self.mmio(base, size)
        uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self.on_ram, begin=0x80000000,
                    end=0x83FFFFFF) if verbose == "align" else None
        uc.reg_write(UC_ARM_REG_CPSR, 0xD3)         # SVC, IRQ and FIQ masked, secure
        uc.reg_write(UC_ARM_REG_PC, entry)
        self.pc = entry

    def load(self, path):
        data = open(path, "rb").read()
        entry, phoff = struct.unpack_from("<II", data, 24)
        phentsize, phnum = struct.unpack_from("<HH", data, 42)
        for i in range(phnum):
            typ, off, va, _, filesz, _, _, _ = struct.unpack_from("<8I", data, phoff + i * phentsize)
            if typ == 1 and filesz:
                # RAM is not zero after a real load: the payload must clear its own .bss
                self.uc.mem_write(va, data[off:off + filesz])
                self.uc.mem_write(va + filesz, b"\xa5" * (2 << 20))
        return entry

    def mmio(self, base, size):
        self.uc.mmio_map(base, size, self.rd, base, self.wr, base)

    def on_ram(self, uc, access, addr, size, value, _):
        if addr % size:
            pc = uc.reg_read(UC_ARM_REG_PC)
            self.unaligned[pc] = self.unaligned.get(pc, 0) + 1

    # ------------------------------------------------------------ registers
    def rd(self, uc, off, size, base):
        a = base + off
        self.us += 0.1
        if a == 0x4023000C:                         # 1 ms counter
            self.us += 1.0
            return int(self.us / 1000) & 0xFFFFFFFF
        if a == 0x1200200C:                         # GICC_IAR
            if self.irq_line():
                self.irq_active = True
                return 60
            return 1023
        if 0x40600000 <= a < 0x40601000:
            if a == 0x40600030:
                return 0x400                        # write FIFO empty
            if a == 0x4060002C:
                reg = (self.adi_addr - 0x40608000) & 0xFFF
                return (reg & 0xFFC) << 16 | self.pmic_read(reg)
            return 0
        if base == 0x70B00000:
            if off == 0x28:
                return 1 << 8                       # sent
            if off == 0x34:
                return 1 << 7                       # FIFO empty, not busy
            if off == 0:
                return {0xDA: 0x00, 0xDB: 0x93, 0xDC: 0x05}.get(self.regs.get(a, 0) >> 8, 0)
        if a == 0x2080011C:                         # LCDC irq.raw
            return int(self.lcd_done is not None and self.us >= self.lcd_done)
        if a == 0x20300000 + 0x2C:                  # SDHCI clock control
            v = self.regs.get(a, 0) & ~(7 << 24)
            return v | (2 if v & 1 else 0)
        if a == 0x20300000 + 0x30:
            return self.sd_st
        if a == 0x20201BE0 + 5 * 32 + 8:
            return self.regs.get(a, 0) | 1 << 18    # USB transfer done
        if base == 0x20000000 and 0x20200000 <= a < 0x20201000:
            return 0
        if a == 0x40250008:
            return self.kpd_raw
        if a == 0x4025002C:
            return self.kpd_status
        if base == 0x40050000:
            p = self.pike
            self.pike_run()
            return {0x00: p["load"], 0x10: p["ctl"],
                    0x14: p["en"] | p["raw"] << 1 | (p["raw"] & p["en"]) << 2}.get(off, 0)
        if base == 0x40020000 and off in (0xBC, 0xC0):
            self.audio_run()
            return self.fifo_state(0 if off == 0xBC else 1)
        return self.regs.get(a & ~3, 0) >> (8 * (a & 3)) & ((1 << 8 * size) - 1)

    def wr(self, uc, off, size, value, base):
        a = base + off
        self.us += 0.1
        if 0x402E0000 <= a < 0x402E3000:            # AON APB: write, set, clear
            r = 0x402E0000 + (a & 0xFFF)
            op = (a - 0x402E0000) >> 12
            v = self.regs.get(r, 0)
            v = value if op == 0 else v | value if op == 1 else v & ~value
            self.regs[r] = v & 0xFFFFFFFF
            self.gates()
            return
        if a == 0x40600028:
            self.adi_addr = value
            return
        if 0x40608000 <= a < 0x40609000:
            self.pmic_write(a - 0x40608000, value & 0xFFFF)
            return
        if a == 0x12002010:
            self.irq_active = False
            return
        if a in (0x12001180, 0x12001184, 0x12001188):
            r = a - 0x80
            self.regs[r] = self.regs.get(r, 0) & ~value
            return
        if a in (0x12001100, 0x12001104, 0x12001108):
            self.regs[a] = self.regs.get(a, 0) | value
            return
        if a == 0x40250010:
            self.kpd_raw = 0
            return
        if a == 0x20300030:
            self.sd_st &= ~value
            return
        if a == 0x2030000C:
            self.sd_command(value)
            return
        if a == 0x20201BE0 + 5 * 32 + 0x14:
            ptr, _, n = struct.unpack("<IHH", bytes(uc.mem_read(value, 8)))
            self.log += bytes(uc.mem_read(ptr, n))
            return
        if a == 0x20800000 and value & 8:
            self.frames += 1
            self.lcd_done = self.us + 26000
        if a == 0x20800114:                         # irq.clr
            self.lcd_done = None if value & 1 else self.lcd_done
            return
        if base == 0x40050000:
            self.pike_write(off, value)
            return
        if base == 0x40020000:
            if off in (0x1000, 0x1004):
                self.audio_run()
                ch = 0 if off == 0x1000 else 1
                if len(self.fifo[ch]) >= 320:
                    self.errors.append("FIFO %d overflow at %.1f ms" % (ch, self.ms()))
                    return
                v = value & 0xFFFF
                self.fifo[ch].append(v - 0x10000 if v & 0x8000 else v)
                self.fifo_pos[ch][1] = (self.fifo_pos[ch][1] + 1) % 320
                return
            if off == 0:
                self.audio_run()
                for ch in (0, 1):
                    if value >> ch & 1:
                        self.fifo[ch] = []
                        self.fifo_pos[ch] = [0, 0]
                return
            self.audio_run()
        if base == 0x40000000:
            self.audio_run()
        if size == 4:
            self.regs[a] = value & 0xFFFFFFFF
        else:
            sh = 8 * (a & 3)
            m = ((1 << 8 * size) - 1) << sh
            self.regs[a & ~3] = self.regs.get(a & ~3, 0) & ~m | (value << sh) & m

    # ---------------------------------------------------------------- PMIC
    def pmic_read(self, reg):
        if reg == 0x280:
            return self.pmic.get(reg, 0) & ~2 | (0 if self.power_down else 2)
        if reg == 0x200:                            # seconds run
            return int(self.us / 1e6) % 60
        return self.pmic.get(reg, 0)

    def pmic_write(self, reg, value):
        if 0x300 <= reg < 0x330 and (reg in (0x300, 0x308) or reg >= 0x320 or
                                     (reg == 0x310 and value & 1)):
            self.errors.append("eFuse write %03x = %04x" % (reg, value))
        if reg == 0x310:                            # eFuse: read start, clear done
            st = self.pmic.get(0x314, 0) & ~0x10
            self.pmic[0x314] = st | 0x10 if value & 2 else st
            value &= ~6
        self.pmic[reg] = value
        self.pmic_log.append((self.ms(), reg, value))

    def speaker_open(self):
        return (self.pmic.get(0x724, 0) & 0x2001) == 0x2001 and self.pmic.get(0x728, 0) & 0x40

    # ---------------------------------------------------------------- card
    def sd_command(self, tr):
        cmd, arg = tr >> 24, self.regs.get(0x20300008, 0)
        app, self.sd_app = self.sd_app, cmd == 55
        if self.card is None:
            self.sd_st = 1 << 15 | 1 << 16 if cmd else 1
            return
        resp = {8: arg & 0xFFF, 41: 0xC0FF8000 if app else 0, 3: 0x12340000}.get(cmd, 0x900)
        self.regs[0x20300010] = resp
        self.sd_st = 1
        if cmd in (17, 24):
            buf, at = self.regs.get(0x20300058, 0), arg * 512
            self.us += 60                           # 512 bytes, 4 bits at 25 MHz, and access
            if at + 512 > len(self.card):
                self.sd_st = 1 << 15 | 1 << 20
            elif cmd == 17:
                self.uc.mem_write(buf, bytes(self.card[at:at + 512]))
                self.sd_st |= 2
            else:
                self.card[at:at + 512] = self.uc.mem_read(buf, 512)
                self.sd_st |= 2

    # --------------------------------------------------------------- clocks
    def gates(self):
        eb0 = self.regs.get(0x402E0000, 0)
        for name, base, size, on in (
                ("aud", 0x40000000, 0x1000, eb0 & 7 << 17 == 7 << 17),
                ("vbc", 0x40020000, 0x2000, eb0 & 7 << 17 == 7 << 17),
                ("pike2", 0x40050000, 0x1000,
                 eb0 & 1 << 11 and self.regs.get(0x402E0134, 0) & 1 << 11)):
            if bool(on) != bool(self.gate_on.get(name)):
                # Changing the memory map from inside a register write upsets
                # Unicorn (a stray prefetch abort with the MMU on): stop here,
                # and let run_until do it before the next instruction.
                self.gate_on[name] = bool(on)
                self.remap.append((bool(on), base, size))
                self.uc.emu_stop()
        if self.regs.get(0x402E0008, 0) & 3 << 18:  # AUD and VBC held in reset
            for r in [r for r in self.regs if 0x40000000 <= r < 0x40022000]:
                del self.regs[r]
            self.fifo = [[], []]
            self.fifo_pos = [[0, 0], [0, 0]]
            self.audio_t = None

    # --------------------------------------------------------------- pike2
    def pike_write(self, off, value):
        p = self.pike
        if off == 0:
            p["load"] = value
        elif off == 0x10:
            if value & 2 and not p["ctl"] & 2:
                p["next"] = self.us + max(p["load"], 1) * 1e6 / 32768
            p["ctl"] = value & 3
        elif off == 0x14:
            p["en"] = value & 1
            if value & 8:
                p["raw"] = 0

    def pike_run(self):
        p = self.pike
        while p["ctl"] & 2 and p["next"] is not None and self.us >= p["next"]:
            p["raw"] = 1
            p["next"] = p["next"] + max(p["load"], 1) * 1e6 / 32768 if p["ctl"] & 1 else None

    def irq_line(self):
        self.pike_run()
        return bool(self.pike["raw"] and self.pike["en"] and self.gate_on.get("pike2") and
                    self.regs.get(0x12001000, 0) & 1 and self.regs.get(0x12002000, 0) & 1 and
                    self.regs.get(0x12001104, 0) >> 28 & 1 and self.regs.get(0x12002004, 0) > 0xA0 and
                    not self.irq_active)

    # --------------------------------------------------------------- sound
    def fifo_state(self, ch):
        r, w = self.fifo_pos[ch]
        n = len(self.fifo[ch])
        return r << 9 | w | (1 << 18 if n == 0 else 0) | (1 << 19 if n >= 320 else 0)

    def audio_run(self):
        r = self.regs
        running = (r.get(0x40000000, 0) & 5 == 5 and r.get(0x40020018, 0) & 3 == 3 and
                   r.get(0x400200C8, 0) & 3 == 3 and r.get(0x4000000C, 0) & 0x80FF == 0x80B1)
        if not running or not self.gate_on.get("vbc"):
            self.audio_t = None
            return
        if self.audio_t is None:
            self.audio_t = self.us
        n = int((self.us - self.audio_t) * 0.048)
        if n <= 0:
            return
        self.audio_t += n / 0.048
        muted = r.get(0x4000000C, 0) >> 14 & 1
        codec = self.pmic.get(0x830, 0) & 0x14 == 0x14 and self.pmic.get(0x718, 0) & 0x5300 == 0x5300
        is_open = bool(self.speaker_open() and codec and not muted)
        gain = r.get(0x40020044, 0)
        for _ in range(n):
            s = []
            for ch in (1, 0):
                if self.fifo[ch]:
                    s.append(self.fifo[ch].pop(0))
                    self.fifo_pos[ch][0] = (self.fifo_pos[ch][0] + 1) % 320
                else:
                    s.append(0)
                    self.underruns += ch
            self.heard.append((self.us, s[0], s[1], is_open, gain))

    # ----------------------------------------------------------------- CPU
    def ms(self):
        return self.us / 1000 - 3000

    def enter(self, mode, vector, lr):
        """What the core does on an exception."""
        uc = self.uc
        cpsr = uc.reg_read(UC_ARM_REG_CPSR)
        vbar = uc.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 12, 0, 0, 0))
        uc.reg_write(UC_ARM_REG_CPSR, cpsr & ~0x1F & ~0x20 | mode | 0x80)
        uc.reg_write(UC_ARM_REG_SPSR, cpsr)
        uc.reg_write(UC_ARM_REG_LR, lr)
        self.pc = vbar + vector

    def run_until(self, ms, slice_us=100.0):
        uc = self.uc
        while self.ms() < ms:
            self.audio_run()
            if not uc.reg_read(UC_ARM_REG_CPSR) & 0x80 and self.irq_line():
                self.enter(0x12, 0x18, self.pc + 4)
                self.irqs += 1
            count = int(slice_us * self.mips)
            before = self.us
            try:
                uc.emu_start(self.pc, 0, count=count)
                self.pc = uc.reg_read(UC_ARM_REG_PC)
            except UcError as e:
                self.pc = uc.reg_read(UC_ARM_REG_PC)
                if e.errno in (UC_ERR_READ_UNMAPPED, UC_ERR_WRITE_UNMAPPED):
                    self.enter(0x17, 0x10, self.pc + 8)
                    continue
                if e.errno == UC_ERR_FETCH_UNMAPPED:
                    self.enter(0x17, 0x0C, self.pc + 4)
                    continue
                dfsr = uc.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 5, 0, 0, 0))
                dfar = uc.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 6, 0, 0, 0))
                print("DFSR %08x DFAR %08x CPSR %08x" % (dfsr, dfar, uc.reg_read(UC_ARM_REG_CPSR)))
                raise SystemExit("CPU error %s at pc %08x, %.1f ms\n%s" %
                                 (e, self.pc, self.ms(), self.log.decode("utf8", "replace")))
            for on, base, size in self.remap:
                if on:
                    self.mmio(base, size)
                else:
                    uc.mem_unmap(base, size)
            self.remap = []
            self.insns += count
            self.us = max(self.us, before + slice_us)
            prev, = struct.unpack("<I", bytes(uc.mem_read(self.pc - 4, 4)))
            if prev == WFI:                         # asleep until an interrupt
                for _ in range(200):
                    if self.irq_line():
                        break
                    self.us += 100
                    self.audio_run()

    def key(self, name, down):
        code = KEYS[name]
        for r, row in enumerate(self.keymap):
            for c, k in enumerate(row):
                if k == code:
                    self.kpd_status = r << 4 | c
                    self.kpd_raw |= 1 if down else 1 << 4
                    return
        raise SystemExit("no key " + name)

    # -------------------------------------------------------------- output
    def screenshot(self, path):
        base = self.regs.get(0x20800024, 0) << 2
        px = struct.unpack("<76800H", bytes(self.uc.mem_read(base, 153600)))
        raw = bytearray()
        for y in range(320):
            raw.append(0)
            for p in px[y * 240:(y + 1) * 240]:
                raw += bytes(((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31))

        def chunk(t, d):
            return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 240, 320, 8, 2, 0, 0, 0)) +
                    chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))

    def wav(self, path):
        """What the speaker gets: left + right, nothing while it is closed."""
        out = b"".join(struct.pack("<h", max(-32768, min(32767, (l + r) if o else 0)))
                       for _, l, r, o, _ in self.heard)
        with wave.open(path, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(48000)
            w.writeframes(out)


def read_keymap(root):
    import os
    import re
    text = open(os.path.join(root, "src", "board", "ta1272_hw_extracted.h")).read()
    body = re.search(r"ta1272_keymap\s*\[.*?\]\s*\[.*?\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    return [[int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+", row)]
            for row in re.findall(r"\{([^{}]*)\}", body)]


def main():
    import os
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("--ms", type=float, default=4000)
    ap.add_argument("--keys", default="", help="ms:key,... each held 80 ms; pwr for the power key")
    ap.add_argument("--shot", action="append", default=[], help="ms:file.png")
    ap.add_argument("--wav")
    ap.add_argument("--mips", type=float, default=60,
                    help="CPU speed; 60 is about a Cortex-A7 without its data cache, 400 with it")
    ap.add_argument("--card", help="FAT image for the card slot (tools/mkfatimg.py); not changed")
    ap.add_argument("--align", action="store_true", help="report unaligned RAM accesses (slow)")
    a = ap.parse_args()
    emu = Emu(a.elf, read_keymap(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
              "align" if a.align else False,
              bytearray(open(a.card, "rb").read()) if a.card else None, a.mips)
    events = []
    for k in filter(None, a.keys.split(",")):
        t, name, *hold = k.split(":")
        events += [(float(t), name, 1), (float(t) + float(hold[0] if hold else 80), name, 0)]
    for s in a.shot:
        t, path = s.split(":", 1)
        events.append((float(t), path, 2))
    for t, what, kind in sorted(events) + [(a.ms, None, 3)]:
        emu.run_until(t)
        if kind == 2:
            emu.screenshot(what)
        elif kind < 2 and what == "pwr":
            emu.power_down = bool(kind)
        elif kind < 2:
            emu.key(what, kind)
    print(emu.log.decode("utf8", "replace"))
    n = len(emu.heard)
    loud = max((abs(l + r) for _, l, r, o, _ in emu.heard if o), default=0)
    print("-- %.0f ms, %d frames, %d IRQs, sound path ran %.0f ms, peak %d, underruns %d" %
          (emu.ms(), emu.frames, emu.irqs, n / 48, loud, emu.underruns))
    if emu.unaligned:
        print("-- UNALIGNED:", {hex(k): v for k, v in emu.unaligned.items()})
    for e in emu.errors[:10]:
        print("-- ERROR:", e)
    if a.wav:
        emu.wav(a.wav)
    return 1 if emu.errors or emu.unaligned else 0


if __name__ == "__main__":
    sys.exit(main())
