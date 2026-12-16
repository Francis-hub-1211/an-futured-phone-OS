/* Francis's OS - MRE memory manager (guest heap).
 *
 * vm_malloc / vm_calloc / vm_realloc / vm_free are answered from the guest
 * heap region. The block list lives host-side (mre_mem_state), so a guest that
 * writes past its block cannot corrupt the allocator's bookkeeping.
 *
 * First fit, blocks tile the heap in address order, freed neighbours merge.
 * Alignment is 8 bytes (AAPCS 64-bit values). Fresh blocks are zeroed: the
 * guest may read a block before it writes it, and the earlier bump allocator
 * did the same, so apps that worked keep working.
 *
 * vm_realloc copies min(old, new) bytes, the C library meaning of realloc.
 */
#include "mre_internal.h"

#define USED(b)   (((b)->size_used & 1u) != 0)
#define SIZE(b)   ((b)->size_used & ~7u)
#define SET(b, size, used) ((b)->size_used = (size) | ((used) ? 1u : 0u))

void mre_mem_reset(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    if (rt->heap_size == 0) {
        rt->heap_size = MRE_HEAP_SZ;    /* a runtime that was never opened */
    }
    rt->mem.base = MRE_HEAP_BASE;
    rt->mem.limit = MRE_HEAP_BASE + rt->heap_size;
    rt->mem.ptr = MRE_HEAP_BASE;
    rt->mem.allocations = 0;
    rt->mem.failures = 0;
    rt->mem.in_use = 0;
    rt->mem.peak = 0;
    rt->mem.count = 1;
    rt->mem.blocks[0].addr = MRE_HEAP_BASE;
    SET(&rt->mem.blocks[0], rt->heap_size & ~7u, 0);
}

static void zero_guest(mre_runtime *rt, u32 p, u32 bytes)
{
    u8 *host = mcr_arm_region_rw(&rt->cpu, p, bytes);
    u32 i;
    if (host == MOS_NULL) {
        return;
    }
    for (i = 0; i < bytes; i++) {
        host[i] = 0;
    }
}

static int find_block(const mre_runtime *rt, u32 addr)
{
    u32 lo = 0, hi = rt->mem.count;
    while (lo < hi) {
        const u32 mid = (lo + hi) / 2u;
        const u32 a = rt->mem.blocks[mid].addr;
        if (a == addr) {
            return (int)mid;
        }
        if (a < addr) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return -1;
}

u32 mre_mem_alloc(mre_runtime *rt, u32 bytes)
{
    u32 i;
    if (rt == MOS_NULL) {
        return 0;
    }
    bytes = (bytes + 7u) & ~7u;
    if (bytes == 0 || bytes > rt->heap_size) {
        rt->mem.failures++;
        return 0;
    }
    for (i = 0; i < rt->mem.count; i++) {
        mre_mem_block *b = &rt->mem.blocks[i];
        const u32 size = SIZE(b);
        if (USED(b) || size < bytes) {
            continue;
        }
        if (size > bytes) {
            u32 j;
            if (rt->mem.count >= MRE_MEM_BLOCKS) {
                continue;           /* table full: only an exact fit works */
            }
            for (j = rt->mem.count; j > i + 1u; j--) {
                rt->mem.blocks[j] = rt->mem.blocks[j - 1u];
            }
            rt->mem.blocks[i + 1u].addr = b->addr + bytes;
            SET(&rt->mem.blocks[i + 1u], size - bytes, 0);
            rt->mem.count++;
        }
        SET(b, bytes, 1);
        rt->mem.allocations++;
        rt->mem.in_use += bytes;
        if (rt->mem.in_use > rt->mem.peak) {
            rt->mem.peak = rt->mem.in_use;
        }
        if (b->addr + bytes > rt->mem.ptr) {
            rt->mem.ptr = b->addr + bytes;
        }
        zero_guest(rt, b->addr, bytes);
        return b->addr;
    }
    rt->mem.failures++;
    return 0;
}

static void merge_at(mre_runtime *rt, u32 i)
{
    /* merge block i with i+1 when both are free */
    u32 j;
    mre_mem_block *a = &rt->mem.blocks[i];
    if (i + 1u >= rt->mem.count || USED(a) || USED(&rt->mem.blocks[i + 1u])) {
        return;
    }
    SET(a, SIZE(a) + SIZE(&rt->mem.blocks[i + 1u]), 0);
    for (j = i + 1u; j + 1u < rt->mem.count; j++) {
        rt->mem.blocks[j] = rt->mem.blocks[j + 1u];
    }
    rt->mem.count--;
}

void mre_mem_free(mre_runtime *rt, u32 addr)
{
    int i;
    mre_mem_block *b;
    if (rt == MOS_NULL || addr == 0) {
        return;
    }
    i = find_block(rt, addr);
    if (i < 0 || !USED(&rt->mem.blocks[i])) {
        return;                     /* not ours, or already free: ignore */
    }
    b = &rt->mem.blocks[i];
    rt->mem.in_use -= SIZE(b);
    SET(b, SIZE(b), 0);
    merge_at(rt, (u32)i);
    if (i > 0) {
        merge_at(rt, (u32)i - 1u);
    }
}

u32 mre_mem_size(const mre_runtime *rt, u32 addr)
{
    const int i = find_block(rt, addr);
    return (i >= 0 && USED(&rt->mem.blocks[i])) ? SIZE(&rt->mem.blocks[i]) : 0u;
}

u32 mre_mem_realloc(mre_runtime *rt, u32 addr, u32 bytes)
{
    u32 old;
    u32 p;
    if (addr == 0) {
        return mre_mem_alloc(rt, bytes);
    }
    if (bytes == 0) {
        mre_mem_free(rt, addr);
        return 0;
    }
    old = mre_mem_size(rt, addr);
    if (old >= bytes && old != 0) {
        return addr;
    }
    p = mre_mem_alloc(rt, bytes);
    if (p == 0) {
        return 0;
    }
    if (old != 0) {
        const u8 *src = mcr_arm_region_of(&rt->cpu, addr, old);
        u8 *dst = mcr_arm_region_rw(&rt->cpu, p, old);
        u32 k;
        if (src != MOS_NULL && dst != MOS_NULL) {
            for (k = 0; k < old; k++) {
                dst[k] = src[k];
            }
        }
        mre_mem_free(rt, addr);
    }
    return p;
}

u32 mre_mem_free_bytes(const mre_runtime *rt)
{
    return rt->heap_size - rt->mem.in_use;
}
