/* Francis's OS - MP3 decoder in fixed point (see mos_mp3.h).
 *
 * Ported from minimp3 (CC0 1.0): bit stream, Huffman, IMDCT, DCT-32 and
 * synthesis follow it step by step.
 *
 * Numbers: a spectral or subband value v is kept as v * 2^24 (Q24). Ordinary
 * music stays below a few units, the format holds 128, so real files never
 * get near the limit. Damaged ones can; add, sub and mul therefore wrap in a
 * defined way instead of overflowing. Factors are Q27.
 */
#include "mos_mp3.h"

#include "mos_mp3_tables.h"
#include "mos_string.h"

#define HDR_SIZE 4
#define MAX_FREE_BYTES 2304
#define MAX_RESERVOIR 511
#define SHORT_BLOCK 2u
#define STOP_BLOCK 3u

#define IS_MONO(h) (((h)[3] & 0xc0) == 0xc0)
#define IS_MS(h) (((h)[3] & 0xe0) == 0x60)      /* mid/side, no intensity */
#define HAS_MS(h) ((h)[3] & 0x20)
#define HAS_INTENSITY(h) ((h)[3] & 0x10)
#define IS_FREE(h) (((h)[2] & 0xf0) == 0)
#define HAS_CRC(h) (!((h)[1] & 1))
#define PADDING(h) (((h)[2] >> 1) & 1)
#define IS_MPEG1(h) ((h)[1] & 8)
#define NOT_MPEG25(h) ((h)[1] & 0x10)
#define RATE_CODE(h) (((h)[2] >> 2) & 3)
/* 0..2 MPEG-2.5, 3..5 MPEG-2, 6..8 MPEG-1 */
#define RATE_INDEX(h) (RATE_CODE(h) + (((h)[1] >> 3 & 1) + ((h)[1] >> 4 & 1)) * 3)

#define FX(x) ((s32)((x) * 134217728.0 + 0.5))  /* Q27, of a positive constant */

static inline s32 add(s32 a, s32 b) { return (s32)((u32)a + (u32)b); }
static inline s32 sub(s32 a, s32 b) { return (s32)((u32)a - (u32)b); }
static inline s32 neg(s32 a) { return (s32)(0u - (u32)a); }
static inline s32 mul(s32 a, s32 q27) { return (s32)(((s64)a * q27) >> 27); }

/* 2^(n/4), Q30 */
static const u32 k_quarter[4] = {1073741824u, 1276901417u, 1518500250u, 1805811301u};

/* ---------------------------------------------------------------- bits -- */

typedef struct {
    const u8 *buf;
    int pos, limit;     /* in bits */
} bits;

static void bits_init(bits *b, const u8 *data, int bytes)
{
    b->buf = data;
    b->pos = 0;
    b->limit = bytes * 8;
}

/* n = 1..16 bits; 0 past the end. */
static u32 get_bits(bits *b, int n)
{
    const int at = b->pos;
    b->pos += n;
    if (b->pos > b->limit) {
        return 0;
    }
    u32 v = 0;
    const u8 *p = b->buf + (at >> 3);
    const u8 *end = b->buf + ((at + n + 7) >> 3);
    for (; p < end; p++) {
        v = v << 8 | *p;
    }
    return (v >> (-(at + n) & 7)) & ((1u << n) - 1u);
}

/* ------------------------------------------------------------- headers -- */

static int hdr_valid(const u8 *h)
{
    return h[0] == 0xff && ((h[1] & 0xf0) == 0xf0 || (h[1] & 0xfe) == 0xe2) &&
           (h[1] & 6) == 2 &&           /* Layer III */
           (h[2] >> 4) != 15 && RATE_CODE(h) != 3;
}

static int hdr_same(const u8 *a, const u8 *b)
{
    return hdr_valid(b) && ((a[1] ^ b[1]) & 0xfe) == 0 && ((a[2] ^ b[2]) & 0x0c) == 0 &&
           IS_FREE(a) == IS_FREE(b);
}

static int hdr_kbps(const u8 *h)
{
    static const u8 k_half[2][15] = {
        {0, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 72, 80},
        {0, 16, 20, 24, 28, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160}};
    return 2 * k_half[IS_MPEG1(h) ? 1 : 0][h[2] >> 4];
}

static int hdr_hz(const u8 *h)
{
    static const u16 k_hz[3] = {44100, 48000, 32000};
    return k_hz[RATE_CODE(h)] >> (IS_MPEG1(h) ? 0 : 1) >> (NOT_MPEG25(h) ? 0 : 1);
}

static int hdr_samples(const u8 *h) { return IS_MPEG1(h) ? 1152 : 576; }

/* Without the padding byte. */
static int hdr_bytes(const u8 *h, int free_bytes)
{
    const int n = hdr_samples(h) / 8 * hdr_kbps(h) * 1000 / hdr_hz(h);
    return n != 0 ? n : free_bytes;
}

static int hdr_ends(const u8 *h, int left)
{
    return (h[0] == 0 && h[1] == 0 && h[2] == 0 && h[3] == 0) ||
           (left == 128 && h[0] == 'T' && h[1] == 'A' && h[2] == 'G');
}

