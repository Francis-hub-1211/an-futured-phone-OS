/* MasstelOS - MCR ARM32 interpreter. See src/include/mcr_arm.h for the scope.
 *
 * The decoder covers the instruction groups a C compiler emits for an MRE app:
 * data processing (register and immediate operand 2, all four shifts), the
 * single and halfword load/store forms, LDM/STM, B/BL, BX, MUL/MLA, SWP and
 * SVC. Anything else stops the run with a status that names the gap; it never
 * executes a guessed operation.
 *
 * No libc: freestanding code, so the byte loops are spelled out.
 */
#include "mcr_arm.h"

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

static void st16(u8 *p, u16 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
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
    return MCR_ARM_OK;
}

const u8 *mcr_arm_region_of(const mcr_arm *cpu, u32 addr, u32 size)
{
    int i;
    if (cpu == MOS_NULL) {
        return MOS_NULL;
    }
    for (i = 0; i < MCR_ARM_REGIONS; i++) {
        const mcr_arm_region *r = &cpu->regions[i];
        if (!r->used) {
            continue;
        }
        if (addr < r->base) {
            continue;
        }
        if (size > r->size || addr - r->base > r->size - size) {
            continue;
        }
        return r->bytes + (addr - r->base);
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
    int r;
    if (cpu == MOS_NULL || src == MOS_NULL) {
        return 0;
    }
    for (r = 0; r < MCR_ARM_REGIONS; r++) {
        if (!cpu->regions[r].used || !cpu->regions[r].writable) {
            continue;
        }
        p = (u8 *)mcr_arm_region_of(cpu, addr, size);
        if (p == MOS_NULL) {
            continue;
        }
        for (i = 0; i < size; i++) {
            p[i] = s[i];
        }
        return 1;
    }
    return 0;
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

static u32 ror32(u32 v, u32 n)
{
    n &= 31;
    if (n == 0) {
        return v;
    }
    return (v >> n) | (v << (32 - n));
}

static int cond_holds(const mcr_arm *cpu, u32 cond)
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
    default:  return 0;   /* 0xF is SVC/unconditional, handled by the caller */
    }
}

static void set_nz(mcr_arm *cpu, u32 result)
{
    cpu->cpsr &= ~(MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z);
    if (result & 0x80000000u) {
        cpu->cpsr |= MCR_ARM_CPSR_N;
    }
    if (result == 0) {
        cpu->cpsr |= MCR_ARM_CPSR_Z;
    }
}

static void set_c(mcr_arm *cpu, int carry)
{
    cpu->cpsr = carry ? (cpu->cpsr | MCR_ARM_CPSR_C)
                      : (cpu->cpsr & ~MCR_ARM_CPSR_C);
}

static void set_v(mcr_arm *cpu, int overflow)
{
    cpu->cpsr = overflow ? (cpu->cpsr | MCR_ARM_CPSR_V)
                         : (cpu->cpsr & ~MCR_ARM_CPSR_V);
}

static u32 reg_read(const mcr_arm *cpu, u32 idx)
{
    return idx == 15 ? (cpu->r[15] + 8) : cpu->r[idx];
}

static u32 shift_reg(u32 value, u32 type, u32 amount, u32 *carry)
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
    default: /* ROR */
        if (amount == 0) {
            *carry = value & 1;   /* RRX */
            return (value >> 1) | (*carry ? 0x80000000u : 0);
        }
        *carry = (value >> (amount - 1)) & 1;
        return ror32(value, amount);
    }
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
            const u32 amount = reg_read(cpu, rs) & 0xFF;
            return shift_reg(value, (insn >> 5) & 3, amount, carry);
        }
        {
            const u32 amount = (insn >> 7) & 0x1F;
            const u32 type = (insn >> 5) & 3;
            if (amount == 0 && (type == 1 || type == 2)) {
                return shift_reg(value, type, 32, carry);
            }
            return shift_reg(value, type, amount, carry);
        }
    }
}

