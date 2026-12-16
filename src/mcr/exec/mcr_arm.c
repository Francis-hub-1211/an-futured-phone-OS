/* Francis's OS - MCR ARM32 interpreter. See src/include/mcr_arm.h for the scope.
 *
 * The decoder covers the ARMv5TE instruction set a C compiler emits for an MRE
 * app: data processing (all operand-2 forms), single/halfword/doubleword
 * load-store, LDM/STM, B/BL/BLX (immediate and register), BX, the multiply
 * family (MUL/MLA, long multiplies, the v5TE DSP multiplies), QADD/QSUB, CLZ,
 * MRS/MSR (flags), SWP/SWPB, PLD and SVC. Thumb code is run by mcr_thumb.c.
 * Anything else stops the run with a status that names the gap; it never
 * executes a guessed operation.
 *
 * Decode order follows the ARM ARM (DDI 0100I, A3.1 and figure A3-1/A3-2):
 * the cond=1111 space first, then within bits 27-25 = 000 the
 * "bits 7 and 4 set" multiply/extra load-store space, then the
 * miscellaneous space (bits 24-23 = 10 with S = 0), and only then the
 * ordinary data-processing instructions.
 *
 * No libc: freestanding code, so the byte loops are spelled out.
 */
#include "mcr_arm_internal.h"

static u32 ld32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u16 ld16(const u8 *p)
{
    return (u16)((u32)p[0] | ((u32)p[1] << 8));
}

static void st32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

void mcr_arm_reset(mcr_arm *cpu)
{
    u32 i;
    if (cpu == MOS_NULL) {
        return;
    }
    for (i = 0; i < 16; i++) {
        cpu->r[i] = 0;
    }
    cpu->cpsr = 0;
    for (i = 0; i < MCR_ARM_REGIONS; i++) {
        cpu->regions[i].used = 0;
        cpu->regions[i].base = 0;
        cpu->regions[i].size = 0;
        cpu->regions[i].bytes = MOS_NULL;
        cpu->regions[i].writable = 0;
        cpu->regions[i].executable = 0;
    }
    cpu->insns = 0;
    cpu->stop_pc = 0;
    cpu->stop_addr = 0;
    cpu->last_opcode = 0;
    cpu->last_cond = 1;
    cpu->status = MCR_ARM_OK;
    cpu->svc = MOS_NULL;
    cpu->svc_user = MOS_NULL;
    cpu->trace = MOS_NULL;
    cpu->trace_user = MOS_NULL;
    cpu->hint = 0;
    cpu->code_lo = 0;
    cpu->code_hi = 0;
    cpu->code_host = MOS_NULL;
}