/* Several frames in a row must agree before a header counts as one. */
static int run_matches(const u8 *h, int len, int free_bytes)
{
    int at = 0;
    for (int n = 0; n < 10; n++) {
        at += hdr_bytes(h + at, free_bytes) + PADDING(h + at);
        if (at + HDR_SIZE > len || hdr_ends(h + at, len - at)) {
            return n > 0;
        }
        if (!hdr_same(h, h + at)) {
            return 0;
        }
    }
    return 1;
}

static int find_frame(const u8 *in, int len, int *free_bytes, int *size)
{
    for (int i = 0; i < len - HDR_SIZE; i++) {
        const u8 *h = in + i;
        if (!hdr_valid(h)) {
            continue;
        }
        int bytes = hdr_bytes(h, *free_bytes);
        int whole = bytes + PADDING(h);
        /* free format: the length shows only by finding the next two headers */
        for (int k = HDR_SIZE; bytes == 0 && k < MAX_FREE_BYTES && i + 2 * k < len - HDR_SIZE;
             k++) {
            if (!hdr_same(h, h + k)) {
                continue;
            }
            const int fb = k - PADDING(h);
            const int next = fb + PADDING(h + k);
            if (fb <= HDR_SIZE || i + k + next + HDR_SIZE > len || !hdr_same(h, h + k + next)) {
                continue;
            }
            whole = k;
            bytes = fb;
            *free_bytes = fb;
        }
        if ((bytes != 0 && i + whole <= len && run_matches(h, len - i, bytes)) ||
            (i == 0 && whole == len)) {
            *size = whole;
            return i;
        }
        *free_bytes = 0;
    }
    *size = 0;
    return len;
}

/* ----------------------------------------------------------- side info -- */

typedef struct {
    const u8 *sfb;      /* band widths */
    int part23;         /* bits of scale factors and Huffman data */
    int big_values;
    u32 scf_compress;
    int gain;
    u32 block_type;
    int mixed;
    int n_long, n_short;        /* bands */
    u8 table[3], region[3], sub_gain[3];
    int preflag, scf_scale, count1_table;
    u32 scfsi;
} granule;

static int read_side_info(bits *b, granule *g, const u8 *h)
{
    int count = IS_MONO(h) ? 1 : 2, sum = 0, begin;
    u32 scfsi = 0;
    int rate = RATE_INDEX(h);
    rate -= rate != 0;
    if (IS_MPEG1(h)) {
        count *= 2;
        begin = (int)get_bits(b, 9);
        scfsi = get_bits(b, 7 + count);
    } else {
        begin = (int)(get_bits(b, 8 + count) >> count);
    }
    for (; count > 0; count--, g++) {
        if (IS_MONO(h)) {
            scfsi <<= 4;
        }
        g->part23 = (int)get_bits(b, 12);
        sum += g->part23;
        g->big_values = (int)get_bits(b, 9);
        if (g->big_values > 288) {
            return -1;
        }
        g->gain = (int)get_bits(b, 8);
        g->scf_compress = get_bits(b, IS_MPEG1(h) ? 4 : 9);
        g->sfb = k_sfb_long[rate];
        g->n_long = 22;
        g->n_short = 0;
        g->block_type = 0;
        g->mixed = 0;
        g->sub_gain[0] = g->sub_gain[1] = g->sub_gain[2] = 0;
        u32 tables;
        if (get_bits(b, 1)) {
            g->block_type = get_bits(b, 2);
            if (g->block_type == 0) {
                return -1;
            }
            g->mixed = (int)get_bits(b, 1);
            g->region[0] = 7;
            g->region[1] = 255;
            g->region[2] = 255;
            if (g->block_type == SHORT_BLOCK) {
                scfsi &= 0x0f0fu;
                if (!g->mixed) {
                    g->region[0] = 8;
                    g->sfb = k_sfb_short[rate];
                    g->n_long = 0;
                    g->n_short = 39;
                } else {
                    g->sfb = k_sfb_mixed[rate];
                    g->n_long = IS_MPEG1(h) ? 8 : 6;
                    g->n_short = 30;
                }
            }
            tables = get_bits(b, 10) << 5;
            for (int i = 0; i < 3; i++) {
                g->sub_gain[i] = (u8)get_bits(b, 3);
            }
        } else {
            tables = get_bits(b, 15);
            g->region[0] = (u8)get_bits(b, 4);
            g->region[1] = (u8)get_bits(b, 3);
            g->region[2] = 255;
        }
        g->table[0] = (u8)(tables >> 10);
        g->table[1] = (u8)(tables >> 5 & 31u);
        g->table[2] = (u8)(tables & 31u);
        g->preflag = IS_MPEG1(h) ? (int)get_bits(b, 1) : g->scf_compress >= 500u;
        g->scf_scale = (int)get_bits(b, 1);
        g->count1_table = (int)get_bits(b, 1);
        g->scfsi = scfsi >> 12 & 15u;
        scfsi <<= 4;
    }
    if (sum + b->pos > b->limit + begin * 8) {
        return -1;
    }
    return begin;
}

/* ------------------------------------------------------- scale factors -- */

