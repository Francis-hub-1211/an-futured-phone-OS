/* MasstelOS - MCR (MasstelOS Compatibility Runtime) master header.
 *
 * MCR runs MediaTek MRE/VXP applications. It is NOT a J2ME VM and it is NOT a
 * second HAL: every hardware effect goes through mos_plat (mos_platform.h) or
 * through a bridge owned by MCR that itself uses mos_plat.
 *
 * Design rules taken from the project rules in AGENTS.md / HANDOFF.md:
 *   - no register address, pin number or bus number in MCR,
 *   - nothing is AVAILABLE until a driver ran and passed a self test,
 *   - a VXP file is data, never trusted: every offset is range checked,
 *   - no malloc in the main loop: an arena plus a fixed pool, both sized by the
 *     active profile, freed as one block when the app closes.
 *
 * What MCR does NOT claim: that a MediaTek VXP binary executes on a Unisoc
 * UMS9117. The file format is documented and parsed; the code inside it is
 * ARM code built for MRE's runtime and its API. See docs/mcr/
 * MCR_ARCHITECTURE.md section "execution backends" for the evidence.
 */
#ifndef MCR_H
#define MCR_H

#include "mos_types.h"

#define MCR_VERSION_MAJOR 0
#define MCR_VERSION_MINOR 1
#define MCR_VERSION_PATCH 0

/* Hard ceilings. They are policy, not guesses about the phone: they exist so a
 * corrupt file can never make MCR walk off a buffer. */
#define MCR_MAX_VXP_BYTES   (8u * 1024u * 1024u)
#define MCR_MAX_RES         256
#define MCR_RES_NAME_MAX    32
#define MCR_MAX_LAYERS      4
#define MCR_MAX_TIMERS      8
#define MCR_MAX_APPS        4
#define MCR_MAX_FILES       4
#define MCR_MAX_BACKENDS    4
#define MCR_MAX_API         64

typedef enum {
    MCR_OK = 0,
    MCR_ERR_ARG,          /* null/zero argument the caller must fix        */
    MCR_ERR_NO_MEM,       /* arena or pool exhausted, or app cap reached   */
    MCR_ERR_IO,           /* file ops said no                               */
    MCR_ERR_FORMAT,       /* not a VXP / bad ELF or resource table          */
    MCR_ERR_RANGE,        /* an offset or size leaves the file              */
    MCR_ERR_STATE,        /* call is not legal in the current state         */
    MCR_ERR_UNSUPPORTED,  /* format recognised, no backend can run it       */
    MCR_ERR_BUSY,         /* a slot is already taken                        */
    MCR_ERR_LIMIT,        /* a compile-time ceiling was hit                 */
    MCR_ERR_LEAK,         /* close found live allocations                   */
    MCR_ERR_CRASH         /* the app aborted; the runtime survived          */
} mcr_status;

const char *mcr_status_text(mcr_status st);

/* How the bytes in the file are classified. Only ELF_VXP is parsed in v0.1. */
typedef enum {
    MCR_FMT_UNKNOWN = 0,  /* no evidence yet                                 */
    MCR_FMT_ELF_VXP,      /* ELF32 LE, ET_DYN, has .vm_res -> MRE app        */
    MCR_FMT_ELF_OTHER,    /* ELF32 but not shaped like an MRE app            */
    MCR_FMT_RAW_UNKNOWN   /* not ELF (e.g. packed container): not executed   */
} mcr_format;

/* Instruction state of the entry point. MRE toolchains emit both. */
typedef enum {
    MCR_ARCH_UNKNOWN = 0,
    MCR_ARCH_ARM,
    MCR_ARCH_THUMB
} mcr_arch;

/* A profile is a set of policies, not a renamed macro. Every field is read by
 * at least one module: see docs/mcr/MCR_MEMORY_BUDGET.md for the numbers and
 * how they were chosen. */
typedef struct {
    const char *name;
    u32 app_ram_cap;      /* most bytes one app may hold                 */
    u32 arena_bytes;      /* bump arena handed to MemoryManager          */
    u32 pool_slot_bytes;  /* size of one fixed slot                      */
    u16 pool_slots;       /* how many slots                              */
    u8  gfx_max_layers;   /* >= 1                                        */
    u32 gfx_pixel_budget; /* most pixels MCR may own across layers       */
    u16 res_chunk;        /* streaming read size for resources           */
    u8  allow_double_buffer;
    u8  cache_enabled;
    u8  log_level;        /* 0 quiet, 1 errors, 2 info, 3 debug          */
    u8  reserved;
} mcr_profile;

enum { MCR_PROFILE_48MB = 0, MCR_PROFILE_64MB, MCR_PROFILE_HOST, MCR_PROFILE_COUNT };

const mcr_profile *mcr_profile_get(int id);

/* Small helpers used by several modules; kept here so they are not duplicated. */
const char *mcr_format_name(mcr_format f);
const char *mcr_arch_name(mcr_arch a);

#endif /* MCR_H */
