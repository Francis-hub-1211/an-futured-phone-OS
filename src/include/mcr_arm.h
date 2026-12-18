/* Francis's OS - MCR ARM32/Thumb interpreter (the VXP executor).
 *
 * A VXP file is ARM machine code; the phone's MRE kernel is what runs it. MCR
 * cannot link a MediaTek kernel, so it interprets the code itself and answers
 * the app's SVC calls (the vm_* API) from our own bridge.
 *
 * Scope, stated plainly:
 *   - ARM (A32, ARMv5TE) and Thumb (ARMv5T, src/mcr/exec/mcr_thumb.c) with
 *     interworking: BX, BLX (register and immediate), LDR/LDM/POP into PC and
 *     the SVC return all honour bit 0. Tank City is pure ARM, but other games
 *     call Thumb helpers with `blx label` (Avengers at 0x113c78). The CPSR T
 *     bit says which decoder runs.
 *   - 32-bit Thumb-2 instructions other than BL/BLX stop with
 *     MCR_ARM_ERR_THUMB; an ARMv5 toolchain never emits them.
 *   - No MMU, no caches, no coprocessor: those instructions stop the run with
 *     MCR_ARM_ERR_OPCODE and the PC, so the gap is a fact, not a silent wrong
 *     answer.
 *   - Memory is a small region table (base, size, bytes). A load or store that
 *     no region covers stops the run with MCR_ARM_ERR_MEMORY and the address.
 *
 * The ABI comes from the working host harness (tools/mcr_host/mcr_host.py):
 * r9 = data base, the 5-word context block at data_base-0x80, SP at the top of
 * the stack region, LR = idle address, and every imported vm_* function is
 * reached through `svc 0x700001` (name in r0) followed by a trampoline
 * `svc 0x800000 | index`. The SVC handler below sees those numbers and decides
 * what the call returns.
 */
#ifndef MCR_ARM_H
#define MCR_ARM_H

#include "mcr.h"

#define MCR_ARM_REGIONS 8

/* CPSR bits we keep: the condition flags, Q (mcr_arm_internal.h) and T. */
#define MCR_ARM_CPSR_T  (1u << 5)
#define MCR_ARM_CPSR_N  (1u << 31)
#define MCR_ARM_CPSR_Z  (1u << 30)
#define MCR_ARM_CPSR_C  (1u << 29)
#define MCR_ARM_CPSR_V  (1u << 28)

typedef enum {
    MCR_ARM_OK = 0,
    MCR_ARM_ERR_ARG,        /* null pointer, bad region */
    MCR_ARM_ERR_REGION,     /* region table full or overlapping */
    MCR_ARM_ERR_MEMORY,     /* unmapped read/write/fetch */
    MCR_ARM_ERR_OPCODE,     /* instruction MCR does not implement */
    MCR_ARM_ERR_THUMB,      /* Thumb instruction MCR does not implement */
    MCR_ARM_ERR_SVC,        /* SVC with no handler, or handler refused */
    MCR_ARM_ERR_LIMIT       /* instruction budget used up */
} mcr_arm_status;

typedef struct {
    u32 base;
    u32 size;
    u8 *bytes;
    u8 writable;
    u8 executable;
    u8 used;
} mcr_arm_region;

/* Return value of the SVC handler:
 *   0  -> keep going at pc + 4 (the SVC behaves like a call that returned)
 *   1  -> the call returns to LR (what the MRE import trampolines do)
 *  -1  -> stop with MCR_ARM_ERR_SVC
 */
typedef struct mcr_arm mcr_arm;
typedef int (*mcr_arm_svc_fn)(mcr_arm *cpu, u32 imm, void *user);
/* Optional: called before each instruction executes. Diagnostic only. */
typedef void (*mcr_arm_trace_fn)(mcr_arm *cpu, u32 pc, u32 insn, void *user);

struct mcr_arm {
    u32 r[16];
    u32 cpsr;
    mcr_arm_region regions[MCR_ARM_REGIONS];
    u32 insns;
    u32 stop_pc;
    u32 stop_addr;
    u32 last_opcode;
    int last_cond;          /* 1 when the last instruction's condition passed */
    mcr_arm_status status;
    mcr_arm_svc_fn svc;
    void *svc_user;
    mcr_arm_trace_fn trace;
    void *trace_user;
    /* Lookup caches (not state): the region of the last read, of the last
     * write (writable regions only) and of the last instruction fetch, each as
     * start address, length and host bytes. A length of 0 is an empty cache.
     * Regions never overlap, so a hit gives exactly what the table scan would.
     * Reset by mcr_arm_reset and mcr_arm_map. *_span is length - 3 (0 when
     * the region is shorter than 4 bytes): an offset below it fits any access
     * of 1 to 4 bytes, so the interpreter's hit test is one compare. */
    u32 rd_lo, rd_len, rd_span;
    const u8 *rd_host;
    u32 wr_lo, wr_len, wr_span;
    u8 *wr_host;
    u32 code_lo, code_len, code_span;
    const u8 *code_host;
    /* The two regions most recently found by a table scan, tried first on a
     * miss (code that alternates between, say, stack and heap). Hints only:
     * each is checked like any table entry. */
    u8 hint0, hint1;
    /* Null page (off unless the host sets null_page_size): a guest LOAD from
     * [0, null_page_size) that no region holds reads 0 instead of stopping.
     * Stores there still stop, and host reads (mcr_arm_region_of,
     * read_bytes) still refuse address 0. Kept apart from the regions so the
     * fast paths never see it; each such load is counted, with the first one's
     * address and pc, so a hidden bug stays visible. */
    u32 null_page_size;
    u32 null_reads;
    u32 null_first_addr;
    u32 null_first_pc;
};

void mcr_arm_reset(mcr_arm *cpu);
mcr_arm_status mcr_arm_map(mcr_arm *cpu, u32 base, u32 size, u8 *bytes,
                           int writable, int executable);
const u8 *mcr_arm_region_of(const mcr_arm *cpu, u32 addr, u32 size);
/* Same, but only a writable region, and a pointer the host may write through. */
u8 *mcr_arm_region_rw(mcr_arm *cpu, u32 addr, u32 size);

/* Byte/size access through the region table. Return 1 on success. */
int mcr_arm_read_bytes(const mcr_arm *cpu, u32 addr, void *dst, u32 size);
int mcr_arm_write_bytes(mcr_arm *cpu, u32 addr, const void *src, u32 size);
int mcr_arm_read_u32(const mcr_arm *cpu, u32 addr, u32 *out);
int mcr_arm_write_u32(mcr_arm *cpu, u32 addr, u32 value);
int mcr_arm_read_cstr(const mcr_arm *cpu, u32 addr, char *out, u32 cap);

/* Runs until the idle address is reached, the budget ends, or a fault stops it.
 * `idle` is the address the harness puts in LR; stepping onto it is a clean
 * stop (the app returned). */
mcr_arm_status mcr_arm_run(mcr_arm *cpu, u32 max_insns, u32 idle);

const char *mcr_arm_status_name(int status);

#endif /* MCR_ARM_H */