static void read_scf(u8 *scf, u8 *ist, const u8 *size, const u8 *count, bits *b, int scfsi)
{
    for (int i = 0; i < 4 && count[i] != 0; i++, scfsi *= 2) {
        const int n = count[i];
        if (scfsi & 8) {
            mos_memcpy(scf, ist, (size_t)n);        /* as in the granule before */
        } else if (size[i] == 0) {
            mos_memset(scf, 0, (size_t)n);
            mos_memset(ist, 0, (size_t)n);
        } else {
            const int top = scfsi < 0 ? (1 << size[i]) - 1 : -1;
            for (int k = 0; k < n; k++) {
                const int s = (int)get_bits(b, size[i]);
                ist[k] = (u8)(s == top ? 255 : s);
                scf[k] = (u8)s;
            }
        }
        ist += n;
        scf += n;
    }
    scf[0] = scf[1] = scf[2] = 0;
}

/* The gain of every band as a power of two in quarter steps: 2^(q[i] / 4). */
static void decode_scf(const u8 *h, u8 *ist, bits *b, const granule *g, s16 *q, int ch)
{
    const u8 *part = k_scf_part[(g->n_short != 0) + (g->n_long == 0)];
    const int shift = g->scf_scale + 1;
    u8 size[4], scf[40 + 3];
    int scfsi = (int)g->scfsi;
    mos_memset(scf, 0, sizeof(scf));
    if (IS_MPEG1(h)) {
        const u8 p = k_scfc[g->scf_compress];
        size[0] = size[1] = p >> 2;
        size[2] = size[3] = p & 3;
    } else {
        const int intensity = HAS_INTENSITY(h) && ch;
        int left = (int)(g->scf_compress >> intensity), prod;
        int k = intensity * 3 * 4;
        for (; left >= 0; left -= prod, k += 4) {
            prod = 1;
            for (int i = 3; i >= 0; i--) {
                size[i] = (u8)(left / prod % k_scf_mod[k + i]);
                prod *= k_scf_mod[k + i];
            }
        }
        part += k;
        scfsi = -16;
    }
    read_scf(scf, ist, size, part, b, scfsi);
    const int bands = g->n_long + g->n_short;
    if (g->n_short != 0) {
        const int sh = 3 - shift;
        for (int i = 0; i < g->n_short; i++) {
            scf[g->n_long + i] = (u8)(scf[g->n_long + i] + (g->sub_gain[i % 3] << sh));
        }
    } else if (g->preflag) {
        for (int i = 0; i < 10; i++) {
            scf[11 + i] = (u8)(scf[11 + i] + k_preamp[i]);
        }
    }
    const int gain = g->gain - 4 - 210 - (IS_MS(h) ? 2 : 0);
    for (int i = 0; i < bands; i++) {
        q[i] = (s16)(gain - (scf[i] << shift));
    }
}

/* ------------------------------------------------------------- Huffman -- */

/* p (Q20) * 2^(more + q / 4), as Q24, at most 64. */
static s32 scale(u32 p, int more, int q)
{
    const u32 v = (u32)(((u64)p * k_quarter[q & 3]) >> 30);
    const int sh = (q >> 2) + more + 4;
    if (sh >= 0) {
        return sh > 30 || v > (0x3fffffffu >> sh) ? (v != 0 ? 0x3fffffff : 0) : (s32)(v << sh);
    }
    return sh < -31 ? 0 : (s32)((v + (1u << (-sh - 1))) >> -sh);
}

/* x^(4/3) * 2^(q/4) for x up to 15 + 8191 */
static s32 dequant(int x, int q)
{
    if (x < 129) {
        return scale(k_pow43[x], 0, q);
    }
    int more = 8;
    if (x < 1024) {
        more = 4;
        x <<= 3;
    }
    const int sign = 2 * x & 64;
    const s32 frac = (((x & 63) - sign) * (1 << 24) / ((x & ~63) + sign)) * 8;     /* Q27 */
    const s32 m = FX(1.0) + mul(frac, FX(4.0 / 3) + mul(frac, FX(2.0 / 9)));
    return scale((u32)(((u64)k_pow43[(x + sign) >> 6] * (u32)m) >> 27), more, q);
}

typedef struct {
    const u8 *next, *end;
    u32 cache;
    int sh;
} peeker;

#define PEEK(n) (p.cache >> (32 - (n)))
#define SKIP(n) do { p.cache <<= (n); p.sh += (n); } while (0)
#define REFILL()                                                                              \
    while (p.sh >= 0) {                                                                       \
        p.cache |= (p.next < p.end ? (u32)*p.next : 0u) << p.sh;                              \
        p.next++;                                                                             \
        p.sh -= 8;                                                                            \
    }
#define AT() ((int)(p.next - b->buf) * 8 - 24 + p.sh)

