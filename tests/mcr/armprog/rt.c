/* Run-time helpers the compiler calls on ARMv5TE (no hardware divide, and
 * Thumb-1 has no long multiply). Written plainly so a wrong instruction in
 * the interpreter shows up as a wrong answer, not as a crash in a libgcc we
 * do not have. Guest only. */
#include "prog_types.h"

u32 __aeabi_uidiv(u32 n, u32 d)
{
    u32 q = 0;
    int i;
    u32 r = 0;
    if (d == 0) {
        return 0;
    }
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) {
            r -= d;
            q |= 1u << i;
        }
    }
    return q;
}

s32 __aeabi_idiv(s32 n, s32 d)
{
    const int neg = (n < 0) != (d < 0);
    const u32 q = __aeabi_uidiv(n < 0 ? 0u - (u32)n : (u32)n, d < 0 ? 0u - (u32)d : (u32)d);
    return neg ? -(s32)q : (s32)q;
}

void *memcpy(void *dst, const void *src, u32 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n-- != 0) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int v, u32 n)
{
    u8 *d = (u8 *)dst;
    while (n-- != 0) {
        *d++ = (u8)v;
    }
    return dst;
}

/* 64-bit multiply, low 64 bits (Thumb-1 has no UMULL). Built from 16-bit
 * partial products so it does not call itself. */
static u64 umul32x32(u32 a, u32 b)
{
    const u32 al = a & 0xFFFFu;
    const u32 ah = a >> 16;
    const u32 bl = b & 0xFFFFu;
    const u32 bh = b >> 16;
    const u32 ll = al * bl;
    const u32 lh = al * bh;
    const u32 hl = ah * bl;
    const u32 hh = ah * bh;
    const u32 mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    const u32 lo = (ll & 0xFFFFu) | (mid << 16);
    const u32 hi = hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
    return ((u64)hi << 32) | lo;
}

u64 __aeabi_lmul(u64 a, u64 b)
{
    const u32 alo = (u32)a;
    const u32 ahi = (u32)(a >> 32);
    const u32 blo = (u32)b;
    const u32 bhi = (u32)(b >> 32);
    const u64 low = umul32x32(alo, blo);
    const u32 cross = alo * bhi + ahi * blo;
    return low + ((u64)cross << 32);
}

/* Thumb-1 has no CLZ; the compiler calls this for __builtin_clz. */
int __clzsi2(u32 x)
{
    int n = 0;
    if (x == 0) {
        return 32;
    }
    while ((x & 0x80000000u) == 0) {
        x <<= 1;
        n++;
    }
    return n;
}
