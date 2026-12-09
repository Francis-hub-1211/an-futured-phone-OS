/* MasstelOS - MCRDiagnostics.
 *
 * One snapshot, one text report. The report is written with a fixed set of
 * counters into a caller buffer - no printf, no allocation - so it works on the
 * phone (where it goes to the log ring or the debugger) and in host tests,
 * where the same text is checked for expected values.
 *
 * The point of the report is honesty: it prints WHY a device or an API is not
 * usable, not just that it is not.
 */
#ifndef MCR_DIAG_H
#define MCR_DIAG_H

#include "mcr.h"
#include "mcr_app.h"

typedef struct {
    /* memory */
    u32 mem_used;
    u32 mem_peak;
    u32 mem_cap;
    u32 mem_allocs;
    u32 mem_fails;
    u16 pool_live;
    u16 pool_peak;
    u8 low_memory;
    /* graphics */
    u32 gfx_layers;
    u32 gfx_pixels;
    u32 gfx_flush_calls;
    u32 gfx_pixels_flushed;
    /* input, time, files, resources */
    u32 keys_delivered;
    u32 keys_dropped;
    u32 timers_fired;
    u32 fs_opens;
    u32 fs_errors;
    u32 res_bytes;
    u32 res_cache_hits;
    u32 res_cache_misses;
    /* api */
    u16 api_implemented;
    u16 api_total;
    u32 api_calls;
    /* apps */
    u8 apps_loaded;
    u8 app_state;
    char app_name[MCR_APP_NAME_MAX];
    const char *app_refusal;
    const char *app_backend;
    u32 app_restarts;
    u32 app_crashes;
    /* profile */
    const char *profile_name;
} mcr_diag_snapshot;

void mcr_diag_snapshot_get(const mcr_runtime *rt, mcr_diag_snapshot *out);

/* Writes "key=value" lines, NUL-terminated, never more than cap bytes.
 * Returns the length written (excluding the NUL), or 0 on a bad argument. */
u32 mcr_diag_report(const mcr_runtime *rt, char *buf, u32 cap);

/* Machine-readable one-line status per API entry, useful in a test assert.
 * Returns the number of lines written. */
u16 mcr_diag_api_lines(char *buf, u32 cap);

#endif /* MCR_DIAG_H */