static void huffman(s32 *dst, bits *b, const granule *g, const s16 *q, int limit)
{
    const s32 *const stop = dst + 576;
    const u8 *sfb = g->sfb;
    int region = 0, big = g->big_values, np = 0, gain = 0;
    peeker p;
    p.next = b->buf + b->pos / 8;
    p.end = b->buf + b->limit / 8;
    p.cache = 0;
    p.sh = 24;
    REFILL();
    p.cache <<= b->pos & 7;
    p.sh += b->pos & 7;
    while (big > 0 && AT() <= limit) {
        const int tab = g->table[region];
        int bands = g->region[region++];
        const s16 *code = k_huff + k_huff_at[tab];
        const int linbits = k_linbits[tab];
        do {
            np = *sfb++ / 2;
            int pairs = big < np ? big : np;
            s32 small[16];              /* the values up to 15 in this band */
            int known = 0;
            if (np == 0) {
                b->pos = limit;         /* more values than bands: damaged */
                return;
            }
            gain = *q++;
            do {
                int w = 5, leaf = code[PEEK(5)];
                if (AT() > limit) {
                    break;
                }
                while (leaf < 0) {
                    SKIP(w);
                    w = leaf & 7;
                    leaf = code[(int)PEEK(w) - (leaf >> 3)];
                }
                SKIP(leaf >> 8);
                for (int j = 0; j < 2; j++, dst++, leaf >>= 4) {
                    int x = leaf & 15;
                    s32 v;
                    if (x == 0) {
                        *dst = 0;
                        continue;
                    }
                    if (x == 15 && linbits != 0) {
                        x += (int)PEEK(linbits);
                        SKIP(linbits);
                        REFILL();
                        v = dequant(x, gain);
                    } else {
                        for (; known < x; known++) {
                            small[known] = scale(k_pow43[known + 1], 0, gain);
                        }
                        v = small[x - 1];
                    }
                    *dst = p.cache >> 31 ? -v : v;
                    SKIP(1);
                }
                REFILL();
            } while (--pairs != 0);
            big -= np;
        } while (big > 0 && --bands >= 0);
    }
    /* the rest: groups of four values of -1, 0 or 1, first in the band that
     * the big values left unfinished */
    s32 one = scale(1u << 20, 0, gain);
    for (np = 1 - big; dst + 4 <= stop; dst += 4) {
        const u8 *code = g->count1_table ? k_count1b : k_count1a;
        int leaf = code[PEEK(4)];
        if (!(leaf & 8)) {
            leaf = code[(leaf >> 3) + (int)(p.cache << 4 >> (32 - (leaf & 3)))];
        }
        SKIP(leaf & 7);
        if (AT() > limit) {
            break;
        }
        for (int k = 0; k < 4; k++) {
            if ((k & 1) == 0 && --np == 0) {
                np = *sfb++ / 2;
                if (np == 0) {
                    b->pos = limit;
                    return;
                }
                one = scale(1u << 20, 0, *q++);
            }
            if (leaf & (128 >> k)) {
                dst[k] = p.cache >> 31 ? -one : one;
                SKIP(1);
            }
        }
        REFILL();
    }
    b->pos = limit;
}

/* -------------------------------------------------------------- stereo -- */

static void mid_side(s32 *left, int n)
{
    s32 *right = left + 576;
    for (int i = 0; i < n; i++) {
        const s32 a = left[i], c = right[i];
        left[i] = add(a, c);
        right[i] = sub(a, c);
    }
}

static void intensity(s32 *left, u8 *ist, const granule *g, const u8 *h)
{
    const int bands = g->n_long + g->n_short, blocks = g->n_short ? 3 : 1;
    int top[3] = {-1, -1, -1};
    const s32 *right = left + 576;
    for (int i = 0; i < bands; right += g->sfb[i], i++) {
        for (int k = 0; k < g->sfb[i]; k++) {
            if (right[k] != 0) {
                top[i % 3] = i;
                break;
            }
        }
    }
    if (g->n_long) {
        const int m = top[0] > top[1] ? top[0] : top[1];
        top[0] = top[1] = top[2] = m > top[2] ? m : top[2];
    }
    for (int i = 0; i < blocks; i++) {
        const int last = bands - blocks + i, before = last - blocks;
        ist[last] = (u8)(top[i] >= before ? (IS_MPEG1(h) ? 3 : 0) : ist[before]);
    }
    const int sh = (int)(g[1].scf_compress & 1u);
    const u32 max_pos = IS_MPEG1(h) ? 7 : 64;
    for (int i = 0; g->sfb[i] != 0; i++) {
        const u32 pos = ist[i];
        const int n = g->sfb[i];
        if (i > top[i % 3] && pos < max_pos) {
            s32 kl, kr;
            if (IS_MPEG1(h)) {
                kl = k_pan[2 * pos];
                kr = k_pan[2 * pos + 1];
            } else {
                const int e = -(int)((pos + 1) >> 1 << sh);     /* 2^(e/4), Q27 */
                kl = FX(1.0);
                kr = (s32)(k_quarter[e & 3] >> (3 - (e >> 2)));
                if (pos & 1) {
                    kl = kr;
                    kr = FX(1.0);
                }
            }
            if (HAS_MS(h)) {
                kl = mul(kl, FX(1.41421356237));
                kr = mul(kr, FX(1.41421356237));
            }
            for (int k = 0; k < n; k++) {
                left[k + 576] = mul(left[k], kr);
                left[k] = mul(left[k], kl);
            }
        } else if (HAS_MS(h)) {
            mid_side(left, n);
        }
        left += n;
    }
}

/* --------------------------------------------------- spectrum to bands -- */

