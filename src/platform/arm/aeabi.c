/* Francis's OS - the ARM run-time helpers the compiler calls (ARM EABI,
 * "Run-time ABI for the ARM Architecture"), for the freestanding payload,
 * which links no libgcc / compiler-rt. Struct copies call __aeabi_memcpy4,
 * zeroing calls __aeabi_memclr8, 64-bit division calls __aeabi_uldivmod.
 * 32-bit division is done by the Cortex-A7's own UDIV/SDIV.
 *
 * The 64-bit division is mos_udivmod64 (plain C, also built and tested on
 * the host, see tests/test_main.c); the two assembly stubs only move its
 * results into the registers the ABI wants: quotient in r0:r1, remainder in
 * r2:r3.
 */
#include "mos_types.h"

/* exact 64-bit types under local names (mos_types.h has its own dw_u) */
typedef unsigned long long dw_u;
typedef long long dw_s;

/* n / d and n % d by shift and subtract; d == 0 gives 0 and 0 (the ABI's
 * __aeabi_ldiv0 hook would trap; nothing here divides by zero on purpose). */
dw_u mos_udivmod64(dw_u n, dw_u d, dw_u *rem)
{
    if (d == 0) {
        *rem = 0;
        return 0;
    }
    dw_u q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | (n >> i & 1u);
        if (r >= d) {
            r -= d;
            q |= (dw_u)1 << i;
        }
    }
    *rem = r;
    return q;
}

/* Truncating division, remainder with the sign of n (as C). */
dw_s mos_divmod64(dw_s n, dw_s d, dw_s *rem)
{
    const int nneg = n < 0, dneg = d < 0;
    const dw_u un = nneg ? (dw_u)0 - (dw_u)n : (dw_u)n;
    const dw_u ud = dneg ? (dw_u)0 - (dw_u)d : (dw_u)d;
    dw_u ur;
    const dw_u uq = mos_udivmod64(un, ud, &ur);
    *rem = nneg ? (dw_s)((dw_u)0 - ur) : (dw_s)ur;
    return nneg != dneg ? (dw_s)((dw_u)0 - uq) : (dw_s)uq;
}

#if defined(__arm__)

/* r0:r1 = n, r2:r3 = d -> r0:r1 = quotient, r2:r3 = remainder. */
__asm__(".text\n"
        ".arm\n"
        ".global __aeabi_uldivmod\n"
        ".type __aeabi_uldivmod, %function\n"
        "__aeabi_uldivmod:\n"
        "    push {r11, lr}\n"
        "    sub sp, sp, #16\n"         /* [sp+8] remainder, [sp] its address */
        "    add r12, sp, #8\n"
        "    str r12, [sp]\n"
        "    bl mos_udivmod64\n"
        "    ldr r2, [sp, #8]\n"
        "    ldr r3, [sp, #12]\n"
        "    add sp, sp, #16\n"
        "    pop {r11, pc}\n"
        ".global __aeabi_ldivmod\n"
        ".type __aeabi_ldivmod, %function\n"
        "__aeabi_ldivmod:\n"
        "    push {r11, lr}\n"
        "    sub sp, sp, #16\n"
        "    add r12, sp, #8\n"
        "    str r12, [sp]\n"
        "    bl mos_divmod64\n"
        "    ldr r2, [sp, #8]\n"
        "    ldr r3, [sp, #12]\n"
        "    add sp, sp, #16\n"
        "    pop {r11, pc}\n");

/* Copies and fills. Plain loops: the payload is built with -fno-builtin, so
 * the compiler does not turn them back into calls to themselves. */
void __aeabi_memcpy(void *dst, const void *src, size_t n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0) {
        while (n >= 4) {
            *(u32 *)(void *)d = *(const u32 *)(const void *)s;
            d += 4;
            s += 4;
            n -= 4;
        }
    }
    while (n--) {
        *d++ = *s++;
    }
}

void __aeabi_memcpy4(void *dst, const void *src, size_t n)
{
    __aeabi_memcpy(dst, src, n);
}

void __aeabi_memcpy8(void *dst, const void *src, size_t n)
{
    __aeabi_memcpy(dst, src, n);
}

void __aeabi_memmove(void *dst, const void *src, size_t n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d <= s || d >= s + n) {
        __aeabi_memcpy(dst, src, n);
        return;
    }
    while (n--) {
        d[n] = s[n];
    }
}

void __aeabi_memmove4(void *dst, const void *src, size_t n)
{
    __aeabi_memmove(dst, src, n);
}

void __aeabi_memmove8(void *dst, const void *src, size_t n)
{
    __aeabi_memmove(dst, src, n);
}

/* Note the order: (dest, n, c). */
void __aeabi_memset(void *dst, size_t n, int c)
{
    u8 *d = (u8 *)dst;
    while (n--) {
        *d++ = (u8)c;
    }
}

void __aeabi_memset4(void *dst, size_t n, int c)
{
    __aeabi_memset(dst, n, c);
}

void __aeabi_memset8(void *dst, size_t n, int c)
{
    __aeabi_memset(dst, n, c);
}

void __aeabi_memclr(void *dst, size_t n)
{
    __aeabi_memset(dst, n, 0);
}

void __aeabi_memclr4(void *dst, size_t n)
{
    __aeabi_memset(dst, n, 0);
}

void __aeabi_memclr8(void *dst, size_t n)
{
    __aeabi_memset(dst, n, 0);
}

#endif /* __arm__ */
