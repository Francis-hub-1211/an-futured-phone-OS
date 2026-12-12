/* MasstelOS - MRE Runtime internal interfaces.
 *
 * Only the mre_*.c files of src/mcr/runtime/ include this. A caller of the
 * runtime uses mre_runtime.h and nothing else.
 */
#ifndef MRE_INTERNAL_H
#define MRE_INTERNAL_H

#include "mre_runtime.h"

/* mre_loader.c: container -> guest regions, entry registers, context block. */
mcr_status mre_loader_setup(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes);
void mre_loader_release(mre_runtime *rt);

/* mre_mem.c: bump allocator inside the guest heap region. 0 means no room. */
u32 mre_mem_alloc(mre_runtime *rt, u32 bytes);
void mre_mem_reset(mre_runtime *rt);

/* mre_gfx.c: drawing into the runtime's own screen buffer. */
void mre_gfx_reset(mre_runtime *rt);
void mre_gfx_set_color(mre_runtime *rt, const u8 *raw8);
void mre_gfx_set_clip(mre_runtime *rt, int x, int y, int w, int h);
void mre_gfx_fill_rect(mre_runtime *rt, int x, int y, int w, int h);
void mre_gfx_rect(mre_runtime *rt, int x, int y, int w, int h);

/* mre_res.c: loads one named resource into guest memory. 0 when absent. */
u32 mre_res_load(mre_runtime *rt, u32 name_addr, u32 size_addr);

/* mre_event.c: records one callback registration, returns the callback value. */
void mre_event_register(mre_runtime *rt, const char *name, u32 cb);
void mre_event_reset(mre_runtime *rt);

/* mre_timer.c: records one timer, returns the id the guest sees. */
u32 mre_timer_create(mre_runtime *rt, u32 interval_ms, u32 cb);
void mre_timer_reset(mre_runtime *rt);

/* mre_input.c: key queue for the guest (queued only, never delivered yet). */
void mre_input_reset(mre_runtime *rt);
void mre_input_push(mre_runtime *rt, int key);
u32 mre_input_pending(const mre_runtime *rt);
int mre_input_pop(mre_runtime *rt);

/* mre_api.c: name -> trampoline address; dispatch of `svc 0x800000|index`. */
u32 mre_api_resolve(mre_runtime *rt, const char *name);
u32 mre_api_dispatch(mre_runtime *rt, u16 index);
void mre_api_reset(mre_runtime *rt);

/* mre_lifecycle.c: state transitions with a reason string. */
void mre_lifecycle_set(mre_runtime *rt, mre_state state, const char *reason);

/* Small helpers shared by the modules above. */
u32 mre_rd32(const u8 *p);
void mre_wr32(u8 *p, u32 v);
int mre_streq(const char *a, const char *b);
int mre_strprefix(const char *s, const char *prefix);

#endif /* MRE_INTERNAL_H */