static void reorder(s32 *gr, s32 *tmp, const u8 *sfb)
{
    const s32 *src = gr;
    s32 *dst = tmp;
    for (int n; (n = *sfb) != 0; sfb += 3, src += 2 * n) {
        for (int i = 0; i < n; i++, src++) {
            *dst++ = src[0];
            *dst++ = src[n];
            *dst++ = src[2 * n];
        }
    }
    mos_memcpy(gr, tmp, (size_t)(dst - tmp) * sizeof(*gr));
}

static void antialias(s32 *gr, int bands)
{
    for (; bands > 0; bands--, gr += 18) {
        for (int i = 0; i < 8; i++) {
            const s32 u = gr[18 + i], d = gr[17 - i];
            gr[18 + i] = sub(mul(u, k_aa[0][i]), mul(d, k_aa[1][i]));
            gr[17 - i] = add(mul(u, k_aa[1][i]), mul(d, k_aa[0][i]));
        }
    }
}

static void dct3_9(s32 *y)
{
    s32 s0 = y[0], s2 = y[2], s4 = y[4], s6 = y[6], s8 = y[8];
    s32 t0 = add(s0, s6 >> 1);
    s0 = sub(s0, s6);
    s32 t4 = mul(add(s4, s2), FX(0.939692620786));
    s32 t2 = mul(add(s8, s2), FX(0.766044443119));
    s6 = mul(sub(s4, s8), FX(0.173648177667));
    s4 = add(s4, sub(s8, s2));
    s2 = sub(s0, s4 >> 1);
    y[4] = add(s4, s0);
    s8 = add(sub(t0, t2), s6);
    s0 = add(sub(t0, t4), t2);
    s4 = sub(add(t0, t4), s6);

    s32 s1 = y[1], s3 = y[3], s5 = y[5], s7 = y[7];
    s3 = mul(s3, FX(0.866025403784));
    t0 = mul(add(s5, s1), FX(0.984807753012));
    t4 = mul(sub(s5, s7), FX(0.342020143326));
    t2 = mul(add(s1, s7), FX(0.642787609687));
    s1 = mul(sub(sub(s1, s5), s7), FX(0.866025403784));
    s5 = sub(sub(t0, s3), t2);
    s7 = sub(sub(t4, s3), t0);
    s3 = sub(add(t4, s3), t2);

    y[0] = sub(s4, s7);
    y[1] = add(s2, s1);
    y[2] = sub(s0, s3);
    y[3] = add(s8, s5);
    y[5] = sub(s8, s5);
    y[6] = add(s0, s3);
    y[7] = sub(s2, s1);
    y[8] = add(s4, s7);
}

static void imdct36(s32 *gr, s32 *overlap, const s32 *window, int bands)
{
    for (; bands > 0; bands--, gr += 18, overlap += 9) {
        s32 co[9], si[9];
        co[0] = neg(gr[0]);
        si[0] = gr[17];
        for (int i = 0; i < 4; i++) {
            si[8 - 2 * i] = sub(gr[4 * i + 1], gr[4 * i + 2]);
            co[1 + 2 * i] = add(gr[4 * i + 1], gr[4 * i + 2]);
            si[7 - 2 * i] = sub(gr[4 * i + 4], gr[4 * i + 3]);
            co[2 + 2 * i] = neg(add(gr[4 * i + 3], gr[4 * i + 4]));
        }
        dct3_9(co);
        dct3_9(si);
        for (int i = 1; i < 9; i += 2) {
            si[i] = neg(si[i]);
        }
        for (int i = 0; i < 9; i++) {
            const s32 ovl = overlap[i];
            const s32 sum = add(mul(co[i], k_twid9[9 + i]), mul(si[i], k_twid9[i]));
            overlap[i] = sub(mul(co[i], k_twid9[i]), mul(si[i], k_twid9[9 + i]));
            gr[i] = sub(mul(ovl, window[i]), mul(sum, window[9 + i]));
            gr[17 - i] = add(mul(ovl, window[9 + i]), mul(sum, window[i]));
        }
    }
}

static void idct3(s32 x0, s32 x1, s32 x2, s32 *dst)
{
    const s32 m = mul(x1, FX(0.866025403784));
    const s32 a = sub(x0, x2 >> 1);
    dst[1] = add(x0, x2);
    dst[0] = add(a, m);
    dst[2] = sub(a, m);
}

static void imdct12(const s32 *x, s32 *dst, s32 *overlap)
{
    s32 co[3], si[3];
    idct3(neg(x[0]), add(x[6], x[3]), add(x[12], x[9]), co);
    idct3(x[15], sub(x[12], x[9]), sub(x[6], x[3]), si);
    si[1] = neg(si[1]);
    for (int i = 0; i < 3; i++) {
        const s32 ovl = overlap[i];
        const s32 sum = add(mul(co[i], k_twid3[3 + i]), mul(si[i], k_twid3[i]));
        overlap[i] = sub(mul(co[i], k_twid3[i]), mul(si[i], k_twid3[3 + i]));
        dst[i] = sub(mul(ovl, k_twid3[2 - i]), mul(sum, k_twid3[5 - i]));
        dst[5 - i] = add(mul(ovl, k_twid3[5 - i]), mul(sum, k_twid3[2 - i]));
    }
}

