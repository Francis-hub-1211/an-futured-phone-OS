/* MasstelOS - MCR MemoryManager.
 *
 * Two allocators, both with a known lifetime, no fragmentation growth:
 *
 *   arena  - bump pointer over one caller-provided buffer. No free. Reset when
 *            an app closes, so open/close 1000 times leaves the same footprint.
 *   pool   - fixed slots of pool_slot_bytes. get/put, O(n) bitmap scan over at
 *            most pool_slots entries, no free list to corrupt.
 *
 * There is deliberately no general-purpose malloc: a feature phone with 48 MB
 * and no MMU cannot afford a heap that fragments between app launches.
 *
 * Ownership rule (also in docs/mcr/MCR_ARCHITECTURE.md):
 *   - whoever calls an alloc owns the bytes until arena reset or pool put,
 *   - the AppManager owns the arena: it resets it after the app's close hook,
 *   - layers, resources and file handles are pool slots, so a stuck app can be
 *     killed and its slots returned without touching the arena.
 */
#ifndef MCR_MEM_H
#define MCR_MEM_H

#include "mcr.h"

typedef enum {
    MCR_TAG_NONE = 0,
    MCR_TAG_APP,
    MCR_TAG_GFX,
    MCR_TAG_RES,
    MCR_TAG_FS,
    MCR_TAG_API,
    MCR_TAG_COUNT
} mcr_tag;

typedef struct {
    u32 used;                     /* bytes live now                        */
    u32 peak;                     /* highest used seen                     */
    u32 cap;                      /* cap reported by the profile           */
    u32 allocs;
    u32 frees;
    u32 failures;                 /* alloc/get that returned null          */
    u32 by_tag[MCR_TAG_COUNT];    /* live bytes per module                 */
    u16 pool_live;
    u16 pool_peak;
} mcr_mem_stats;

typedef struct {
    u8 *arena;
    u32 arena_size;
    u32 arena_used;
    u8 *pool;
    u32 slot_size;
    u16 slot_count;
    u32 slot_bitmap[(64 + 31) / 32]; /* 64 slots max, one bit each       */
    u32 cap;
    mcr_mem_stats stats;
    const mcr_profile *profile;
    u8 ready;
} mcr_mem;

/* backing must stay alive for the life of the runtime (static buffer or the
 * platform heap). bytes is split by the profile: arena first, then slots. */
mcr_status mcr_mem_init(mcr_mem *mem, const mcr_profile *prof, void *backing, u32 bytes);
void mcr_mem_shutdown(mcr_mem *mem);

/* 8-byte aligned bump allocation. Returns null when the arena, the app cap or
 * the profile cap would be exceeded - never a partial allocation. */
void *mcr_mem_alloc(mcr_mem *mem, mcr_tag tag, u32 bytes);
u32 mcr_mem_used(const mcr_mem *mem);

/* Fixed slot. put() with a pointer we did not hand out is refused. */
void *mcr_mem_pool_get(mcr_mem *mem, mcr_tag tag);
mcr_status mcr_mem_pool_put(mcr_mem *mem, mcr_tag tag, void *slot);

/* Low Memory Mode: true when used >= 80% of cap. Callers (graphics cache,
 * resource cache) drop optional buffers when this is true. */
int mcr_mem_low(const mcr_mem *mem);

/* Drops the whole arena. Returns the bytes released. */
u32 mcr_mem_arena_reset(mcr_mem *mem);

/* Leak detector: 0 when nothing is live. Fills stats when stats != null. */
int mcr_mem_check_leaks(const mcr_mem *mem, mcr_mem_stats *stats);
const mcr_mem_stats *mcr_mem_stats_get(const mcr_mem *mem);

#endif /* MCR_MEM_H */
