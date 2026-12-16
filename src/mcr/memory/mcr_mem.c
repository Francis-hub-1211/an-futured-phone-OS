/* MasstelOS - MCR MemoryManager: bump arena + fixed slot pool.
 *
 * No libc, no malloc, no free list. Every operation is O(1) except the pool
 * scan, which is at most 64 bits wide (one u32 word test per 32 slots).
 */
#include "mcr_mem.h"

static u32 align8(u32 v)
{
    return (v + 7u) & ~7u;
}

static void zero_slots(mcr_mem *mem)
{
    int i;
    for (i = 0; i < (int)((mem->slot_count + 31u) / 32u); i++) {
        mem->slot_bitmap[i] = 0;
    }
}

mcr_status mcr_mem_init(mcr_mem *mem, const mcr_profile *prof, void *backing, u32 bytes)
{
    u32 arena;

    if (mem == MOS_NULL || prof == MOS_NULL || backing == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (prof->pool_slots == 0 || prof->pool_slots > 64 || prof->pool_slot_bytes == 0) {
        return MCR_ERR_ARG;
    }

    arena = align8(prof->arena_bytes);
    /* The pool comes after the arena in the same block, so one buffer is
     * enough: the platform hands MCR one chunk and nothing else. */
    if (arena + (u32)prof->pool_slots * prof->pool_slot_bytes > bytes) {
        return MCR_ERR_NO_MEM;
    }

    mem->arena = (u8 *)backing;
    mem->arena_size = arena;
    mem->arena_used = 0;
    mem->pool = mem->arena + arena;
    mem->slot_size = prof->pool_slot_bytes;
    mem->slot_count = prof->pool_slots;
    mem->cap = bytes;
    mem->profile = prof;
    zero_slots(mem);

    mem->stats.used = 0;
    mem->stats.peak = 0;
    mem->stats.cap = prof->app_ram_cap;
    mem->stats.allocs = 0;
    mem->stats.frees = 0;
    mem->stats.failures = 0;
    mem->stats.pool_live = 0;
    mem->stats.pool_peak = 0;
    {
        int i;
        for (i = 0; i < MCR_TAG_COUNT; i++) {
            mem->stats.by_tag[i] = 0;
        }
    }
    mem->ready = 1;
    return MCR_OK;
}

void mcr_mem_shutdown(mcr_mem *mem)
{
    if (mem == MOS_NULL) {
        return;
    }
    mem->ready = 0;
    mem->arena = MOS_NULL;
    mem->pool = MOS_NULL;
    mem->arena_used = 0;
    mem->arena_size = 0;
    mem->slot_count = 0;
    mem->slot_size = 0;
}

static void note_used(mcr_mem *mem)
{
    if (mem->stats.used > mem->stats.peak) {
        mem->stats.peak = mem->stats.used;
    }
}

void *mcr_mem_alloc(mcr_mem *mem, mcr_tag tag, u32 bytes)
{
    u32 need, at;

    if (mem == MOS_NULL || !mem->ready || bytes == 0) {
        return MOS_NULL;
    }
    if (tag < 0 || tag >= MCR_TAG_COUNT) {
        tag = MCR_TAG_NONE;
    }
    need = align8(bytes);

    /* Refuse before touching the arena: an oversize request must not leave the
     * bump pointer half moved. */
    if (need > mem->arena_size - mem->arena_used) {
        mem->stats.failures++;
        return MOS_NULL;
    }
    if (mem->stats.used + need > mem->stats.cap) {
        mem->stats.failures++;
        return MOS_NULL;
    }

    at = mem->arena_used;
    mem->arena_used += need;
    mem->stats.used += need;
    mem->stats.by_tag[tag] += need;
    mem->stats.allocs++;
    note_used(mem);
    return mem->arena + at;
}

u32 mcr_mem_used(const mcr_mem *mem)
{
    return mem == MOS_NULL ? 0 : mem->stats.used;
}

void *mcr_mem_pool_get(mcr_mem *mem, mcr_tag tag)
{
    u16 i;

    if (mem == MOS_NULL || !mem->ready || mem->pool == MOS_NULL) {
        return MOS_NULL;
    }
    (void)tag;   /* slots are counted by pool_live, not by_tag (see pool_put) */
    for (i = 0; i < mem->slot_count; i++) {
        u32 word = (u32)(i >> 5);
        u32 bit = 1u << (i & 31u);
        if ((mem->slot_bitmap[word] & bit) == 0) {
            mem->slot_bitmap[word] |= bit;
            mem->stats.pool_live++;
            if (mem->stats.pool_live > mem->stats.pool_peak) {
                mem->stats.pool_peak = mem->stats.pool_live;
            }
            mem->stats.used += mem->slot_size;
            mem->stats.allocs++;
            if (mem->stats.used > mem->stats.cap) {
                /* Should not happen: pool is outside the arena cap. Undo. */
                mem->slot_bitmap[word] &= ~bit;
                mem->stats.pool_live--;
                mem->stats.used -= mem->slot_size;
                mem->stats.failures++;
                return MOS_NULL;
            }
            note_used(mem);
            return mem->pool + (u32)i * mem->slot_size;
        }
    }
    mem->stats.failures++;
    return MOS_NULL;
}

mcr_status mcr_mem_pool_put(mcr_mem *mem, mcr_tag tag, void *slot)
{
    u32 idx;

    if (mem == MOS_NULL || !mem->ready || slot == MOS_NULL || mem->slot_size == 0) {
        return MCR_ERR_ARG;
    }
    if ((u8 *)slot < mem->pool) {
        return MCR_ERR_RANGE;
    }
    idx = (u32)((u8 *)slot - mem->pool) / mem->slot_size;
    if ((u8 *)slot >= mem->pool + (u32)mem->slot_count * mem->slot_size) {
        return MCR_ERR_RANGE;
    }
    if ((mem->slot_bitmap[idx >> 5] & (1u << (idx & 31u))) == 0) {
        return MCR_ERR_RANGE;   /* not ours, or already returned */
    }
    (void)tag;   /* by_tag counts arena bytes; slots are counted by pool_live */
    mem->slot_bitmap[idx >> 5] &= ~(1u << (idx & 31u));
    mem->stats.pool_live--;
    mem->stats.used -= mem->slot_size;
    mem->stats.frees++;
    return MCR_OK;
}

int mcr_mem_low(const mcr_mem *mem)
{
    u32 cap;
    if (mem == MOS_NULL || mem->stats.cap == 0) {
        return 0;
    }
    cap = mem->stats.cap;
    /* used  >= cap * 4/5  without a 64-bit multiply. */
    return mem->stats.used >= cap - cap / 5u;
}

u32 mcr_mem_arena_reset(mcr_mem *mem)
{
    u32 released;
    int i;

    (void)0;

    if (mem == MOS_NULL || !mem->ready) {
        return 0;
    }
    released = mem->arena_used;
    mem->arena_used = 0;
    mem->stats.used -= released;
    for (i = 0; i < MCR_TAG_COUNT; i++) {
        mem->stats.by_tag[i] = 0;   /* by_tag counts arena bytes only */
    }
    return released;
}

int mcr_mem_check_leaks(const mcr_mem *mem, mcr_mem_stats *stats)
{
    if (mem == MOS_NULL) {
        return 0;
    }
    if (stats != MOS_NULL) {
        *stats = mem->stats;
    }
    /* Live bytes means somebody did not give a slot back. The arena alone is
     * not a leak: it is reset on close by design. */
    return mem->stats.pool_live != 0 ? 1 : 0;
}

const mcr_mem_stats *mcr_mem_stats_get(const mcr_mem *mem)
{
    return mem == MOS_NULL ? MOS_NULL : &mem->stats;
}
