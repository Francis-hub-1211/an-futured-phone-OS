#include "mos_string.h"

/* Word access that may alias any type: memcpy/memset read and write memory
 * that was stored as u16 pixels or guest bytes, so the compiler must not use
 * type-based alias analysis across these accesses. */
typedef u32 __attribute__((may_alias)) mos_word;

/* Both pointers 4-byte aligned: copy 16 bytes per iteration as words. The ARM
 * payload is built soft-float with no NEON and -fno-builtin, so this loop is
 * all the copying it gets; a byte loop made every 150 KB frame copy 4x slower. */
void *mos_memcpy(void *dst, const void *src, size_t n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0) {
        mos_word *dw = (mos_word *)d;
        const mos_word *sw = (const mos_word *)s;
        while (n >= 16) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
            dw += 4;
            sw += 4;
            n -= 16;
        }
        while (n >= 4) {
            *dw++ = *sw++;
            n -= 4;
        }
        d = (u8 *)dw;
        s = (const u8 *)sw;
    }
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *mos_memset(void *dst, int value, size_t n)
{
    u8 *d = (u8 *)dst;
    /* Byte-fill up to a word boundary, then fill words. */
    while (n > 0 && ((uintptr_t)d & 3u) != 0) {
        *d++ = (u8)value;
        n--;
    }
    if (n >= 4) {
        const u32 b = (u8)value;
        const u32 v = b | (b << 8) | (b << 16) | (b << 24);
        mos_word *dw = (mos_word *)d;
        while (n >= 16) {
            dw[0] = v;
            dw[1] = v;
            dw[2] = v;
            dw[3] = v;
            dw += 4;
            n -= 16;
        }
        while (n >= 4) {
            *dw++ = v;
            n -= 4;
        }
        d = (u8 *)dw;
    }
    while (n--) {
        *d++ = (u8)value;
    }
    return dst;
}

void *mos_memmove(void *dst, const void *src, size_t n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d == s || n == 0) {
        return dst;
    }
    if (d < s) {
        while (n--) {
            *d++ = *s++;
        }
    } else {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
    }
    return dst;
}

int mos_memcmp(const void *a, const void *b, size_t n)
{
    const u8 *pa = (const u8 *)a;
    const u8 *pb = (const u8 *)b;
    for (size_t i = 0; i < n; i++) {
        if (pa[i] != pb[i]) {
            return (int)pa[i] - (int)pb[i];
        }
    }
    return 0;
}

size_t mos_strlen(const char *s)
{
    size_t n = 0;
    if (s == MOS_NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

int mos_strcmp(const char *a, const char *b)
{
    if (a == MOS_NULL || b == MOS_NULL) {
        return (a == b) ? 0 : (a == MOS_NULL ? -1 : 1);
    }
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(u8)*a - (int)(u8)*b;
}

int mos_strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const u8 ca = (u8)a[i];
        const u8 cb = (u8)b[i];
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
        if (ca == 0) {
            return 0;
        }
    }
    return 0;
}

size_t mos_strlcpy(char *dst, const char *src, size_t cap)
{
    const size_t needed = mos_strlen(src);
    size_t i = 0;
    if (cap == 0) {
        return needed;
    }
    for (; src[i] != '\0' && i + 1 < cap; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
    return needed;
}

size_t mos_strlcat(char *dst, const char *src, size_t cap)
{
    size_t used = mos_strlen(dst);
    if (used >= cap) {
        return cap;
    }
    mos_strlcpy(dst + used, src, cap - used);
    return mos_strlen(dst);
}

size_t mos_utoa(u32 value, char *out, size_t cap)
{
    char tmp[11];
    size_t n = 0;
    size_t written = 0;

    do {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u && n < sizeof(tmp));

    if (cap == 0) {
        return 0;
    }
    while (n > 0 && written + 1 < cap) {
        out[written++] = tmp[--n];
    }
    out[written] = '\0';
    return written;
}

size_t mos_itoa(s32 value, char *out, size_t cap)
{
    if (value < 0 && cap > 1) {
        out[0] = '-';
        /* -INT32_MIN overflows, so convert through the unsigned magnitude. */
        const u32 magnitude = (u32)(-(s64)value);
        return 1 + mos_utoa(magnitude, out + 1, cap - 1);
    }
    return mos_utoa((u32)value, out, cap);
}

/* The compiler is allowed to emit calls to these even when compiling
 * freestanding code. Provide them only for the bare-metal build so a host
 * build keeps using the C library. */
#ifdef MOS_FREESTANDING
void *memcpy(void *dst, const void *src, size_t n) { return mos_memcpy(dst, src, n); }
void *memset(void *dst, int value, size_t n) { return mos_memset(dst, value, n); }
void *memmove(void *dst, const void *src, size_t n) { return mos_memmove(dst, src, n); }
int memcmp(const void *a, const void *b, size_t n) { return mos_memcmp(a, b, n); }
#endif
