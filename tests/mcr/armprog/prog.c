/* Guest test program for the MCR ARM/Thumb interpreter.
 *
 * The same source is compiled twice: natively into mcrtest (the expected
 * answers) and for ARMv5TE, once as ARM and once as Thumb, into the fixture
 * that the interpreter runs (tools/mkarmprog.sh). Every result goes through
 * memory so the compiler cannot fold it away. Freestanding: no libc.
 */
#include "prog_types.h"
#include "prog.h"

#define NOINLINE __attribute__((noinline))

static NOINLINE u32 crc32_buf(const u8 *p, u32 n)
{
    u32 crc = 0xFFFFFFFFu;
    u32 i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static NOINLINE u32 str_len(const char *s)
{
    u32 n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

static NOINLINE void sort_s32(s32 *a, int n)
{
    int i;
    for (i = 1; i < n; i++) {
        const s32 v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
}

static NOINLINE s32 fib(s32 n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

static NOINLINE u32 isqrt(u32 x)
{
    u32 r = 0;
    u32 bit = 1u << 30;
    while (bit > x) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static NOINLINE s32 fixmul(s32 a, s32 b)
{
    return (s32)(((s64)a * (s64)b) >> 16);
}

static NOINLINE u64 mul64(u32 a, u32 b)
{
    return (u64)a * (u64)b;
}

static NOINLINE u64 mac64(u64 acc, s32 a, s32 b)
{
    return acc + (u64)((s64)a * (s64)b);
}

static NOINLINE u32 div10(u32 x)
{
    return x / 10u;
}

static NOINLINE s32 div7(s32 x)
{
    return x / 7;
}

static NOINLINE s32 dot16(const s16 *a, const s16 *b, int n)
{
    u32 acc = 0;                         /* wraps like the guest does */
    int i;
    for (i = 0; i < n; i++) {
        acc += (u32)((s32)a[i] * (s32)b[i]);
    }
    return (s32)acc;
}

static NOINLINE u32 lead_zeros(u32 x)
{
    u32 n = 0;
    if (x == 0) {
        return 32;
    }
    while ((x & 0x80000000u) == 0) {
        x <<= 1;
        n++;
    }
    return n;
}

static NOINLINE u32 rotl(u32 x, u32 n)
{
    n &= 31;
    return n == 0 ? x : (x << n) | (x >> (32 - n));
}

static NOINLINE s32 classify(s32 v)
{
    switch (v & 15) {
    case 0: return 100;
    case 1: return (s32)(7u * (u32)v);
    case 2: return (s32)((u32)v - 3u);
    case 3: return v ^ 0x55;
    case 4: return (s32)(0u - (u32)v);
    case 5: return (s32)((u32)v << 3);
    case 6: return v >> 1;
    case 7: return 4242;
    case 9: return v | 0x100;
    case 11: return v & 0xF0;
    default: return -1;
    }
}

struct pt {
    s16 x;
    s16 y;
    u8 tag;
    s8 dz;
    u32 w;
};

static NOINLINE s32 walk(struct pt *pts, int n)
{
    s32 sum = 0;
    int i;
    for (i = 0; i < n; i++) {
        struct pt p = pts[i];
        sum += p.x * 3 - p.y + p.tag + p.dz + (s32)(p.w >> 4);
        pts[i].dz = (s8)(p.dz - 1);
    }
    return sum;
}

static NOINLINE s64 shifts64(s64 v, u32 n)
{
    return (s64)((u64)v << (n & 15)) ^ (v >> (n & 7)) ^ (s64)((u64)v >> 3);
}

static NOINLINE u64 add64(u64 a, u64 b, u64 c)
{
    return a + b - c;
}

u32 prog_run(u32 *out, const u32 *in)
{
    static const char text[] = "Francis's OS runs MRE games";
    u8 bytes[16];
    s32 arr[8];
    s16 va[6];
    s16 vb[6];
    struct pt pts[3];
    u32 k = 0;
    int i;
    u64 m;

    for (i = 0; i < 16; i++) {
        bytes[i] = (u8)(in[0] * (u32)(i + 1) + in[1]);
    }
    out[k++] = crc32_buf(bytes, 16);
    out[k++] = str_len(text);
    for (i = 0; i < 8; i++) {
        arr[i] = (s32)(in[2] * (u32)(i * 7 + 3) - in[3]);
    }
    sort_s32(arr, 8);
    for (i = 0; i < 8; i++) {
        out[k++] = (u32)arr[i];
    }
    out[k++] = (u32)fib((s32)(in[4] & 15));
    out[k++] = isqrt(in[5]);
    out[k++] = (u32)fixmul((s32)in[6], (s32)in[7]);
    m = mul64(in[8], in[9]);
    out[k++] = (u32)m;
    out[k++] = (u32)(m >> 32);
    m = mac64(m, (s32)in[6], (s32)in[7]);
    out[k++] = (u32)m;
    out[k++] = (u32)(m >> 32);
    out[k++] = div10(in[8]);
    out[k++] = (u32)div7((s32)in[6]);
    out[k++] = (u32)div7((s32)(0u - in[9]));
    for (i = 0; i < 6; i++) {
        va[i] = (s16)(in[10] >> i);
        vb[i] = (s16)(in[11] * (u32)(i + 1));
    }
    out[k++] = (u32)dot16(va, vb, 6);
    out[k++] = lead_zeros(in[12]);
    out[k++] = lead_zeros(in[12] >> 9);
    out[k++] = (u32)__builtin_clz(in[13] | 1u);     /* CLZ on ARMv5TE */
    out[k++] = rotl(in[13], in[14]);
    for (i = 0; i < 16; i++) {
        out[k++] = (u32)classify((s32)(in[15] + (u32)i));
    }
    for (i = 0; i < 3; i++) {
        pts[i].x = (s16)(in[10] + (u32)i);
        pts[i].y = (s16)(in[11] - (u32)i * 1000u);
        pts[i].tag = (u8)(in[12] >> (i * 8));
        pts[i].dz = (s8)(in[13] >> (i * 4));
        pts[i].w = in[14] * (u32)(i + 5);
    }
    out[k++] = (u32)walk(pts, 3);
    out[k++] = (u32)(s32)pts[2].dz;
    {
        const s64 s = shifts64((s64)((u64)(s64)(s32)in[6] << 20) ^ (s64)in[7], in[14]);
        out[k++] = (u32)s;
        out[k++] = (u32)((u64)s >> 32);
    }
    m = add64(((u64)in[8] << 32) | in[9], ((u64)in[9] << 32) | in[8], 0x1FFFFFFFFull);
    out[k++] = (u32)m;
    out[k++] = (u32)(m >> 32);
    return k;
}