static void imdct_short(s32 *gr, s32 *overlap, int bands)
{
    for (; bands > 0; bands--, overlap += 9, gr += 18) {
        s32 tmp[18];
        mos_memcpy(tmp, gr, sizeof(tmp));
        mos_memcpy(gr, overlap, 6 * sizeof(*gr));
        imdct12(tmp, gr + 6, overlap + 6);
        imdct12(tmp + 1, gr + 12, overlap + 6);
        imdct12(tmp + 2, overlap, overlap + 6);
    }
}

/* Of the 32 bands only the first `bands` are worked out. */
static void imdct(s32 *gr, s32 *overlap, u32 block_type, int n_long, int bands)
{
    if (n_long != 0) {
        imdct36(gr, overlap, k_window[0], n_long);
        gr += 18 * n_long;
        overlap += 9 * n_long;
    }
    if (block_type == SHORT_BLOCK) {
        imdct_short(gr, overlap, bands - n_long);
    } else {
        imdct36(gr, overlap, k_window[block_type == STOP_BLOCK], bands - n_long);
    }
}

static void decode_granule(mos_mp3 *d, bits *b, const granule *g, int channels, int bands)
{
    const u8 *h = d->header;
    for (int ch = 0; ch < channels; ch++) {
        s16 q[40];
        const int limit = b->pos + g[ch].part23;
        decode_scf(h, d->ist_pos[ch], b, g + ch, q, ch);
        huffman(d->gr[ch], b, g + ch, q, limit);
    }
    if (channels == 2 && HAS_INTENSITY(h)) {
        intensity(d->gr[0], d->ist_pos[1], g, h);
    } else if (IS_MS(h)) {
        mid_side(d->gr[0], 576);
    }
    for (int ch = 0; ch < channels; ch++, g++) {
        s32 *gr = d->gr[ch];
        int aa = 31;
        const int n_long = (g->mixed ? 2 : 0) << (RATE_INDEX(h) == 2);
        if (g->n_short != 0) {
            aa = n_long - 1;
            reorder(gr + n_long * 18, d->syn[0], g->sfb + g->n_long);
        }
        antialias(gr, aa < bands ? aa : bands);
        imdct(gr, d->overlap[ch], g->block_type, n_long, bands);
        if (bands < 32) {
            mos_memset(gr + bands * 18, 0, (size_t)(32 - bands) * 18u * sizeof(*gr));
        }
        for (int band = 1; band < bands; band += 2) {
            for (int i = 1; i < 18; i += 2) {
                gr[band * 18 + i] = neg(gr[band * 18 + i]);
            }
        }
    }
}

/* ----------------------------------------------------- bands to samples -- */

static void dct32(s32 *gr)
{
    for (int k = 0; k < 18; k++) {
        s32 t[4][8], *y = gr + k;
        for (int i = 0; i < 8; i++) {
            const s32 x0 = y[i * 18], x1 = y[(15 - i) * 18];
            const s32 x2 = y[(16 + i) * 18], x3 = y[(31 - i) * 18];
            const s32 t0 = add(x0, x3), t1 = add(x1, x2);
            const s32 t2 = mul(sub(x1, x2), k_sec[3 * i]);
            const s32 t3 = mul(sub(x0, x3), k_sec[3 * i + 1]);
            t[0][i] = add(t0, t1);
            t[1][i] = mul(sub(t0, t1), k_sec[3 * i + 2]);
            t[2][i] = add(t3, t2);
            t[3][i] = mul(sub(t3, t2), k_sec[3 * i + 2]);
        }
        for (int i = 0; i < 4; i++) {
            s32 *x = t[i];
            s32 x0 = x[0], x1 = x[1], x2 = x[2], x3 = x[3];
            s32 x4 = x[4], x5 = x[5], x6 = x[6], x7 = x[7];
            s32 xt = sub(x0, x7);
            x0 = add(x0, x7);
            x7 = sub(x1, x6);
            x1 = add(x1, x6);
            x6 = sub(x2, x5);
            x2 = add(x2, x5);
            x5 = sub(x3, x4);
            x3 = add(x3, x4);
            x4 = sub(x0, x3);
            x0 = add(x0, x3);
            x3 = sub(x1, x2);
            x1 = add(x1, x2);
            x[0] = add(x0, x1);
            x[4] = mul(sub(x0, x1), FX(0.707106781187));
            x5 = add(x5, x6);
            x6 = mul(add(x6, x7), FX(0.707106781187));
            x7 = add(x7, xt);
            x3 = mul(add(x3, x4), FX(0.707106781187));
            x5 = sub(x5, mul(x7, FX(0.198912367380)));      /* turn by pi / 8 */
            x7 = add(x7, mul(x5, FX(0.382683432365)));
            x5 = sub(x5, mul(x7, FX(0.198912367380)));
            x0 = sub(xt, x6);
            xt = add(xt, x6);
            x[1] = mul(add(xt, x7), FX(0.509795579104));
            x[2] = mul(add(x4, x3), FX(0.541196100146));
            x[3] = mul(sub(x0, x5), FX(0.601344886935));
            x[5] = mul(add(x0, x5), FX(0.899976223136));
            x[6] = mul(sub(x4, x3), FX(1.306562964876));
            x[7] = mul(sub(xt, x7), FX(2.562915447742));
        }
        for (int i = 0; i < 7; i++, y += 4 * 18) {
            const s32 s = add(t[3][i], t[3][i + 1]);
            y[0] = t[0][i];
            y[1 * 18] = add(t[2][i], s);
            y[2 * 18] = add(t[1][i], t[1][i + 1]);
            y[3 * 18] = add(t[2][i + 1], s);
        }
        y[0] = t[0][7];
        y[1 * 18] = add(t[2][7], t[3][7]);
        y[2 * 18] = t[1][7];
        y[3 * 18] = t[3][7];
    }
}

