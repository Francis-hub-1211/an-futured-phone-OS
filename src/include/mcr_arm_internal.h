/* Francis's OS - MCR ARM interpreter internals.
 *
 * Shared between the A32 decoder (src/mcr/exec/mcr_arm.c) and the Thumb
 * decoder (src/mcr/exec/mcr_thumb.c). Not part of the public interface: only
 * the two decoders include this file.
 */
#ifndef MCR_ARM_INTERNAL_H
#define MCR_ARM_INTERNAL_H

#include "mcr_arm.h"

/* Saturation flag (ARMv5TE QADD/SMLAxy). Kept in the same place as on a real
 * CPSR so MRS/MSR move it with the condition flags. */
#define MCR_ARM_CPSR_Q  (1u << 27)

/* ------------------------------------------------- guest memory, fast -- *
 * The interpreter spends most of its time fetching instructions and moving
 * data, so the cache-hit paths are inline: one subtraction and two compares
 * give the host pointer. A miss calls the table scan in mcr_arm.c, which
 * refills the cache. */
const u8 *mcr_arm_x_rd_miss(mcr_arm *cpu, u32 addr, u32 size);
u8 *mcr_arm_x_wr_miss(mcr_arm *cpu, u32 addr, u32 size);
const u8 *mcr_arm_x_fetch_miss(mcr_arm *cpu, u32 pc, u32 size);

static inline const u8 *mcr_arm_x_rd(mcr_arm *cpu, u32 addr, u32 size)
{
    const u32 off = addr - cpu->rd_lo;
    if (off < cpu->rd_span) {   /* size is 1..4 here */
        return cpu->rd_host + off;
    }
    return mcr_arm_x_rd_miss(cpu, addr, size);
}

static inline u8 *mcr_arm_x_wr(mcr_arm *cpu, u32 addr, u32 size)
{
    const u32 off = addr - cpu->wr_lo;
    if (off < cpu->wr_span) {   /* size is 1..4 here */
        return cpu->wr_host + off;
    }
    return mcr_arm_x_wr_miss(cpu, addr, size);
}

/* Host pointer to code at pc; NULL when unmapped. */
static inline const u8 *mcr_arm_x_fetch(mcr_arm *cpu, u32 pc, u32 size)
{
    const u32 off = pc - cpu->code_lo;
    if (off < cpu->code_span) {   /* size is 1..4 here */
        return cpu->code_host + off;
    }
    return mcr_arm_x_fetch_miss(cpu, pc, size);
}

/* Little-endian loads/stores of guest bytes. The guest is little-endian; on a
 * little-endian host (x86, the ARM phone, wasm) one unaligned access does it,
 * __builtin_memcpy being the portable way to say so even under -fno-builtin.
 * Elsewhere the bytes are assembled one by one. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
static inline u32 mcr_arm_x_ld32(const u8 *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }
static inline u16 mcr_arm_x_ld16(const u8 *p) { u16 v; __builtin_memcpy(&v, p, 2); return v; }
static inline void mcr_arm_x_st32(u8 *p, u32 v) { __builtin_memcpy(p, &v, 4); }
static inline void mcr_arm_x_st16(u8 *p, u16 v) { __builtin_memcpy(p, &v, 2); }
#else
static inline u32 mcr_arm_x_ld32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static inline u16 mcr_arm_x_ld16(const u8 *p) { return (u16)((u32)p[0] | ((u32)p[1] << 8)); }
static inline void mcr_arm_x_st32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static inline void mcr_arm_x_st16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
#endif

/* ------------------------------------------------- flags and shifts -- *
 * Called for almost every instruction, so inline. */

/* Condition codes as one table lookup: bit f of k_cond[cond] says whether the
 * condition passes when NZCV == f (ARM ARM A3.2.1; 0xF is decoded apart and
 * never passes here). Generated from the A3.2.1 truth table. */
static const u16 mcr_arm_x_cond_tab[16] = {
    0xF0F0u, 0x0F0Fu, 0xCCCCu, 0x3333u, 0xFF00u, 0x00FFu, 0xAAAAu, 0x5555u,
    0x0C0Cu, 0xF3F3u, 0xAA55u, 0x55AAu, 0x0A05u, 0xF5FAu, 0xFFFFu, 0x0000u,
};

static inline int mcr_arm_x_cond(const mcr_arm *cpu, u32 cond)
{
    return (mcr_arm_x_cond_tab[cond & 15u] >> (cpu->cpsr >> 28)) & 1;
}