mcr_arm_status mcr_arm_map(mcr_arm *cpu, u32 base, u32 size, u8 *bytes,
                           int writable, int executable)
{
    int i;
    int slot = -1;
    if (cpu == MOS_NULL || bytes == MOS_NULL || size == 0) {
        return MCR_ARM_ERR_ARG;
    }
    for (i = 0; i < MCR_ARM_REGIONS; i++) {
        const mcr_arm_region *r = &cpu->regions[i];
        if (r->used) {
            const u32 a0 = r->base;
            const u32 a1 = r->base + r->size;
            const u32 b0 = base;
            const u32 b1 = base + size;
            if (b0 < a1 && a0 < b1) {
                return MCR_ARM_ERR_REGION;
            }
        } else if (slot < 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        return MCR_ARM_ERR_REGION;
    }
    cpu->regions[slot].base = base;
    cpu->regions[slot].size = size;
    cpu->regions[slot].bytes = bytes;
    cpu->regions[slot].writable = (u8)(writable ? 1 : 0);
    cpu->regions[slot].executable = (u8)(executable ? 1 : 0);
    cpu->regions[slot].used = 1;
    cpu->code_lo = 0;
    cpu->code_hi = 0;
    cpu->code_host = MOS_NULL;
    return MCR_ARM_OK;
}

static int region_has(const mcr_arm_region *r, u32 addr, u32 size)
{
    return r->used && addr >= r->base && size <= r->size && addr - r->base <= r->size - size;
}

/* The region a guest access lands in. The last hit is tried first: an app
 * spends nearly all of its accesses in the stack, data and heap regions, so
 * the scan rarely runs (it was 17% of the run time before the hint). */
static int region_index(const mcr_arm *cpu, u32 addr, u32 size)
{
    int i;
    if (cpu->hint < MCR_ARM_REGIONS && region_has(&cpu->regions[cpu->hint], addr, size)) {
        return cpu->hint;
    }
    for (i = 0; i < MCR_ARM_REGIONS; i++) {
        if (region_has(&cpu->regions[i], addr, size)) {
            /* The hint is a cache, not state: updating it through a const
             * pointer changes no observable result. */
            ((mcr_arm *)(void *)(size_t)cpu)->hint = (u8)i;
            return i;
        }
    }
    return -1;
}

const u8 *mcr_arm_region_of(const mcr_arm *cpu, u32 addr, u32 size)
{
    int i;
    if (cpu == MOS_NULL) {
        return MOS_NULL;
    }
    i = region_index(cpu, addr, size);
    return i < 0 ? MOS_NULL : cpu->regions[i].bytes + (addr - cpu->regions[i].base);
}

u8 *mcr_arm_region_rw(mcr_arm *cpu, u32 addr, u32 size)
{
    int i;
    if (cpu == MOS_NULL) {
        return MOS_NULL;
    }
    i = region_index(cpu, addr, size);
    if (i < 0 || !cpu->regions[i].writable) {
        return MOS_NULL;
    }
    return cpu->regions[i].bytes + (addr - cpu->regions[i].base);
}

/* Host pointer to 'size' bytes of code at pc, from the executable span the
 * PC was last fetched from (refilled from the region table on a miss). */
const u8 *mcr_arm_x_fetch(mcr_arm *cpu, u32 pc, u32 size)
{
    if (pc >= cpu->code_lo && pc - cpu->code_lo + size <= cpu->code_hi - cpu->code_lo &&
        cpu->code_host != MOS_NULL) {
        return cpu->code_host + (pc - cpu->code_lo);
    }
    {
        int i;
        for (i = 0; i < MCR_ARM_REGIONS; i++) {
            const mcr_arm_region *r = &cpu->regions[i];
            if (region_has(r, pc, size)) {
                cpu->code_lo = r->base;
                cpu->code_hi = r->base + r->size;
                cpu->code_host = r->bytes;
                return r->bytes + (pc - r->base);
            }
        }
    }
    return MOS_NULL;
}

int mcr_arm_read_bytes(const mcr_arm *cpu, u32 addr, void *dst, u32 size)
{
    const u8 *p = mcr_arm_region_of(cpu, addr, size);
    u8 *d = (u8 *)dst;
    u32 i;
    if (p == MOS_NULL || d == MOS_NULL) {
        return 0;
    }
    for (i = 0; i < size; i++) {
        d[i] = p[i];
    }
    return 1;
}

int mcr_arm_write_bytes(mcr_arm *cpu, u32 addr, const void *src, u32 size)
{
    u8 *p;
    const u8 *s = (const u8 *)src;
    u32 i;
    if (src == MOS_NULL) {
        return 0;
    }
    p = mcr_arm_region_rw(cpu, addr, size);
    if (p == MOS_NULL) {
        return 0;
    }
    for (i = 0; i < size; i++) {
        p[i] = s[i];
    }
    return 1;
}

int mcr_arm_read_u32(const mcr_arm *cpu, u32 addr, u32 *out)
{
    const u8 *p = mcr_arm_region_of(cpu, addr, 4);
    if (p == MOS_NULL || out == MOS_NULL) {
        return 0;
    }
    *out = ld32(p);
    return 1;
}

int mcr_arm_write_u32(mcr_arm *cpu, u32 addr, u32 value)
{
    u8 raw[4];
    st32(raw, value);
    return mcr_arm_write_bytes(cpu, addr, raw, 4);
}

int mcr_arm_read_cstr(const mcr_arm *cpu, u32 addr, char *out, u32 cap)
{
    u32 i;
    if (cpu == MOS_NULL || out == MOS_NULL || cap == 0) {
        return 0;
    }
    for (i = 0; i < cap - 1; i++) {
        const u8 *p = mcr_arm_region_of(cpu, addr + i, 1);
        if (p == MOS_NULL) {
            break;
        }
        out[i] = (char)p[0];
        if (p[0] == 0) {
            return 1;
        }
    }
    out[cap - 1] = '\0';
    return 0;
}

/* ------------------------------------------------------------- helpers -- */

u32 mcr_arm_x_ld32(const u8 *p)
{
    return ld32(p);
}

u16 mcr_arm_x_ld16(const u8 *p)
{
    return ld16(p);
}

static u32 ror32(u32 v, u32 n)
{
    n &= 31;
    if (n == 0) {
        return v;
    }
    return (v >> n) | (v << (32 - n));
}

int mcr_arm_x_cond(const mcr_arm *cpu, u32 cond)
{
    const int n = (cpu->cpsr & MCR_ARM_CPSR_N) != 0;
    const int z = (cpu->cpsr & MCR_ARM_CPSR_Z) != 0;
    const int c = (cpu->cpsr & MCR_ARM_CPSR_C) != 0;
    const int v = (cpu->cpsr & MCR_ARM_CPSR_V) != 0;
    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return c;
    case 0x3: return !c;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return c && !z;
    case 0x9: return !c || z;
    case 0xA: return n == v;
    case 0xB: return n != v;
    case 0xC: return !z && (n == v);
    case 0xD: return z || (n != v);
    case 0xE: return 1;
    default:  return 0;   /* 0xF is the unconditional space, decoded apart */
    }
}

void mcr_arm_x_set_nz(mcr_arm *cpu, u32 result)
{
    cpu->cpsr &= ~(MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z);
    if (result & 0x80000000u) {
        cpu->cpsr |= MCR_ARM_CPSR_N;
    }
    if (result == 0) {
        cpu->cpsr |= MCR_ARM_CPSR_Z;
    }
}

void mcr_arm_x_set_c(mcr_arm *cpu, int carry)
{
    cpu->cpsr = carry ? (cpu->cpsr | MCR_ARM_CPSR_C)
                      : (cpu->cpsr & ~MCR_ARM_CPSR_C);
}

static void set_v(mcr_arm *cpu, int overflow)
{
    cpu->cpsr = overflow ? (cpu->cpsr | MCR_ARM_CPSR_V)
                         : (cpu->cpsr & ~MCR_ARM_CPSR_V);
}

static void set_q(mcr_arm *cpu)
{
    cpu->cpsr |= MCR_ARM_CPSR_Q;
}

static u32 reg_read(const mcr_arm *cpu, u32 idx)
{
    return idx == 15 ? (cpu->r[15] + 8) : cpu->r[idx];
}

