/* Francis's OS - MCR Thumb interpreter (the 16-bit half of the VXP executor).
 *
 * MRE apps built with ADS/RVCT for ARMv5TE mix ARM and Thumb code: an ARM
 * routine reaches a Thumb helper with `blx label`, and Thumb code reaches the
 * ARM import trampolines with `blx`/`bx`. This file runs the Thumb side.
 *
 * Coverage: the whole ARMv5T Thumb instruction set (shifts, add/sub, the
 * 16 ALU ops, hi-register ops and BX/BLX, every load/store form, PUSH/POP,
 * LDMIA/STMIA, conditional and unconditional branches, BL and BLX pairs,
 * SVC), plus the few 16-bit ARMv6/v7 encodings that cannot be mistaken for
 * anything else (SXTH/SXTB/UXTH/UXTB, REV/REV16/REVSH, CBZ/CBNZ, hints).
 *
 * Not implemented, and stopped with MCR_ARM_ERR_THUMB plus the PC:
 *   - 32-bit Thumb-2 instructions other than BL/BLX (an ARMv5 app has none),
 *   - IT blocks, CPS, SETEND, BKPT and the permanently undefined space.
 *
 * Reference: ARM Architecture Reference Manual DDI 0100I, chapter A7 (Thumb
 * instructions) and DDI 0406C, A6.2 (16-bit encodings) / A8.8.25 (BL/BLX).
 */
#include "mcr_arm_internal.h"

static u32 treg(const mcr_arm *cpu, u32 idx, u32 pc)
{
    /* In Thumb state the PC reads as the instruction address + 4. */
    return idx == 15 ? pc + 4 : cpu->r[idx];
}

static u32 popcount8(u32 v)
{
    u32 n = 0;
    while (v != 0) {
        n += v & 1u;
        v >>= 1;
    }
    return n;
}

static u32 sext(u32 value, u32 bits)
{
    const u32 sign = 1u << (bits - 1);
    return (value ^ sign) - sign;
}

static mcr_arm_status svc_call(mcr_arm *cpu, u32 imm, u32 next_pc)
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
        mcr_arm_x_bx(cpu, cpu->r[14]);
    } else {
        cpu->r[15] = next_pc;
    }
    return MCR_ARM_OK;
}

