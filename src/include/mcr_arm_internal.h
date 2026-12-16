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

u32 mcr_arm_x_ld32(const u8 *p);
/* Host pointer to code at pc (cached executable span); NULL when unmapped. */
const u8 *mcr_arm_x_fetch(mcr_arm *cpu, u32 pc, u32 size);
u16 mcr_arm_x_ld16(const u8 *p);

int mcr_arm_x_cond(const mcr_arm *cpu, u32 cond);
void mcr_arm_x_set_nz(mcr_arm *cpu, u32 result);
void mcr_arm_x_set_c(mcr_arm *cpu, int carry);

/* Shift with the immediate-form rules: amount 0 with type 3 is RRX, and the
 * caller passes 32 for LSR/ASR #0. Amounts above 32 are allowed. */
u32 mcr_arm_x_shift_imm(u32 value, u32 type, u32 amount, u32 *carry);
/* Shift by a register: amount is Rs[7:0]; 0 leaves value and carry alone. */
u32 mcr_arm_x_shift_reg(u32 value, u32 type, u32 amount, u32 *carry);

u32 mcr_arm_x_adc(mcr_arm *cpu, u32 a, u32 b, u32 carry_in, int set_flags);

/* Guest memory access; on failure stop_addr holds the address. */
int mcr_arm_x_load(mcr_arm *cpu, u32 addr, u32 size, u32 *out);
int mcr_arm_x_store(mcr_arm *cpu, u32 addr, u32 size, u32 value);

/* Interworking branch (BX semantics): bit 0 of target picks the state. */
void mcr_arm_x_bx(mcr_arm *cpu, u32 target);

/* Executes one Thumb instruction at pc (a BL/BLX pair counts as one). Returns
 * MCR_ARM_OK to keep going, or the stop status. Sets r15 for the next step. */
mcr_arm_status mcr_thumb_step(mcr_arm *cpu, u32 pc);

#endif /* MCR_ARM_INTERNAL_H */