u32 mcr_arm_x_shift_imm(u32 value, u32 type, u32 amount, u32 *carry)
{
    switch (type) {
    case 0: /* LSL */
        if (amount == 0) {
            return value;
        }
        if (amount < 32) {
            *carry = (value >> (32 - amount)) & 1;
            return value << amount;
        }
        *carry = amount == 32 ? value & 1 : 0;
        return 0;
    case 1: /* LSR */
        if (amount == 0) {
            return value;
        }
        if (amount < 32) {
            *carry = (value >> (amount - 1)) & 1;
            return value >> amount;
        }
        *carry = amount == 32 ? (value >> 31) & 1 : 0;
        return 0;
    case 2: /* ASR */
        if (amount == 0) {
            return value;
        }
        if (amount < 32) {
            *carry = (value >> (amount - 1)) & 1;
            return (u32)((s32)value >> amount);
        }
        *carry = (value >> 31) & 1;
        return (value & 0x80000000u) ? 0xFFFFFFFFu : 0;
    default: /* ROR; amount 0 is RRX in the immediate form */
        if (amount == 0) {
            const u32 in = *carry ? 0x80000000u : 0;
            *carry = value & 1;
            return (value >> 1) | in;
        }
        amount &= 31;
        if (amount == 0) {               /* ROR by 32, 64, ...: value kept */
            *carry = (value >> 31) & 1;
            return value;
        }
        *carry = (value >> (amount - 1)) & 1;
        return ror32(value, amount);
    }
}

u32 mcr_arm_x_shift_reg(u32 value, u32 type, u32 amount, u32 *carry)
{
    /* ARM ARM A5.1.6-A5.1.13: a register amount of 0 leaves both the value
     * and the carry unchanged, for every shift type (ROR #0 is not RRX). */
    amount &= 0xFF;
    if (amount == 0) {
        return value;
    }
    return mcr_arm_x_shift_imm(value, type, amount, carry);
}

static u32 operand2(const mcr_arm *cpu, u32 insn, int immediate, u32 *carry)
{
    if (immediate) {
        const u32 imm = insn & 0xFF;
        const u32 rot = ((insn >> 8) & 0xF) * 2;
        if (rot == 0) {
            return imm;
        }
        *carry = (imm >> (rot - 1)) & 1;
        return ror32(imm, rot);
    }
    {
        const u32 rm = insn & 0xF;
        const u32 value = reg_read(cpu, rm);
        if ((insn & 0x10) != 0) {
            const u32 rs = (insn >> 8) & 0xF;
            return mcr_arm_x_shift_reg(value, (insn >> 5) & 3, reg_read(cpu, rs), carry);
        }
        {
            const u32 amount = (insn >> 7) & 0x1F;
            const u32 type = (insn >> 5) & 3;
            if (amount == 0 && (type == 1 || type == 2)) {
                return mcr_arm_x_shift_imm(value, type, 32, carry);
            }
            return mcr_arm_x_shift_imm(value, type, amount, carry);
        }
    }
}

u32 mcr_arm_x_adc(mcr_arm *cpu, u32 a, u32 b, u32 carry_in, int set_flags)
{
    const u64 sum = (u64)a + (u64)b + (u64)carry_in;
    const u32 result = (u32)sum;
    if (set_flags) {
        const u32 overflow = (~(a ^ b) & (a ^ result)) >> 31;
        mcr_arm_x_set_c(cpu, (sum >> 32) != 0);
        set_v(cpu, (int)(overflow & 1u));
    }
    return result;
}

void mcr_arm_x_bx(mcr_arm *cpu, u32 target)
{
    if (target & 1u) {
        cpu->cpsr |= MCR_ARM_CPSR_T;
    } else {
        cpu->cpsr &= ~MCR_ARM_CPSR_T;
    }
    cpu->r[15] = target & ~1u;
}

/* Signed saturation to 32 bits; sets Q when it clamps. */
static u32 sat_add(mcr_arm *cpu, u32 a, u32 b)
{
    const s64 r = (s64)(s32)a + (s64)(s32)b;
    if (r > 0x7FFFFFFFLL) {
        set_q(cpu);
        return 0x7FFFFFFFu;
    }
    if (r < -0x80000000LL) {
        set_q(cpu);
        return 0x80000000u;
    }
    return (u32)(s32)r;
}

static u32 sat_sub(mcr_arm *cpu, u32 a, u32 b)
{
    const s64 r = (s64)(s32)a - (s64)(s32)b;
    if (r > 0x7FFFFFFFLL) {
        set_q(cpu);
        return 0x7FFFFFFFu;
    }
    if (r < -0x80000000LL) {
        set_q(cpu);
        return 0x80000000u;
    }
    return (u32)(s32)r;
}

/* ---------------------------------------------------------- transfers -- */

int mcr_arm_x_load(mcr_arm *cpu, u32 addr, u32 size, u32 *out)
{
    const u8 *p = mcr_arm_region_of(cpu, addr, size);
    if (p == MOS_NULL) {
        cpu->stop_addr = addr;
        return 0;
    }
    if (size == 1) {
        *out = p[0];
    } else if (size == 2) {
        *out = ld16(p);
    } else {
        *out = ld32(p);
    }
    return 1;
}

int mcr_arm_x_store(mcr_arm *cpu, u32 addr, u32 size, u32 value)
{
    u8 *p = mcr_arm_region_rw(cpu, addr, size);
    if (p == MOS_NULL) {
        cpu->stop_addr = addr;
        return 0;
    }
    p[0] = (u8)value;
    if (size >= 2u) {
        p[1] = (u8)(value >> 8);
    }
    if (size == 4u) {
        p[2] = (u8)(value >> 16);
        p[3] = (u8)(value >> 24);
    }
    return 1;
}