static inline void mcr_arm_x_set_nz(mcr_arm *cpu, u32 result)
{
    cpu->cpsr = (cpu->cpsr & ~(MCR_ARM_CPSR_N | MCR_ARM_CPSR_Z)) | (result & MCR_ARM_CPSR_N) |
                (result == 0 ? MCR_ARM_CPSR_Z : 0u);
}

static inline void mcr_arm_x_set_c(mcr_arm *cpu, int carry)
{
    cpu->cpsr = (cpu->cpsr & ~MCR_ARM_CPSR_C) | (carry ? MCR_ARM_CPSR_C : 0u);
}

static inline void mcr_arm_x_set_v(mcr_arm *cpu, int overflow)
{
    cpu->cpsr = (cpu->cpsr & ~MCR_ARM_CPSR_V) | (overflow ? MCR_ARM_CPSR_V : 0u);
}

static inline u32 mcr_arm_x_ror32(u32 v, u32 n)
{
    n &= 31u;
    return n == 0 ? v : (v >> n) | (v << (32u - n));
}

/* Immediate-shift operand (A5.1.4-A5.1.13); *carry is the shifter carry-out,
 * left as passed in when the shift does not produce one. */
static inline u32 mcr_arm_x_shift_imm(u32 value, u32 type, u32 amount, u32 *carry)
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
        return mcr_arm_x_ror32(value, amount);
    }
}

/* a + b + carry_in; with set_flags, C and V are written in one update. */
static inline u32 mcr_arm_x_adc(mcr_arm *cpu, u32 a, u32 b, u32 carry_in, int set_flags)
{
    const u32 result = a + b + carry_in;
    if (set_flags) {
        /* carry out of bit 31: the sum wrapped (with carry_in, a tie counts) */
        const u32 c = carry_in ? (result <= a) : (result < a);
        const u32 v = (~(a ^ b) & (a ^ result)) >> 31;
        cpu->cpsr = (cpu->cpsr & ~(MCR_ARM_CPSR_C | MCR_ARM_CPSR_V)) |
                    (c ? MCR_ARM_CPSR_C : 0u) | (v ? MCR_ARM_CPSR_V : 0u);
    }
    return result;
}

/* Shift by a register: amount is Rs[7:0]; 0 leaves value and carry alone. */
u32 mcr_arm_x_shift_reg(u32 value, u32 type, u32 amount, u32 *carry);


/* Unmapped load: 0 from the null page if it is on (see mcr_arm.h), else a
 * fault with stop_addr set. Out of line: only reached on a miss. */
int mcr_arm_x_load_unmapped(mcr_arm *cpu, u32 addr, u32 size, u32 *out);

/* Guest memory access; on failure stop_addr holds the address. */
static inline int mcr_arm_x_load(mcr_arm *cpu, u32 addr, u32 size, u32 *out)
{
    const u8 *p = mcr_arm_x_rd(cpu, addr, size);
    if (p == MOS_NULL) {
        return mcr_arm_x_load_unmapped(cpu, addr, size, out);
    }
    *out = size == 4u ? mcr_arm_x_ld32(p) : (size == 2u ? mcr_arm_x_ld16(p) : p[0]);
    return 1;
}

static inline int mcr_arm_x_store(mcr_arm *cpu, u32 addr, u32 size, u32 value)
{
    u8 *p = mcr_arm_x_wr(cpu, addr, size);
    if (p == MOS_NULL) {
        cpu->stop_addr = addr;
        return 0;
    }
    if (size == 4u) {
        mcr_arm_x_st32(p, value);
    } else if (size == 2u) {
        mcr_arm_x_st16(p, (u16)value);
    } else {
        p[0] = (u8)value;
    }
    return 1;
}

/* Interworking branch (BX semantics): bit 0 of target picks the state. */
void mcr_arm_x_bx(mcr_arm *cpu, u32 target);

/* Executes one Thumb instruction at pc (a BL/BLX pair counts as one). Returns
 * MCR_ARM_OK to keep going, or the stop status. Sets r15 for the next step. */
mcr_arm_status mcr_thumb_step(mcr_arm *cpu, u32 pc);
mcr_arm_status mcr_thumb_run(mcr_arm *cpu, u32 max_insns, u32 idle);

#endif /* MCR_ARM_INTERNAL_H */