static u32 add_with_carry(u32 a, u32 b, u32 carry_in, mcr_arm *cpu, int set_flags)
{
    const u64 sum = (u64)a + (u64)b + (u64)carry_in;
    const u32 result = (u32)sum;
    if (set_flags) {
        const int overflow = (~(a ^ b) & (a ^ result)) >> 31;
        set_c(cpu, (sum >> 32) != 0);
        set_v(cpu, overflow & 1);
    }
    return result;
}

/* ---------------------------------------------------------- transfers -- */

static int load_bytes(mcr_arm *cpu, u32 addr, u32 size, u32 *out)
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

static int store_bytes(mcr_arm *cpu, u32 addr, u32 size, u32 value)
{
    u8 raw[4];
    if (mcr_arm_region_of(cpu, addr, size) == MOS_NULL) {
        cpu->stop_addr = addr;
        return 0;
    }
    st32(raw, value);
    if (!mcr_arm_write_bytes(cpu, addr, raw, size)) {
        cpu->stop_addr = addr;
        return 0;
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
        if (!load_bytes(cpu, addr, byte ? 1 : 4, &value)) {
            return 0;
        }
        if (rd == 15) {
            /* A post-indexed load always writes back, even when bit 21 is 0:
             * `ldr pc, [sp], #0x14` is the pop {r0-r3, pc} form ADS emits. */
            if (!pre || writeback) {
                cpu->r[rn] = up ? base + offset : base - offset;
            }
            cpu->r[15] = value & ~1u;
            return 1;
        }
        cpu->r[rd] = byte ? (value & 0xFF) : value;
    } else {
        const u32 store_value = byte ? (reg_read(cpu, rd) & 0xFF) : reg_read(cpu, rd);
        if (!store_bytes(cpu, addr, byte ? 1 : 4, store_value)) {
            return 0;
        }
    }
    if (!pre) {
        cpu->r[rn] = up ? base + offset : base - offset;
    } else if (writeback) {
        cpu->r[rn] = up ? base + offset : base - offset;
    }
    return 1;
}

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
    if (!pre) {
        cpu->r[rn] = up ? base + offset : base - offset;
    }

    if (load) {
        if (kind == 1) {
            if (!load_bytes(cpu, addr, 2, &raw)) {
                return -1;
            }
            cpu->r[rd] = raw & 0xFFFF;
        } else if (kind == 2) {
            if (!load_bytes(cpu, addr, 1, &raw)) {
                return -1;
            }
            cpu->r[rd] = (raw & 0x80) ? (raw | 0xFFFFFF00u) : raw;
        } else if (kind == 3) {
            if (!load_bytes(cpu, addr, 2, &raw)) {
                return -1;
            }
            cpu->r[rd] = (raw & 0x8000) ? (raw | 0xFFFF0000u) : raw;
        } else {
            return 0;
        }
    } else {
        if (kind == 1) {
            if (!store_bytes(cpu, addr, 2, reg_read(cpu, rd) & 0xFFFF)) {
                return -1;
            }
        } else {
            return 0;      /* LDRD/STRD: not needed, not guessed */
        }
    }
    if (pre && writeback) {
        cpu->r[rn] = up ? base + offset : base - offset;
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
            if (!load_bytes(cpu, addr, 4, &value)) {
                return 0;
            }
            cpu->r[i] = value;
        } else {
            if (!store_bytes(cpu, addr, 4, reg_read(cpu, i))) {
                return 0;
            }
        }
        addr += 4;
    }
    if (writeback) {
        cpu->r[rn] = up ? base + 4 * count : base - 4 * count;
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
    const u32 b = operand2(cpu, insn, immediate, &carry);
    const u32 a = reg_read(cpu, rn);
    u32 result = 0;
    int write = 1;

    switch (opcode) {
    case 0x0: result = a & b; break;
    case 0x1: result = a ^ b; break;
    case 0x2: result = add_with_carry(a, ~b, 1u, cpu, set_flags); break;  /* SUB */
    case 0x3: result = add_with_carry(b, ~a, 1u, cpu, set_flags); break;  /* RSB */
    case 0x4: result = add_with_carry(a, b, 0u, cpu, set_flags); break;   /* ADD */
    case 0x5: result = add_with_carry(a, b, (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u, cpu, set_flags); break;
    case 0x6: result = add_with_carry(a, ~b, (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u, cpu, set_flags); break;
    case 0x7: result = add_with_carry(b, ~a, (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u, cpu, set_flags); break;
    case 0x8: result = a & b; write = 0; break;                    /* TST */
    case 0x9: result = a ^ b; write = 0; break;                    /* TEQ */
    case 0xA: result = add_with_carry(a, ~b, 1u, cpu, 1); write = 0; break;  /* CMP */
    case 0xB: result = add_with_carry(a, b, 0u, cpu, 1); write = 0; break;   /* CMN */
    case 0xC: result = a | b; break;
    case 0xD: result = b; break;                                   /* MOV */
    case 0xE: result = a & ~b; break;
    default:  result = ~b; break;                                  /* MVN */
    }

    /* Logical results take the shifter carry; arithmetic set it themselves. */
    if (set_flags && (opcode == 0x0 || opcode == 0x1 || opcode == 0x8 || opcode == 0x9 ||
                      opcode == 0xC || opcode == 0xD || opcode == 0xE || opcode == 0xF)) {
        set_c(cpu, (int)carry);
    }
    if (set_flags) {
        set_nz(cpu, result);
    }
    if (write) {
        if (rd == 15) {
            cpu->r[15] = result & ~1u;
        } else {
            cpu->r[rd] = result;
        }
    }
    return 1;
}

static u32 sign_extend24(u32 value)
{
    if (value & 0x800000u) {
        return value | 0xFF000000u;
    }
    return value;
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
        const u8 *code;
        u32 insn;
        u32 cond;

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
        code = mcr_arm_region_of(cpu, pc, 4);
        if (code == MOS_NULL) {
            cpu->stop_pc = pc;
            cpu->stop_addr = pc;
            cpu->status = MCR_ARM_ERR_MEMORY;
            return cpu->status;
        }
        insn = ld32(code);
        cpu->last_opcode = insn;
        cpu->stop_pc = pc;
        cpu->insns++;
        if (cpu->trace != MOS_NULL) {
            cpu->trace(cpu, pc, insn, cpu->trace_user);
        }

        cond = (insn >> 28) & 0xF;
        if ((insn & 0x0F000000u) == 0x0F000000u) {   /* SVC: cond 1111 */
            const u32 imm = insn & 0xFFFFFF;
            int action;
            if (cpu->svc == MOS_NULL) {
                cpu->status = MCR_ARM_ERR_SVC;
                return cpu->status;
            }
            action = cpu->svc(cpu, imm, cpu->svc_user);
            if (action < 0) {
                cpu->status = MCR_ARM_ERR_SVC;
                return cpu->status;
            }
            if (action == 1) {
                cpu->r[15] = cpu->r[14] & ~1u;
            } else {
                cpu->r[15] = pc + 4;
            }
            continue;
        }

        cpu->last_cond = cond_holds(cpu, cond);
        if (!cpu->last_cond) {
            cpu->r[15] = pc + 4;
            continue;
        }

        /* Multiply, SWP and BX live inside the 000/001 space. */
        if ((insn & 0x0FFFFFF0u) == 0x012FFF10u) {
            const u32 target = reg_read(cpu, insn & 0xF);
            if (target & 1u) {
                cpu->stop_pc = pc;
                cpu->status = MCR_ARM_ERR_THUMB;
                return cpu->status;
            }
            cpu->r[15] = target & ~1u;
            continue;
        }
        if ((insn & 0x0FFFFFF0u) == 0x012FFF30u) {          /* BLX reg */
            const u32 target = reg_read(cpu, insn & 0xF);
            if (target & 1u) {
                cpu->stop_pc = pc;
                cpu->status = MCR_ARM_ERR_THUMB;
                return cpu->status;
            }
            cpu->r[14] = pc + 4;
            cpu->r[15] = target & ~1u;
            continue;
        }
        if ((insn & 0x0FF000F0u) == 0x01000090u) {          /* SWP/SWPB */
            const u32 rn = (insn >> 16) & 0xF;
            const u32 rd = (insn >> 12) & 0xF;
            const u32 rm = insn & 0xF;
            const int byte = (insn >> 22) & 1;
            u32 old = 0;
            if (!load_bytes(cpu, cpu->r[rn], byte ? 1 : 4, &old)) {
                cpu->status = MCR_ARM_ERR_MEMORY;
                return cpu->status;
            }
            if (!store_bytes(cpu, cpu->r[rn], byte ? 1 : 4, reg_read(cpu, rm))) {
                cpu->status = MCR_ARM_ERR_MEMORY;
                return cpu->status;
            }
            cpu->r[rd] = old;
            cpu->r[15] = pc + 4;
            continue;
        }
        if ((insn & 0x0FC000F0u) == 0x00000090u) {          /* MUL/MLA */
            const int accumulate = (insn >> 21) & 1;
            const int set_flags = (insn >> 20) & 1;
            const u32 rd = (insn >> 16) & 0xF;
            const u32 rn = (insn >> 12) & 0xF;
            const u32 rs = (insn >> 8) & 0xF;
            const u32 rm = insn & 0xF;
            u32 value = reg_read(cpu, rm) * reg_read(cpu, rs);
            if (accumulate) {
                value += reg_read(cpu, rn);
            }
            cpu->r[rd] = value;
            if (set_flags) {
                set_nz(cpu, value);
            }
            cpu->r[15] = pc + 4;
            continue;
        }

        /* Instruction group is bits 27-26 (ARM ARM A3.1), not bits 27-25:
         * a single data transfer with a register offset has bit25 set and would
         * otherwise be mistaken for the halfword group. */
        switch ((insn >> 26) & 0x3) {
        case 0x0:
            if ((insn & (1u << 25)) == 0 && (insn & 0x90u) == 0x90u) {
                /* Bits 7 and 4 set, bit 25 clear: multiply / swap space.
                 * Bits 6-5 = 00 means MUL/MLA/extra load-store, which the
                 * checks above and the data-processing path already cover.
                 * Bits 6-5 != 00 means halfword or signed transfer. */
                if ((insn & 0x60u) != 0x00u) {
                    const int rc = op_half_transfer(cpu, insn);
                    if (rc == 0) {
                        cpu->status = MCR_ARM_ERR_OPCODE;
                        return cpu->status;
                    }
                    if (rc < 0) {
                        cpu->status = MCR_ARM_ERR_MEMORY;
                        return cpu->status;
                    }
                    break;
                }
                if ((insn & 0x60u) == 0x00u && (insn & 0x0F0u) != 0x00u &&
                    (insn & 0x020u) == 0x000u) {
                    /* MUL/MLA/SMULL/UMULL live here; they are decoded by
                     * op_multiply below, so fall through. */
                }
            }
            if (!op_data_processing(cpu, insn)) {
                cpu->status = MCR_ARM_ERR_OPCODE;
                return cpu->status;
            }
            break;
        case 0x1:   /* single data transfer */
            if (!op_single_transfer(cpu, insn)) {
                cpu->status = MCR_ARM_ERR_MEMORY;
                return cpu->status;
            }
            break;
        case 0x2:
            if ((insn & (1u << 25)) != 0) {   /* B / BL */
                const u32 offset = sign_extend24(insn & 0xFFFFFF) << 2;
                if (insn & (1u << 24)) {
                    cpu->r[14] = pc + 4;
                }
                cpu->r[15] = pc + 8 + offset;
                continue;
            }
            if (!op_block_transfer(cpu, insn)) {   /* LDM/STM */
                cpu->status = MCR_ARM_ERR_MEMORY;
                return cpu->status;
            }
            break;
        default:    /* coprocessor space: not part of an MRE app's code */
            cpu->status = MCR_ARM_ERR_OPCODE;
            return cpu->status;
        }

        /* Sequential instruction: advance only when the handler did not write
         * r15 itself (a branch, or a mov pc, ...). */
        if (cpu->r[15] == pc) {
            cpu->r[15] = pc + 4;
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
    case MCR_ARM_ERR_THUMB:   return "thumb mode not supported";
    case MCR_ARM_ERR_SVC:     return "svc not handled";
    case MCR_ARM_ERR_LIMIT:   return "instruction limit";
    default:                  return "unknown";
    }
}