/* ------------------------------------------------------------ decode --- */

static int op_single_transfer(mcr_arm *cpu, u32 insn)
{
    const u32 rn = (insn >> 16) & 0xF;
    const u32 rd = (insn >> 12) & 0xF;
    /* bit 25 = 1 means register offset, 0 means the 12-bit immediate */
    const int immediate = ((insn >> 25) & 1) == 0;
    const int pre = ((insn >> 24) & 1) != 0;
    const int up = ((insn >> 23) & 1) != 0;
    const int byte = ((insn >> 22) & 1) != 0;
    const int writeback = ((insn >> 21) & 1) != 0;
    const int load = ((insn >> 20) & 1) != 0;
    u32 carry = (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u;
    u32 offset;
    u32 base;
    u32 addr;
    u32 value = 0;

    if (immediate) {
        offset = insn & 0xFFF;
    } else {
        offset = operand2(cpu, insn, 0, &carry);
    }
    base = reg_read(cpu, rn);
    addr = pre ? (up ? base + offset : base - offset) : base;

    if (load) {
        if (!mcr_arm_x_load(cpu, addr, byte ? 1 : 4, &value)) {
            return 0;
        }
        if (rd == 15) {
            /* A post-indexed load always writes back, even when bit 21 is 0:
             * `ldr pc, [sp], #0x14` is the pop {r0-r3, pc} form ADS emits. */
            if (!pre || writeback) {
                cpu->r[rn] = up ? base + offset : base - offset;
            }
            /* ARMv5T: a load into the PC interworks (bit 0 selects Thumb). */
            mcr_arm_x_bx(cpu, value);
            return 1;
        }
        cpu->r[rd] = byte ? (value & 0xFF) : value;
    } else {
        const u32 store_value = byte ? (reg_read(cpu, rd) & 0xFF) : reg_read(cpu, rd);
        if (!mcr_arm_x_store(cpu, addr, byte ? 1 : 4, store_value)) {
            return 0;
        }
    }
    if (!pre || writeback) {
        /* Rn == Rd with writeback is UNPREDICTABLE; the loaded value wins. */
        if (!(load && rn == rd)) {
            cpu->r[rn] = up ? base + offset : base - offset;
        }
    }
    return 1;
}

/* Halfword, signed byte/halfword and (v5TE) doubleword transfers.
 * Returns 1 done, 0 not an instruction MCR knows, -1 memory fault. */
static int op_half_transfer(mcr_arm *cpu, u32 insn)
{
    const u32 rn = (insn >> 16) & 0xF;
    const u32 rd = (insn >> 12) & 0xF;
    const int pre = ((insn >> 24) & 1) != 0;
    const int up = ((insn >> 23) & 1) != 0;
    const int immediate = ((insn >> 22) & 1) != 0;
    const int writeback = ((insn >> 21) & 1) != 0;
    const int load = ((insn >> 20) & 1) != 0;
    const u32 kind = (insn >> 5) & 3;
    u32 offset;
    u32 base;
    u32 addr;
    u32 raw = 0;

    if (immediate) {
        offset = ((insn >> 4) & 0xF0) | (insn & 0xF);
    } else {
        offset = reg_read(cpu, insn & 0xF);
    }
    base = reg_read(cpu, rn);
    addr = pre ? (up ? base + offset : base - offset) : base;

    if (load) {
        if (kind == 1) {
            if (!mcr_arm_x_load(cpu, addr, 2, &raw)) {
                return -1;
            }
            raw &= 0xFFFF;
        } else if (kind == 2) {
            if (!mcr_arm_x_load(cpu, addr, 1, &raw)) {
                return -1;
            }
            raw = (raw & 0x80) ? (raw | 0xFFFFFF00u) : raw;
        } else {
            if (!mcr_arm_x_load(cpu, addr, 2, &raw)) {
                return -1;
            }
            raw = (raw & 0x8000) ? (raw | 0xFFFF0000u) : raw;
        }
        if (rd == 15) {
            return 0;      /* UNPREDICTABLE: refuse rather than branch */
        }
        cpu->r[rd] = raw;
    } else if (kind == 1) {
        if (!mcr_arm_x_store(cpu, addr, 2, reg_read(cpu, rd) & 0xFFFF)) {
            return -1;
        }
    } else {
        /* kind 2 = LDRD, kind 3 = STRD (ARMv5TE). Rd must be even, not LR. */
        u32 lo = 0;
        u32 hi = 0;
        if ((rd & 1u) != 0 || rd == 14) {
            return 0;
        }
        if (kind == 2) {
            if (!mcr_arm_x_load(cpu, addr, 4, &lo) || !mcr_arm_x_load(cpu, addr + 4, 4, &hi)) {
                return -1;
            }
            cpu->r[rd] = lo;
            cpu->r[rd + 1] = hi;
        } else {
            if (!mcr_arm_x_store(cpu, addr, 4, reg_read(cpu, rd)) ||
                !mcr_arm_x_store(cpu, addr + 4, 4, reg_read(cpu, rd + 1))) {
                return -1;
            }
        }
    }
    if (!pre || writeback) {
        if (!(load && rn == rd)) {
            cpu->r[rn] = up ? base + offset : base - offset;
        }
    }
    return 1;
}

static int op_block_transfer(mcr_arm *cpu, u32 insn)
{
    const u32 rn = (insn >> 16) & 0xF;
    const int pre = ((insn >> 24) & 1) != 0;
    const int up = ((insn >> 23) & 1) != 0;
    const int writeback = ((insn >> 21) & 1) != 0;
    const int load = ((insn >> 20) & 1) != 0;
    const u32 list = insn & 0xFFFF;
    const u32 base = reg_read(cpu, rn);
    u32 count = 0;
    u32 addr;
    u32 i;
    u32 new_pc = 0;
    int loads_pc = 0;

    for (i = 0; i < 16; i++) {
        if (list & (1u << i)) {
            count++;
        }
    }
    if (count == 0) {
        return 0;
    }
    if (up) {
        addr = base + (pre ? 4 : 0);
    } else {
        addr = base - 4 * count + (pre ? 0 : 4);
    }

    for (i = 0; i < 16; i++) {
        if (!(list & (1u << i))) {
            continue;
        }
        if (load) {
            u32 value = 0;
            if (!mcr_arm_x_load(cpu, addr, 4, &value)) {
                return 0;
            }
            if (i == 15) {
                new_pc = value;
                loads_pc = 1;
            } else {
                cpu->r[i] = value;
            }
        } else {
            if (!mcr_arm_x_store(cpu, addr, 4, reg_read(cpu, i))) {
                return 0;
            }
        }
        addr += 4;
    }
    if (writeback && !(load && (list & (1u << rn)))) {
        cpu->r[rn] = up ? base + 4 * count : base - 4 * count;
    }
    if (loads_pc) {
        mcr_arm_x_bx(cpu, new_pc);   /* ARMv5T: LDM into PC interworks */
    }
    return 1;
}

static int op_data_processing(mcr_arm *cpu, u32 insn)
{
    const u32 opcode = (insn >> 21) & 0xF;
    const int set_flags = ((insn >> 20) & 1) != 0;
    const u32 rn = (insn >> 16) & 0xF;
    const u32 rd = (insn >> 12) & 0xF;
    const int immediate = ((insn >> 25) & 1) != 0;
    u32 carry = (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u;
    const u32 cin = carry;
    const u32 b = operand2(cpu, insn, immediate, &carry);
    const u32 a = reg_read(cpu, rn);
    u32 result = 0;
    int write = 1;

    switch (opcode) {
    case 0x0: result = a & b; break;
    case 0x1: result = a ^ b; break;
    case 0x2: result = mcr_arm_x_adc(cpu, a, ~b, 1u, set_flags); break;   /* SUB */
    case 0x3: result = mcr_arm_x_adc(cpu, b, ~a, 1u, set_flags); break;   /* RSB */
    case 0x4: result = mcr_arm_x_adc(cpu, a, b, 0u, set_flags); break;    /* ADD */
    case 0x5: result = mcr_arm_x_adc(cpu, a, b, cin, set_flags); break;   /* ADC */
    case 0x6: result = mcr_arm_x_adc(cpu, a, ~b, cin, set_flags); break;  /* SBC */
    case 0x7: result = mcr_arm_x_adc(cpu, b, ~a, cin, set_flags); break;  /* RSC */
    case 0x8: result = a & b; write = 0; break;                     /* TST */
    case 0x9: result = a ^ b; write = 0; break;                     /* TEQ */
    case 0xA: result = mcr_arm_x_adc(cpu, a, ~b, 1u, 1); write = 0; break;  /* CMP */
    case 0xB: result = mcr_arm_x_adc(cpu, a, b, 0u, 1); write = 0; break;   /* CMN */
    case 0xC: result = a | b; break;
    case 0xD: result = b; break;                                    /* MOV */
    case 0xE: result = a & ~b; break;
    default:  result = ~b; break;                                   /* MVN */
    }

    /* Logical results take the shifter carry; arithmetic set it themselves. */
    if (set_flags && (opcode == 0x0 || opcode == 0x1 || opcode == 0x8 || opcode == 0x9 ||
                      opcode == 0xC || opcode == 0xD || opcode == 0xE || opcode == 0xF)) {
        mcr_arm_x_set_c(cpu, (int)carry);
    }
    if (set_flags) {
        mcr_arm_x_set_nz(cpu, result);
    }
    if (write) {
        if (rd == 15) {
            /* ARMv5: a data-processing write to PC does not interwork. */
            cpu->r[15] = result & ~1u;
        } else {
            cpu->r[rd] = result;
        }
    }
    return 1;
}

/* Multiply space: bits 27-24 = 0000, bits 7-4 = 1001.
 * Returns 1 done, 0 unknown. */
static int op_multiply(mcr_arm *cpu, u32 insn)
{
    const u32 op = (insn >> 21) & 7;
    const int set_flags = (insn >> 20) & 1;
    const u32 rd_hi = (insn >> 16) & 0xF;    /* Rd for MUL/MLA */
    const u32 rd_lo = (insn >> 12) & 0xF;    /* Rn (accumulate) for MLA */
    const u32 rs = reg_read(cpu, (insn >> 8) & 0xF);
    const u32 rm = reg_read(cpu, insn & 0xF);

    switch (op) {
    case 0:   /* MUL */
    case 1: { /* MLA */
        u32 value = rm * rs;
        if (op == 1) {
            value += reg_read(cpu, rd_lo);
        }
        cpu->r[rd_hi] = value;
        if (set_flags) {
            mcr_arm_x_set_nz(cpu, value);
        }
        return 1;
    }
    case 2: { /* UMAAL (v6): RdHi:RdLo = Rm*Rs + RdHi + RdLo */
        const u64 v = (u64)rm * (u64)rs + (u64)cpu->r[rd_hi] + (u64)cpu->r[rd_lo];
        if (set_flags) {
            return 0;
        }
        cpu->r[rd_lo] = (u32)v;
        cpu->r[rd_hi] = (u32)(v >> 32);
        return 1;
    }
    case 3: { /* MLS (v6T2): Rd = Ra - Rm*Rs */
        if (set_flags) {
            return 0;
        }
        cpu->r[rd_hi] = reg_read(cpu, rd_lo) - rm * rs;
        return 1;
    }
    default: { /* 4 UMULL, 5 UMLAL, 6 SMULL, 7 SMLAL */
        u64 v;
        if (op >= 6) {
            v = (u64)((s64)(s32)rm * (s64)(s32)rs);
        } else {
            v = (u64)rm * (u64)rs;
        }
        if (op == 5 || op == 7) {
            v += ((u64)cpu->r[rd_hi] << 32) | (u64)cpu->r[rd_lo];
        }
        cpu->r[rd_lo] = (u32)v;
        cpu->r[rd_hi] = (u32)(v >> 32);
        if (set_flags) {
            cpu->cpsr &= ~(MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z);
            if (v & 0x8000000000000000ull) {
                cpu->cpsr |= MCR_ARM_CPSR_N;
            }
            if (v == 0) {
                cpu->cpsr |= MCR_ARM_CPSR_Z;
            }
        }
        return 1;
    }
    }
}

static s32 half_of(u32 v, int top)
{
    return top ? (s32)(s16)(u16)(v >> 16) : (s32)(s16)(u16)(v & 0xFFFF);
}

/* Miscellaneous space with a register operand: bits 27-23 = 00010, S = 0,
 * and not the "bits 7 and 4 set" space. Returns 1 done, 0 unknown. */
static int op_misc(mcr_arm *cpu, u32 insn)
{
    const u32 rd = (insn >> 12) & 0xF;

    if ((insn & 0x0FFF0FF0u) == 0x016F0F10u) {            /* CLZ */
        u32 v = reg_read(cpu, insn & 0xF);
        u32 n = 0;
        if (v == 0) {
            n = 32;
        } else {
            while ((v & 0x80000000u) == 0) {
                v <<= 1;
                n++;
            }
        }
        cpu->r[rd] = n;
        return 1;
    }
    if ((insn & 0x0FBF0FFFu) == 0x010F0000u) {            /* MRS Rd, CPSR */
        if (insn & (1u << 22)) {
            return 0;                                      /* SPSR: no modes */
        }
        /* Only the bits MCR models: N Z C V Q and T. Mode and interrupt
         * bits do not exist here, so they read as 0. */
        cpu->r[rd] = cpu->cpsr & (MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z | MCR_ARM_CPSR_C |
                                  MCR_ARM_CPSR_V | MCR_ARM_CPSR_Q | MCR_ARM_CPSR_T);
        return 1;
    }
    if ((insn & 0x0FB0FFF0u) == 0x0120F000u) {            /* MSR CPSR_<f>, Rm */
        const u32 value = reg_read(cpu, insn & 0xF);
        if (insn & (1u << 22)) {
            return 0;
        }
        if (insn & (1u << 19)) {                           /* flags field */
            const u32 mask = MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z | MCR_ARM_CPSR_C |
                             MCR_ARM_CPSR_V | MCR_ARM_CPSR_Q;
            cpu->cpsr = (cpu->cpsr & ~mask) | (value & mask);
        }
        /* control/extension/status fields: no modes or interrupts to set */
        return 1;
    }
    if ((insn & 0x0F9000F0u) == 0x01000050u) {            /* QADD/QSUB/QDADD/QDSUB */
        const u32 rn = reg_read(cpu, (insn >> 16) & 0xF);
        const u32 rm = reg_read(cpu, insn & 0xF);
        switch ((insn >> 21) & 3) {
        case 0: cpu->r[rd] = sat_add(cpu, rm, rn); break;
        case 1: cpu->r[rd] = sat_sub(cpu, rm, rn); break;
        case 2: cpu->r[rd] = sat_add(cpu, rm, sat_add(cpu, rn, rn)); break;
        default: cpu->r[rd] = sat_sub(cpu, rm, sat_add(cpu, rn, rn)); break;
        }
        return 1;
    }
    if ((insn & 0x0F900090u) == 0x01000080u) {            /* v5TE DSP multiplies */
        const u32 op = (insn >> 21) & 3;
        const int x = (insn >> 5) & 1;
        const int y = (insn >> 6) & 1;
        const u32 dst = (insn >> 16) & 0xF;
        const u32 acc = (insn >> 12) & 0xF;
        const u32 rs = reg_read(cpu, (insn >> 8) & 0xF);
        const u32 rm = reg_read(cpu, insn & 0xF);
        if (op == 0) {                                     /* SMLA<x><y> */
            const s32 p = half_of(rm, x) * half_of(rs, y);
            const s64 r = (s64)p + (s64)(s32)reg_read(cpu, acc);
            if (r != (s64)(s32)r) {
                set_q(cpu);
            }
            cpu->r[dst] = (u32)(s32)r;
        } else if (op == 1) {
            const s64 p = ((s64)(s32)rm * (s64)half_of(rs, y)) >> 16;
            if (x) {                                       /* SMULW<y> */
                cpu->r[dst] = (u32)(s32)p;
            } else {                                       /* SMLAW<y> */
                const s64 r = (s64)(s32)p + (s64)(s32)reg_read(cpu, acc);
                if (r != (s64)(s32)r) {
                    set_q(cpu);
                }
                cpu->r[dst] = (u32)(s32)r;
            }
        } else if (op == 2) {                              /* SMLAL<x><y> */
            u64 v = ((u64)cpu->r[dst] << 32) | (u64)cpu->r[acc];
            v += (u64)(s64)(half_of(rm, x) * half_of(rs, y));
            cpu->r[acc] = (u32)v;
            cpu->r[dst] = (u32)(v >> 32);
        } else {                                           /* SMUL<x><y> */
            cpu->r[dst] = (u32)(half_of(rm, x) * half_of(rs, y));
        }
        return 1;
    }
    return 0;    /* BKPT, SPSR access, v6 media ops: not guessed */
}

/* Miscellaneous space with an immediate: bits 27-23 = 00110, S = 0. */
static int op_misc_imm(mcr_arm *cpu, u32 insn)
{
    const u32 rd = (insn >> 12) & 0xF;
    const u32 imm16 = ((insn >> 4) & 0xF000u) | (insn & 0xFFFu);
    switch ((insn >> 21) & 3) {
    case 0:                                                /* MOVW (v6T2) */
        if (rd == 15) {
            return 0;
        }
        cpu->r[rd] = imm16;
        return 1;
    case 2:                                                /* MOVT (v6T2) */
        if (rd == 15) {
            return 0;
        }
        cpu->r[rd] = (cpu->r[rd] & 0xFFFFu) | (imm16 << 16);
        return 1;
    default: {                                             /* MSR CPSR_<f>, #imm */
        u32 carry = 0;
        const u32 value = operand2(cpu, insn, 1, &carry);
        if (insn & (1u << 22)) {
            return 0;
        }
        if (insn & (1u << 19)) {
            const u32 mask = MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z | MCR_ARM_CPSR_C |
                             MCR_ARM_CPSR_V | MCR_ARM_CPSR_Q;
            cpu->cpsr = (cpu->cpsr & ~mask) | (value & mask);
        }
        return 1;   /* a mask of 0 is the v6K NOP/hint space */
    }
    }
}

static u32 sign_extend24(u32 value)
{
    if (value & 0x800000u) {
        return value | 0xFF000000u;
    }
    return value;
}

/* Calls the SVC handler and applies its answer. */
static mcr_arm_status do_svc(mcr_arm *cpu, u32 imm, u32 next_pc)
{
    int action;
    if (cpu->svc == MOS_NULL) {
        return MCR_ARM_ERR_SVC;
    }
    action = cpu->svc(cpu, imm, cpu->svc_user);
    if (action < 0) {
        return MCR_ARM_ERR_SVC;
    }
    if (action == 1) {
        /* Return to the caller. A Thumb caller reached the ARM trampoline
         * with BLX, so LR has bit 0 set and the return must switch back. */
        mcr_arm_x_bx(cpu, cpu->r[14]);
    } else {
        cpu->r[15] = next_pc;
    }
    return MCR_ARM_OK;
}

/* One A32 instruction. Returns MCR_ARM_OK or the stop status. */
static mcr_arm_status arm_step(mcr_arm *cpu, u32 pc)
{
    const u8 *code = mcr_arm_x_fetch(cpu, pc, 4);
    u32 insn;
    u32 cond;

    if (code == MOS_NULL) {
        cpu->stop_pc = pc;
        cpu->stop_addr = pc;
        return MCR_ARM_ERR_MEMORY;
    }
    insn = ld32(code);
    cpu->last_opcode = insn;
    cpu->stop_pc = pc;
    cpu->insns++;
    if (cpu->trace != MOS_NULL) {
        cpu->trace(cpu, pc, insn, cpu->trace_user);
    }

    cond = (insn >> 28) & 0xF;
    if (cond == 0xF) {
        /* Unconditional space (ARM ARM A3.13). Before this branch existed,
         * cond 1111 fell into the condition check, failed it, and the
         * instruction was skipped without a word: `blx label` into Thumb
         * code turned into a no-op. */
        if ((insn & 0xFE000000u) == 0xFA000000u) {         /* BLX <label> */
            const u32 h = (insn >> 24) & 1u;
            const u32 target = pc + 8 + (sign_extend24(insn & 0xFFFFFF) << 2) + (h << 1);
            cpu->last_cond = 1;
            cpu->r[14] = pc + 4;
            cpu->cpsr |= MCR_ARM_CPSR_T;
            cpu->r[15] = target;
            return MCR_ARM_OK;
        }
        if ((insn & 0xFD70F000u) == 0xF550F000u) {         /* PLD: a hint */
            cpu->last_cond = 1;
            cpu->r[15] = pc + 4;
            return MCR_ARM_OK;
        }
        return MCR_ARM_ERR_OPCODE;
    }

    /* Most compiled instructions are AL (1110): skip the flag test for them. */
    cpu->last_cond = cond == 0xE ? 1 : mcr_arm_x_cond(cpu, cond);
    if (!cpu->last_cond) {
        cpu->r[15] = pc + 4;
        return MCR_ARM_OK;
    }

    if ((insn & 0x0F000000u) == 0x0F000000u) {             /* SVC */
        return do_svc(cpu, insn & 0xFFFFFF, pc + 4);
    }

    if ((insn & 0x0FFFFFF0u) == 0x012FFF10u) {             /* BX Rm */
        mcr_arm_x_bx(cpu, reg_read(cpu, insn & 0xF));
        return MCR_ARM_OK;
    }
    if ((insn & 0x0FFFFFF0u) == 0x012FFF30u) {             /* BLX Rm */
        const u32 target = reg_read(cpu, insn & 0xF);
        cpu->r[14] = pc + 4;
        mcr_arm_x_bx(cpu, target);
        return MCR_ARM_OK;
    }

    if ((insn & 0x0E000090u) == 0x00000090u) {
        /* Bits 27-25 = 000 with bits 7 and 4 set: multiply/swap when bits
         * 6-5 are 00, otherwise the extra load/store instructions. */
        if ((insn & 0x60u) == 0) {
            if ((insn & 0x0F000000u) == 0) {
                if (!op_multiply(cpu, insn)) {
                    return MCR_ARM_ERR_OPCODE;
                }
            } else if ((insn & 0x0FB00FF0u) == 0x01000090u) {   /* SWP/SWPB */
                const u32 rn = (insn >> 16) & 0xF;
                const u32 rd = (insn >> 12) & 0xF;
                const u32 rm = insn & 0xF;
                const u32 size = ((insn >> 22) & 1) ? 1u : 4u;
                u32 old = 0;
                if (!mcr_arm_x_load(cpu, cpu->r[rn], size, &old)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                if (!mcr_arm_x_store(cpu, cpu->r[rn], size, reg_read(cpu, rm))) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = old;
            } else {
                return MCR_ARM_ERR_OPCODE;                  /* LDREX/STREX... */
            }
        } else {
            const int rc = op_half_transfer(cpu, insn);
            if (rc == 0) {
                return MCR_ARM_ERR_OPCODE;
            }
            if (rc < 0) {
                return MCR_ARM_ERR_MEMORY;
            }
        }
        cpu->r[15] = pc + 4;
        return MCR_ARM_OK;
    }

    if ((insn & 0x0F900000u) == 0x01000000u) {             /* misc, register */
        if (!op_misc(cpu, insn)) {
            return MCR_ARM_ERR_OPCODE;
        }
        cpu->r[15] = pc + 4;
        return MCR_ARM_OK;
    }
    if ((insn & 0x0F900000u) == 0x03000000u) {             /* misc, immediate */
        if (!op_misc_imm(cpu, insn)) {
            return MCR_ARM_ERR_OPCODE;
        }
        cpu->r[15] = pc + 4;
        return MCR_ARM_OK;
    }

    /* Instruction group is bits 27-26 (ARM ARM A3.1), not bits 27-25:
     * a single data transfer with a register offset has bit25 set. */
    switch ((insn >> 26) & 0x3) {
    case 0x0:
        op_data_processing(cpu, insn);
        break;
    case 0x1:
        if ((insn & 0x02000010u) == 0x02000010u) {
            return MCR_ARM_ERR_OPCODE;      /* media / undefined space */
        }
        if (!op_single_transfer(cpu, insn)) {
            return MCR_ARM_ERR_MEMORY;
        }
        break;
    case 0x2:
        if ((insn & (1u << 25)) != 0) {     /* B / BL */
            const u32 offset = sign_extend24(insn & 0xFFFFFF) << 2;
            if (insn & (1u << 24)) {
                cpu->r[14] = pc + 4;
            }
            cpu->r[15] = pc + 8 + offset;
            return MCR_ARM_OK;
        }
        if (insn & (1u << 22)) {
            return MCR_ARM_ERR_OPCODE;      /* LDM/STM ^: banked registers */
        }
        if (!op_block_transfer(cpu, insn)) {
            return MCR_ARM_ERR_MEMORY;
        }
        break;
    default:    /* coprocessor space: not part of an MRE app's code */
        return MCR_ARM_ERR_OPCODE;
    }

    /* Sequential instruction: advance only when the handler did not write
     * r15 itself (a branch, or a mov pc, ...) and did not switch state. */
    if (cpu->r[15] == pc && (cpu->cpsr & MCR_ARM_CPSR_T) == 0) {
        cpu->r[15] = pc + 4;
    }
    return MCR_ARM_OK;
}

mcr_arm_status mcr_arm_run(mcr_arm *cpu, u32 max_insns, u32 idle)
{
    if (cpu == MOS_NULL) {
        return MCR_ARM_ERR_ARG;
    }
    cpu->insns = 0;
    cpu->status = MCR_ARM_OK;

    while (cpu->insns < max_insns) {
        const u32 pc = cpu->r[15];
        mcr_arm_status st;

        if (pc == idle) {
            cpu->status = MCR_ARM_OK;
            return cpu->status;
        }
        if (pc == 0u) {
            /* The ADS start-up returns through [SP], which holds 0 when the
             * app's entry point returns. That is a clean stop, not a fetch
             * fault at address 0. */
            cpu->stop_pc = 0;
            cpu->status = MCR_ARM_OK;
            return cpu->status;
        }
        if (cpu->cpsr & MCR_ARM_CPSR_T) {
            st = mcr_thumb_step(cpu, pc);
        } else {
            st = arm_step(cpu, pc);
        }
        if (st != MCR_ARM_OK) {
            cpu->status = st;
            return cpu->status;
        }
    }

    cpu->status = MCR_ARM_ERR_LIMIT;
    return cpu->status;
}

const char *mcr_arm_status_name(int status)
{
    switch (status) {
    case MCR_ARM_OK:          return "ok";
    case MCR_ARM_ERR_ARG:     return "bad argument";
    case MCR_ARM_ERR_REGION:  return "region table";
    case MCR_ARM_ERR_MEMORY:  return "memory fault";
    case MCR_ARM_ERR_OPCODE:  return "opcode not implemented";
    case MCR_ARM_ERR_THUMB:   return "thumb instruction not implemented";
    case MCR_ARM_ERR_SVC:     return "svc not handled";
    case MCR_ARM_ERR_LIMIT:   return "instruction limit";
    default:                  return "unknown";
    }
}