static s16 to_pcm(s64 v)
{
    const s64 s = (v + (1 << 23)) >> 24;
    return (s16)(s > 32767 ? 32767 : (s < -32768 ? -32768 : s));
}

static void synth_pair(s16 *pcm, int step, const s32 *z)
{
    s64 a = (s64)sub(z[14 * 64], z[0]) * 29;
    a += (s64)add(z[1 * 64], z[13 * 64]) * 213;
    a += (s64)sub(z[12 * 64], z[2 * 64]) * 459;
    a += (s64)add(z[3 * 64], z[11 * 64]) * 2037;
    a += (s64)sub(z[10 * 64], z[4 * 64]) * 5153;
    a += (s64)add(z[5 * 64], z[9 * 64]) * 6574;
    a += (s64)sub(z[8 * 64], z[6 * 64]) * 37489;
    a += (s64)z[7 * 64] * 75038;
    pcm[0] = to_pcm(a);
    z += 2;
    a = (s64)z[14 * 64] * 104;
    a += (s64)z[12 * 64] * 1567;
    a += (s64)z[10 * 64] * 9727;
    a += (s64)z[8 * 64] * 64019;
    a += (s64)z[6 * 64] * -9975;
    a += (s64)z[4 * 64] * -45;
    a += (s64)z[2 * 64] * 146;
    a += (s64)z[0] * -5;
    pcm[16 * step] = to_pcm(a);
}

/* Two time slots of one channel: 64 samples, every step-th place in pcm.
 * lins holds both channels, two slots each: left, right, left, right.
 * half: only the 32 even samples, one after the other - enough when nothing
 * is left above a quarter of the rate. */
static void synth(const s32 *x, s16 *pcm, int step, s32 *lins, int half)
{
    s32 *z = lins + 15 * 64;
    const s32 *w = k_synth;
    z[4 * 15] = x[18 * 16];
    z[4 * 15 + 2] = x[0];
    z[4 * 31] = x[1 + 18 * 16];
    z[4 * 31 + 2] = x[1];
    if (half) {
        s16 p[2 * 32];
        synth_pair(p, 1, lins + 4 * 15);
        synth_pair(p + 32, 1, lins + 4 * 15 + 64);
        pcm[0] = p[0];
        pcm[8] = p[16];
        pcm[16] = p[32];
        pcm[24] = p[48];
    } else {
        synth_pair(pcm, step, lins + 4 * 15);
        synth_pair(pcm + 32 * step, step, lins + 4 * 15 + 64);
    }
    for (int i = 14; i >= 0; i--) {
        z[4 * i] = x[18 * (31 - i)];
        z[4 * i + 2] = x[1 + 18 * (31 - i)];
        z[4 * (i + 16)] = x[1 + 18 * (1 + i)];
        z[4 * (i - 16) + 2] = x[18 * (1 + i)];
        if (half && !(i & 1)) {
            w += 16;                    /* these four would be odd samples */
            continue;
        }
        s64 a0 = 0, a1 = 0, b0 = 0, b1 = 0;
        for (int k = 0; k < 8; k++) {
            const s32 w0 = *w++, w1 = *w++;
            const s32 *vz = &z[4 * i - k * 64], *vy = &z[4 * i - (15 - k) * 64];
            b0 += (s64)vz[0] * w1 + (s64)vy[0] * w0;
            b1 += (s64)vz[2] * w1 + (s64)vy[2] * w0;
            if (k & 1) {
                a0 += (s64)vy[0] * w1 - (s64)vz[0] * w0;
                a1 += (s64)vy[2] * w1 - (s64)vz[2] * w0;
            } else {
                a0 += (s64)vz[0] * w0 - (s64)vy[0] * w1;
                a1 += (s64)vz[2] * w0 - (s64)vy[2] * w1;
            }
        }
        if (half) {
            pcm[(15 - i) / 2] = to_pcm(a0);
            pcm[(17 + i) / 2] = to_pcm(b0);
            pcm[(47 - i) / 2] = to_pcm(a1);
            pcm[(49 + i) / 2] = to_pcm(b1);
            continue;
        }
        pcm[(15 - i) * step] = to_pcm(a0);
        pcm[(17 + i) * step] = to_pcm(b0);
        pcm[(47 - i) * step] = to_pcm(a1);
        pcm[(49 + i) * step] = to_pcm(b1);
    }
}

