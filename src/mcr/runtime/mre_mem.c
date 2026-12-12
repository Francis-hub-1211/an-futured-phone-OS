/* MasstelOS - MRE memory manager (guest heap).
 *
 * The guest calls vm_calloc/vm_realloc. We answer with a bump allocator inside
 * the guest heap region: no free list, no malloc, no libc. vm_free does
 * nothing (the whole heap goes back in one step when the app closes), which is
 * what the host harness does too and what a short-lived MRE app can tolerate.
 *
 * Alignment is 8 bytes: the ARM AAPCS requires it for 64-bit values, and the
 * guest builds its structures with that assumption.
 */
#include "mre_internal.h"

void mre_mem_reset(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->mem.base = MRE_HEAP_BASE;
    rt->mem.limit = MRE_HEAP_BASE + MRE_HEAP_SZ;
    rt->mem.ptr = MRE_HEAP_BASE;
    rt->mem.allocations = 0;
    rt->mem.failures = 0;
}

u32 mre_mem_alloc(mre_runtime *rt, u32 bytes)
{
    u32 p;

    if (rt == MOS_NULL) {
        return 0;
    }
    bytes = (bytes + 7u) & ~7u;
    if (bytes == 0 || bytes > MRE_HEAP_SZ ||
        rt->mem.ptr - MRE_HEAP_BASE > MRE_HEAP_SZ - bytes) {
        rt->mem.failures++;
        return 0;
    }
    p = rt->mem.ptr;
    rt->mem.ptr += bytes;
    rt->mem.allocations++;
    /* The guest may read a fresh block before it writes it, so hand out zeros. */
    {
        u8 zero[64];
        u32 off = 0;
        u32 i;
        for (i = 0; i < sizeof(zero); i++) {
            zero[i] = 0;
        }
        while (off < bytes) {
            u32 chunk = bytes - off;
            if (chunk > (u32)sizeof(zero)) {
                chunk = (u32)sizeof(zero);
            }
            mcr_arm_write_bytes(&rt->cpu, p + off, zero, chunk);
            off += chunk;
        }
    }
    return p;
}