/* 010000: the sixteen register ALU operations. */
static void alu_op(mcr_arm *cpu, u32 op, u32 rd, u32 rm)
{
    const u32 a = cpu->r[rd];
    const u32 b = cpu->r[rm];
    const u32 cin = (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u;
    u32 carry = cin;
    u32 result;

    switch (op) {
    case 0x0: result = a & b; break;                                    /* AND */
    case 0x1: result = a ^ b; break;                                    /* EOR */
    case 0x2: result = mcr_arm_x_shift_reg(a, 0, b, &carry); break;     /* LSL */
    case 0x3: result = mcr_arm_x_shift_reg(a, 1, b, &carry); break;     /* LSR */
    case 0x4: result = mcr_arm_x_shift_reg(a, 2, b, &carry); break;     /* ASR */
    case 0x5: result = mcr_arm_x_adc(cpu, a, b, cin, 1); break;         /* ADC */
    case 0x6: result = mcr_arm_x_adc(cpu, a, ~b, cin, 1); break;        /* SBC */
    case 0x7: result = mcr_arm_x_shift_reg(a, 3, b, &carry); break;     /* ROR */
    case 0x8: result = a & b; break;                                    /* TST */
    case 0x9: result = mcr_arm_x_adc(cpu, 0, ~b, 1u, 1); break;         /* NEG */
    case 0xA: result = mcr_arm_x_adc(cpu, a, ~b, 1u, 1); break;         /* CMP */
    case 0xB: result = mcr_arm_x_adc(cpu, a, b, 0u, 1); break;          /* CMN */
    case 0xC: result = a | b; break;                                    /* ORR */
    case 0xD: result = a * b; break;                                    /* MUL */
    case 0xE: result = a & ~b; break;                                   /* BIC */
    default:  result = ~b; break;                                       /* MVN */
    }
    mcr_arm_x_set_nz(cpu, result);
    if (op == 0x2 || op == 0x3 || op == 0x4 || op == 0x7) {
        mcr_arm_x_set_c(cpu, (int)carry);
    }
    if (op != 0x8 && op != 0xA && op != 0xB) {
        cpu->r[rd] = result;
    }
}

/* One Thumb instruction. Always inlined so that mcr_thumb_run keeps the
 * register state in one stack frame across a run of Thumb code. */
static inline __attribute__((always_inline)) mcr_arm_status thumb_exec(mcr_arm *cpu, u32 pc)
{
    const u8 *code = mcr_arm_x_fetch(cpu, pc, 2);
    u32 h;
    u32 npc = pc + 2;

    if (code == MOS_NULL) {
        cpu->stop_pc = pc;
        cpu->stop_addr = pc;
        return MCR_ARM_ERR_MEMORY;
    }
    h = mcr_arm_x_ld16(code);
    cpu->last_opcode = h;
    cpu->last_cond = 1;
    cpu->stop_pc = pc;
    cpu->insns++;
    if (cpu->trace != MOS_NULL) {
        cpu->trace(cpu, pc, h, cpu->trace_user);
    }

    switch (h >> 13) {
    case 0: {
        const u32 rd = h & 7;
        if (((h >> 11) & 3) != 3) {
            /* LSL/LSR/ASR Rd, Rm, #imm5 */
            const u32 type = (h >> 11) & 3;
            const u32 rm = (h >> 3) & 7;
            u32 imm = (h >> 6) & 31;
            u32 carry = (cpu->cpsr & MCR_ARM_CPSR_C) ? 1u : 0u;
            u32 result;
            if (imm == 0 && type != 0) {
                imm = 32;                     /* LSR/ASR #0 encode #32 */
            }
            result = mcr_arm_x_shift_imm(cpu->r[rm], type, imm, &carry);
            mcr_arm_x_set_nz(cpu, result);
            mcr_arm_x_set_c(cpu, (int)carry);
            cpu->r[rd] = result;
        } else {
            /* ADD/SUB Rd, Rn, Rm|#imm3 */
            const u32 rn = (h >> 3) & 7;
            const u32 field = (h >> 6) & 7;
            const u32 b = (h & (1u << 10)) ? field : cpu->r[field];
            if (h & (1u << 9)) {
                cpu->r[rd] = mcr_arm_x_adc(cpu, cpu->r[rn], ~b, 1u, 1);
            } else {
                cpu->r[rd] = mcr_arm_x_adc(cpu, cpu->r[rn], b, 0u, 1);
            }
            mcr_arm_x_set_nz(cpu, cpu->r[rd]);
        }
        break;
    }
    case 1: {
        /* MOV/CMP/ADD/SUB Rd, #imm8 */
        const u32 rd = (h >> 8) & 7;
        const u32 imm = h & 0xFF;
        u32 result;
        switch ((h >> 11) & 3) {
        case 0:
            result = imm;
            cpu->r[rd] = result;
            break;
        case 1:
            result = mcr_arm_x_adc(cpu, cpu->r[rd], ~imm, 1u, 1);
            break;
        case 2:
            result = mcr_arm_x_adc(cpu, cpu->r[rd], imm, 0u, 1);
            cpu->r[rd] = result;
            break;
        default:
            result = mcr_arm_x_adc(cpu, cpu->r[rd], ~imm, 1u, 1);
            cpu->r[rd] = result;
            break;
        }
        mcr_arm_x_set_nz(cpu, result);
        break;
    }
    case 2:
        if ((h >> 10) == 0x10) {
            alu_op(cpu, (h >> 6) & 0xF, h & 7, (h >> 3) & 7);
        } else if ((h >> 10) == 0x11) {
            /* Hi-register ADD/CMP/MOV and BX/BLX */
            const u32 rd = (h & 7) | ((h >> 4) & 8);
            const u32 rm = (h >> 3) & 0xF;
            const u32 value = treg(cpu, rm, pc);
            switch ((h >> 8) & 3) {
            case 0: {
                const u32 sum = treg(cpu, rd, pc) + value;
                if (rd == 15) {
                    npc = sum & ~1u;
                } else {
                    cpu->r[rd] = sum;
                }
                break;
            }
            case 1: {
                const u32 r = mcr_arm_x_adc(cpu, treg(cpu, rd, pc), ~value, 1u, 1);
                mcr_arm_x_set_nz(cpu, r);
                break;
            }
            case 2:
                if (rd == 15) {
                    npc = value & ~1u;
                } else {
                    cpu->r[rd] = value;
                }
                break;
            default:
                if (h & 0x0007u) {
                    return MCR_ARM_ERR_THUMB;      /* SBZ bits set */
                }
                if (h & 0x0080u) {                 /* BLX Rm */
                    if (rm == 15) {
                        return MCR_ARM_ERR_THUMB;
                    }
                    cpu->r[14] = (pc + 2) | 1u;
                }
                mcr_arm_x_bx(cpu, value);
                return MCR_ARM_OK;
            }
        } else if ((h >> 11) == 0x09) {
            /* LDR Rd, [PC, #imm8*4] */
            const u32 rd = (h >> 8) & 7;
            const u32 addr = ((pc + 4) & ~3u) + (h & 0xFF) * 4;
            u32 v = 0;
            if (!mcr_arm_x_load(cpu, addr, 4, &v)) {
                return MCR_ARM_ERR_MEMORY;
            }
            cpu->r[rd] = v;
        } else {
            /* 0101: load/store with register offset */
            const u32 rd = h & 7;
            const u32 addr = cpu->r[(h >> 3) & 7] + cpu->r[(h >> 6) & 7];
            u32 v = 0;
            switch ((h >> 9) & 7) {
            case 0:
                if (!mcr_arm_x_store(cpu, addr, 4, cpu->r[rd])) {
                    return MCR_ARM_ERR_MEMORY;
                }
                break;
            case 1:
                if (!mcr_arm_x_store(cpu, addr, 2, cpu->r[rd] & 0xFFFF)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                break;
            case 2:
                if (!mcr_arm_x_store(cpu, addr, 1, cpu->r[rd] & 0xFF)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                break;
            case 3:
                if (!mcr_arm_x_load(cpu, addr, 1, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = sext(v, 8);
                break;
            case 4:
                if (!mcr_arm_x_load(cpu, addr, 4, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = v;
                break;
            case 5:
                if (!mcr_arm_x_load(cpu, addr, 2, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = v;
                break;
            case 6:
                if (!mcr_arm_x_load(cpu, addr, 1, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = v;
                break;
            default:
                if (!mcr_arm_x_load(cpu, addr, 2, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = sext(v, 16);
                break;
            }
        }
        break;
    case 3: {
        /* STR/LDR (imm5*4) and STRB/LDRB (imm5) */
        const int byte = (h >> 12) & 1;
        const int load = (h >> 11) & 1;
        const u32 rd = h & 7;
        const u32 imm = (h >> 6) & 31;
        const u32 addr = cpu->r[(h >> 3) & 7] + (byte ? imm : imm * 4);
        const u32 size = byte ? 1u : 4u;
        if (load) {
            u32 v = 0;
            if (!mcr_arm_x_load(cpu, addr, size, &v)) {
                return MCR_ARM_ERR_MEMORY;
            }
            cpu->r[rd] = v;
        } else if (!mcr_arm_x_store(cpu, addr, size, byte ? (cpu->r[rd] & 0xFF) : cpu->r[rd])) {
            return MCR_ARM_ERR_MEMORY;
        }
        break;
    }
    case 4: {
        const int load = (h >> 11) & 1;
        if ((h & 0x1000u) == 0) {
            /* STRH/LDRH Rd, [Rn, #imm5*2] */
            const u32 rd = h & 7;
            const u32 addr = cpu->r[(h >> 3) & 7] + ((h >> 6) & 31) * 2;
            if (load) {
                u32 v = 0;
                if (!mcr_arm_x_load(cpu, addr, 2, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = v;
            } else if (!mcr_arm_x_store(cpu, addr, 2, cpu->r[rd] & 0xFFFF)) {
                return MCR_ARM_ERR_MEMORY;
            }
        } else {
            /* STR/LDR Rd, [SP, #imm8*4] */
            const u32 rd = (h >> 8) & 7;
            const u32 addr = cpu->r[13] + (h & 0xFF) * 4;
            if (load) {
                u32 v = 0;
                if (!mcr_arm_x_load(cpu, addr, 4, &v)) {
                    return MCR_ARM_ERR_MEMORY;
                }
                cpu->r[rd] = v;
            } else if (!mcr_arm_x_store(cpu, addr, 4, cpu->r[rd])) {
                return MCR_ARM_ERR_MEMORY;
            }
        }
        break;
    }
    case 5:
        if ((h & 0x1000u) == 0) {
            /* ADD Rd, PC|SP, #imm8*4 */
            const u32 rd = (h >> 8) & 7;
            const u32 base = (h & 0x0800u) ? cpu->r[13] : ((pc + 4) & ~3u);
            cpu->r[rd] = base + (h & 0xFF) * 4;
        } else if ((h & 0xFF00u) == 0xB000u) {
            /* ADD/SUB SP, #imm7*4 */
            const u32 imm = (h & 0x7F) * 4;
            cpu->r[13] = (h & 0x80u) ? cpu->r[13] - imm : cpu->r[13] + imm;
        } else if ((h & 0xF500u) == 0xB100u) {
            /* CBZ/CBNZ Rn, label (ARMv7, forward only) */
            const u32 v = cpu->r[h & 7];
            const u32 off = (((h >> 9) & 1u) << 6) | (((h >> 3) & 31u) << 1);
            const int nonzero = (h & 0x0800u) != 0;
            if (nonzero ? (v != 0) : (v == 0)) {
                npc = pc + 4 + off;
            }
        } else if ((h & 0xFF00u) == 0xB200u) {
            /* SXTH/SXTB/UXTH/UXTB (ARMv6) */
            const u32 v = cpu->r[(h >> 3) & 7];
            u32 r;
            switch ((h >> 6) & 3) {
            case 0: r = sext(v & 0xFFFF, 16); break;
            case 1: r = sext(v & 0xFF, 8); break;
            case 2: r = v & 0xFFFF; break;
            default: r = v & 0xFF; break;
            }
            cpu->r[h & 7] = r;
        } else if ((h & 0xF600u) == 0xB400u) {
            /* PUSH {rlist[, LR]} / POP {rlist[, PC]} */
            const int load = (h >> 11) & 1;
            const int extra = (h >> 8) & 1;
            const u32 list = h & 0xFF;
            const u32 count = popcount8(list) + (u32)extra;
            u32 addr;
            u32 i;
            if (count == 0) {
                return MCR_ARM_ERR_THUMB;
            }
            if (!load) {
                addr = cpu->r[13] - 4 * count;
                {
                    u32 a = addr;
                    for (i = 0; i < 8; i++) {
                        if (list & (1u << i)) {
                            if (!mcr_arm_x_store(cpu, a, 4, cpu->r[i])) {
                                return MCR_ARM_ERR_MEMORY;
                            }
                            a += 4;
                        }
                    }
                    if (extra && !mcr_arm_x_store(cpu, a, 4, cpu->r[14])) {
                        return MCR_ARM_ERR_MEMORY;
                    }
                }
                cpu->r[13] = addr;
            } else {
                u32 vals[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
                u32 n = 0;
                addr = cpu->r[13];
                /* Read everything first so a fault leaves the registers as
                 * they were (the fault state is then the real one). */
                for (i = 0; i < count; i++) {
                    if (!mcr_arm_x_load(cpu, addr + 4 * i, 4, &vals[i])) {
                        return MCR_ARM_ERR_MEMORY;
                    }
                }
                for (i = 0; i < 8; i++) {
                    if (list & (1u << i)) {
                        cpu->r[i] = vals[n++];
                    }
                }
                cpu->r[13] = addr + 4 * count;
                if (extra) {
                    /* ARMv5T: POP {PC} interworks. */
                    mcr_arm_x_bx(cpu, vals[n]);
                    return MCR_ARM_OK;
                }
            }
        } else if ((h & 0xFF00u) == 0xBA00u && ((h >> 6) & 3) != 2) {
            /* REV / REV16 / REVSH (ARMv6) */
            const u32 v = cpu->r[(h >> 3) & 7];
            u32 r;
            switch ((h >> 6) & 3) {
            case 0:
                r = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
                break;
            case 1:
                r = ((v >> 8) & 0x00FF00FFu) | ((v << 8) & 0xFF00FF00u);
                break;
            default:
                r = sext(((v >> 8) & 0xFFu) | ((v & 0xFFu) << 8), 16);
                break;
            }
            cpu->r[h & 7] = r;
        } else if ((h & 0xFF0Fu) == 0xBF00u) {
            /* NOP/YIELD/WFE/WFI/SEV: hints, nothing to do here */
        } else {
            /* IT, BKPT, CPS, SETEND: not part of an ARMv5 app */
            return MCR_ARM_ERR_THUMB;
        }
        break;
    case 6:
        if ((h & 0x1000u) == 0) {
            /* STMIA/LDMIA Rn!, {rlist} */
            const int load = (h >> 11) & 1;
            const u32 rn = (h >> 8) & 7;
            const u32 list = h & 0xFF;
            const u32 count = popcount8(list);
            const u32 base = cpu->r[rn];
            u32 vals[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            u32 i;
            u32 n = 0;
            if (count == 0) {
                return MCR_ARM_ERR_THUMB;
            }
            if (load) {
                for (i = 0; i < count; i++) {
                    if (!mcr_arm_x_load(cpu, base + 4 * i, 4, &vals[i])) {
                        return MCR_ARM_ERR_MEMORY;
                    }
                }
                for (i = 0; i < 8; i++) {
                    if (list & (1u << i)) {
                        cpu->r[i] = vals[n++];
                    }
                }
                if ((list & (1u << rn)) == 0) {
                    cpu->r[rn] = base + 4 * count;
                }
            } else {
                for (i = 0; i < 8; i++) {
                    if (list & (1u << i)) {
                        if (!mcr_arm_x_store(cpu, base + 4 * n, 4, cpu->r[i])) {
                            return MCR_ARM_ERR_MEMORY;
                        }
                        n++;
                    }
                }
                cpu->r[rn] = base + 4 * count;
            }
        } else {
            const u32 cond = (h >> 8) & 0xF;
            if (cond == 0xF) {                     /* SVC #imm8 */
                return svc_call(cpu, h & 0xFF, pc + 2);
            }
            if (cond == 0xE) {                     /* permanently undefined */
                return MCR_ARM_ERR_THUMB;
            }
            cpu->last_cond = mcr_arm_x_cond(cpu, cond);
            if (cpu->last_cond) {
                npc = pc + 4 + (sext(h & 0xFF, 8) << 1);
            }
        }
        break;
    default: /* 111 */
        if ((h >> 11) == 0x1C) {
            /* B label (imm11) */
            npc = pc + 4 + (sext(h & 0x7FF, 11) << 1);
        } else if ((h >> 11) == 0x1E) {
            /* First half of BL/BLX. The pair is executed as one instruction;
             * the J1/J2 decode (DDI 0406C A8.8.25) gives the same offset as
             * the ARMv5 two-step form whenever J1 = J2 = 1, which is every
             * BL an ARMv5 toolchain can emit. */
            const u8 *c2 = mcr_arm_x_fetch(cpu, pc + 2, 2);
            u32 h2;
            u32 s;
            u32 i1;
            u32 i2;
            u32 imm;
            if (c2 == MOS_NULL) {
                cpu->stop_addr = pc + 2;
                return MCR_ARM_ERR_MEMORY;
            }
            h2 = mcr_arm_x_ld16(c2);
            cpu->last_opcode = (h << 16) | h2;
            if ((h2 & 0xC000u) != 0xC000u) {
                return MCR_ARM_ERR_THUMB;          /* other Thumb-2 forms */
            }
            s = (h >> 10) & 1u;
            i1 = (((h2 >> 13) & 1u) ^ s) ^ 1u;
            i2 = (((h2 >> 11) & 1u) ^ s) ^ 1u;
            imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((h & 0x3FFu) << 12) |
                  ((h2 & 0x7FFu) << 1);
            imm = sext(imm, 25);
            cpu->r[14] = (pc + 4) | 1u;
            if (h2 & 0x1000u) {                    /* BL: stays in Thumb */
                npc = pc + 4 + imm;
            } else {                               /* BLX: to ARM */
                if (h2 & 1u) {
                    return MCR_ARM_ERR_THUMB;      /* H bit must be 0 */
                }
                cpu->cpsr &= ~MCR_ARM_CPSR_T;
                cpu->r[15] = ((pc + 4) & ~3u) + imm;
                return MCR_ARM_OK;
            }
        } else {
            /* 11101 / 11111 on their own: a 32-bit Thumb-2 instruction, or
             * the second half of a BL pair entered in the middle. */
            return MCR_ARM_ERR_THUMB;
        }
        break;
    }

    cpu->r[15] = npc;
    return MCR_ARM_OK;
}

mcr_arm_status mcr_thumb_step(mcr_arm *cpu, u32 pc)
{
    return thumb_exec(cpu, pc);
}

/* Runs Thumb instructions until the T bit clears, pc reaches idle or 0, the
 * instruction count reaches max_insns, or an instruction fails. The caller
 * (mcr_arm_run) handles each of those stop cases; this loop only returns. */
mcr_arm_status mcr_thumb_run(mcr_arm *cpu, u32 max_insns, u32 idle)
{
    while (cpu->insns < max_insns) {
        const u32 pc = cpu->r[15];
        mcr_arm_status st;
        if (pc == idle || pc == 0u || (cpu->cpsr & MCR_ARM_CPSR_T) == 0) {
            break;
        }
        st = thumb_exec(cpu, pc);
        if (st != MCR_ARM_OK) {
            return st;
        }
    }
    return MCR_ARM_OK;
}