static void synth_granule(mos_mp3 *d, int channels, s16 *pcm, int half)
{
    s32 *lins = d->syn[0];
    mos_memcpy(lins, d->qmf, sizeof(d->qmf));
    mos_memset(lins + 15 * 64, 0, 18 * 64 * sizeof(*lins));
    for (int ch = 0; ch < channels; ch++) {
        dct32(d->gr[ch]);
        for (int i = 0; i < 18; i += 2) {
            synth(d->gr[ch] + i, pcm + (half ? 16 : 32) * channels * i + ch, channels,
                  lins + i * 64 + ch, half);
        }
    }
    if (channels == 1) {        /* the other channel keeps its past */
        for (int i = 0; i < 15 * 64; i += 2) {
            d->qmf[i] = lins[18 * 64 + i];
        }
    } else {
        mos_memcpy(d->qmf, lins + 18 * 64, sizeof(d->qmf));
    }
}

/* --------------------------------------------------------------- frame -- */

void mos_mp3_init(mos_mp3 *d, int speaker)
{
    mos_memset(d, 0, sizeof(*d));
    d->speaker = speaker;
}

int mos_mp3_speaker_hz(int hz)
{
    return hz >= 32000 ? hz / 2 : hz;
}

static void describe(const u8 *h, int at, int size, mos_mp3_frame *f)
{
    f->used = at + size;
    f->offset = at;
    f->channels = IS_MONO(h) ? 1 : 2;
    f->hz = hdr_hz(h);
    f->kbps = hdr_kbps(h);
}

int mos_mp3_find(const u8 *in, int len, mos_mp3_frame *f)
{
    int size = 0, free_bytes = 0;
    mos_memset(f, 0, sizeof(*f));
    const int at = len > 0 ? find_frame(in, len, &free_bytes, &size) : 0;
    if (size == 0) {
        f->used = at;
        return 0;
    }
    describe(in + at, at, size, f);
    return hdr_samples(in + at);
}

int mos_mp3_decode(mos_mp3 *d, const u8 *in, int len, s16 *pcm, mos_mp3_frame *f)
{
    int at = 0, size = 0;
    mos_memset(f, 0, sizeof(*f));
    if (len > HDR_SIZE && d->header[0] == 0xff && hdr_same(d->header, in)) {
        size = hdr_bytes(in, d->free_bytes) + PADDING(in);
        if (size <= HDR_SIZE || size > len || (size != len && (size + HDR_SIZE > len || !hdr_same(in, in + size)))) {
            size = 0;
        }
    }
    if (size == 0) {
        mos_mp3_init(d, d->speaker);    /* the stream was cut or starts here */
        at = len > 0 ? find_frame(in, len, &d->free_bytes, &size) : 0;
        if (size == 0) {
            f->used = at;
            return 0;
        }
    }
    const u8 *h = in + at;
    mos_memcpy(d->header, h, HDR_SIZE);
    describe(h, at, size, f);

    bits b;
    granule g[4];
    bits_init(&b, h + HDR_SIZE, size - HDR_SIZE);
    if (HAS_CRC(h)) {
        (void)get_bits(&b, 16);
    }
    const int begin = read_side_info(&b, g, h);
    if (begin < 0 || b.pos > b.limit) {
        mos_mp3_init(d, d->speaker);
        return 0;
    }
    /* The data of this frame may start in earlier ones: join what was kept. */
    const int keep = d->reserv < begin ? d->reserv : begin;
    const int own = (b.limit - b.pos) / 8;
    const int whole = d->reserv >= begin;
    bits m;
    mos_memcpy(d->main_data, d->reserv_buf + (d->reserv - keep), (size_t)keep);
    mos_memcpy(d->main_data + keep, b.buf + b.pos / 8, (size_t)own);
    bits_init(&m, d->main_data, keep + own);
    const int channels = f->channels, half = d->speaker && f->hz >= 32000;
    int bands = 32;
    if (d->speaker) {
        /* a band is hz / 64 wide: as many as reach 8 kHz */
        const int n = (8000 * 64 + f->hz - 1) / f->hz;
        bands = n < 32 ? n : 32;
        f->hz = mos_mp3_speaker_hz(f->hz);
        f->channels = 1;
    }
    if (whole) {
        mos_memset(d->ist_pos, 0, sizeof(d->ist_pos));
        for (int i = 0; i < (IS_MPEG1(h) ? 2 : 1); i++) {
            mos_memset(d->gr, 0, sizeof(d->gr));
            decode_granule(d, &m, g + i * channels, channels, bands);
            if (channels == 2 && d->speaker) {
                for (int k = 0; k < bands * 18; k++) {
                    d->gr[0][k] = (d->gr[0][k] >> 1) + (d->gr[1][k] >> 1);
                }
            }
            synth_granule(d, f->channels, pcm + i * (half ? 288 : 576) * f->channels, half);
        }
    }
    int pos = (m.pos + 7) / 8, left = m.limit / 8 - pos;
    if (left > MAX_RESERVOIR) {
        pos += left - MAX_RESERVOIR;
        left = MAX_RESERVOIR;
    }
    d->reserv = left > 0 ? left : 0;
    if (left > 0) {
        mos_memcpy(d->reserv_buf, d->main_data + pos, (size_t)left);
    }
    return !whole ? 0 : half ? hdr_samples(h) / 2 : hdr_samples(h);
}
