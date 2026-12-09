/* MasstelOS - MCR ExecutionBackend.
 *
 * A backend is the answer to "what executes these bytes". The evidence says
 * there are at least three different answers in the wild:
 *
 *   ELF32 ET_DYN + .vm_res + vm_entry   -> MRE app (this is what VXPParser
 *                                          accepts; ARM or Thumb code, calls
 *                                          vm_* in the MRE kernel)
 *   zlib-packed container with VDE10 tag -> a different model (the Tank City
 *                                          sample: 41 resource entries, PNG,
 *                                          QVM/MIDP class names)
 *   unknown bytes                        -> nothing to run
 *
 * MCR v0.1 ships the backend INTERFACE and two honest entries: a test-only
 * backend so the lifecycle can be exercised, and a refused backend that records
 * why the real thing cannot run yet. It does not pretend a MediaTek binary runs
 * on a Unisoc UMS9117: executing it needs an ARM interpreter plus a compatible
 * MRE kernel implementation, and neither exists in this tree.
 */
#ifndef MCR_BACKEND_H
#define MCR_BACKEND_H

#include "mcr.h"
#include "mcr_vxp.h"

typedef struct {
    const char *name;
    const char *why;          /* static reason string, never allocated */
    /* 1 when this backend could run the parsed file. why gets the reason when
     * it returns 0. Never guesses: a missing entry point is a "no". */
    int (*can_run)(const mcr_meta *meta, const char **why);
    /* ctx is the app slot, opaque here. */
    mcr_status (*start)(void *ctx, const mcr_meta *meta);
    mcr_status (*tick)(void *ctx);
    mcr_status (*stop)(void *ctx);
    u8 status;                /* mcr_api_status-like value, see mcr_backend.c */
} mcr_backend;

typedef struct {
    const mcr_backend *items[MCR_MAX_BACKENDS];
    u16 count;
    u8 allow_test_backend;
    u32 starts;
    u32 refusals;
} mcr_backend_registry;

mcr_status mcr_backend_registry_init(mcr_backend_registry *reg);
/* Adds a backend. The test backend is only added when allow_test != 0, so a
 * release build cannot silently "run" an app. */
mcr_status mcr_backend_register(mcr_backend_registry *reg, const mcr_backend *b);
mcr_status mcr_backend_allow_test(mcr_backend_registry *reg, int allow);

/* Fills the three built-in descriptors (not registered yet). */
void mcr_backend_builtins(mcr_backend *elf_arm, mcr_backend *test, mcr_backend *none);

/* Picks the first backend that can run the file. reason receives the reason of
 * the last refusal, which is what the diagnostics report shows. */
const mcr_backend *mcr_backend_pick(mcr_backend_registry *reg, const mcr_meta *meta,
                                    const char **reason);

#endif /* MCR_BACKEND_H */
