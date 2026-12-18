/* Francis's OS - baseline JPEG decoder for MRE images.
 *
 * What MRE games ship: baseline (SOF0) and extended-Huffman 8-bit (SOF1)
 * JFIF/EXIF files, YCbCr 4:4:4 / 4:2:2 / 4:2:0 or greyscale, optional restart
 * intervals. Written from ITU-T T.81 (the JPEG standard): F.2.2 Huffman
 * decoding, F.2.2.1 DC differences, F.2.2.2 AC run/size, A.3.3 IDCT, and the
 * JFIF YCbCr -> RGB equations.
 *
 * Refused with MCR_ERR_UNSUPPORTED: progressive (SOF2), lossless and
 * arithmetic coding, 12-bit samples, CMYK/4 components, sampling factors
 * above 2, and scans that do not carry every component (non-interleaved
 * multi-scan files).
 *
 * Integer only (the ARM build has no floating point helpers). The IDCT is the
 * direct separable form with a cosine table scaled by 1024; it is exact to
 * about one grey level, which a 16-bit RGB565 screen does not show.
 *
 * Memory: the caller gives one work block (mre_jpeg_work_bytes); it holds the
 * tables and one row of MCUs per component, so a 240x320 picture needs about
 * 10 KB, not a full frame. Output goes pixel by pixel to the caller's sink.
 */
#include "mre_jpeg.h"

#include "mos_string.h"

#define MAX_COMP 3

/* Huffman table: the T.81 F.2.2.3 decoding tables, plus an 8-bit lookup for
 * the short codes most symbols use. */
typedef struct {
    u16 lut[256];      /* (code length << 8) | symbol, 0 = longer than 8 bits */
    s32 maxcode[18];   /* largest code of each length, -1 if none */
    s32 valptr[17];    /* index into vals of the first code of each length */
    s32 mincode[17];
    u8 vals[256];
    u8 present;
} huff;

typedef struct {
    u8 id;
    u8 h, v;           /* sampling factors */
    u8 tq;             /* quantisation table */
    u8 td, ta;         /* DC / AC Huffman tables (from the scan) */
    s32 pred;          /* DC prediction */
    u32 stride;        /* bytes per row of this component's MCU-row plane */
    u8 *plane;         /* mcux * h * 8 wide, v * 8 high */
} comp;

typedef struct {
    u16 q[4][64];      /* zig-zag order */
    u8 qpresent[4];
    huff dc[4];
    huff ac[4];
    comp c[MAX_COMP];
    int ncomp;
    u32 w, h;
    u32 hmax, vmax;
    u32 mcux, mcuy;
    u32 restart;
    /* bit reader */
    const u8 *p;
    const u8 *end;
    u32 bits;
    int nbits;
    int marker;        /* a marker was met: feed zeros until the caller syncs */
} jdec;

/* Zig-zag position -> natural (row-major) position (T.81 Figure A.6). */
static const u8 k_zz[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

/* c[x][u] = C(u)/2 * cos((2x+1)u pi/16) * 1024, C(0) = 1/sqrt(2). */
static const s16 k_idct[8][8] = {
    {362, 502, 473, 426, 362, 284, 196, 100},
    {362, 426, 196, -100, -362, -502, -473, -284},
    {362, 284, -196, -502, -362, 100, 473, 426},
    {362, 100, -473, -284, 362, 426, -196, -502},
    {362, -100, -473, 284, 362, -426, -196, 502},
    {362, -284, -196, 502, -362, -100, 473, -426},
    {362, -426, 196, 100, -362, 502, -473, 284},
    {362, -502, 473, -426, 362, -284, 196, -100},
};

static u32 be16(const u8 *p)
{
    return ((u32)p[0] << 8) | p[1];
}

/* ------------------------------------------------------------- Huffman -- */

static int huff_build(huff *t, const u8 *counts, const u8 *vals, u32 nvals)
{
    u32 code = 0;
    u32 k = 0;
    mos_memset(t, 0, sizeof(*t));
    if (nvals > 256) {
        return 0;
    }
    mos_memcpy(t->vals, vals, nvals);
    for (u32 len = 1; len <= 16; len++) {
        const u32 n = counts[len - 1];
        if (n == 0) {
            t->maxcode[len] = -1;
        } else {
            t->valptr[len] = (s32)k;
            t->mincode[len] = (s32)code;
            for (u32 i = 0; i < n; i++, k++, code++) {
                if (len <= 8) {
                    /* every 8-bit pattern starting with this code */
                    const u32 shift = 8 - len;
                    for (u32 f = 0; f < (1u << shift); f++) {
                        t->lut[(code << shift) | f] = (u16)((len << 8) | t->vals[k]);
                    }
                }
            }
            t->maxcode[len] = (s32)code - 1;
        }
        if (code > (1u << len)) {
            return 0;                       /* over-subscribed table */
        }
        code <<= 1;
    }
    t->maxcode[17] = 0x7FFFFFFF;            /* sentinel: stops the slow loop */
    t->present = 1;
    return k == nvals;
}

/* Keeps at least 16 bits in the buffer. Bytes are de-stuffed (FF 00 -> FF);
 * at any other FF xx (a marker) the reader stops and supplies zeros. */
static void fill(jdec *d)
{
    while (d->nbits <= 24) {
        u32 byte = 0;
        if (!d->marker && d->p < d->end) {
            byte = *d->p;
            if (byte == 0xFF) {
                const u32 next = d->p + 1 < d->end ? d->p[1] : 0xD9;
                if (next == 0x00) {
                    d->p += 2;
                } else {
                    d->marker = 1;          /* leave p on the marker */
                    byte = 0;
                }
            } else {
                d->p++;
            }
        }
        d->bits |= byte << (24 - d->nbits);
        d->nbits += 8;
    }
}

static u32 getbits(jdec *d, int n)
{
    if (n == 0) {
        return 0;
    }
    fill(d);
    const u32 v = d->bits >> (32 - n);
    d->bits <<= n;
    d->nbits -= n;
    return v;
}

/* Returns the symbol, or -1 for a code no table has. */
static int decode_sym(jdec *d, const huff *t)
{
    fill(d);
    const u32 e = t->lut[d->bits >> 24];
    if (e != 0) {
        const int len = (int)(e >> 8);
        d->bits <<= len;
        d->nbits -= len;
        return (int)(e & 0xFF);
    }
    /* Longer than 8 bits: T.81 F.2.2.3 DECODE, starting at length 9. */
    s32 code = (s32)(d->bits >> 23);        /* first 9 bits */
    int len = 9;
    while (len <= 16 && code > t->maxcode[len]) {
        code = (s32)(d->bits >> (31 - len));
        len++;
    }
    if (len > 16) {
        return -1;
    }
    d->bits <<= len;
    d->nbits -= len;
    const s32 idx = t->valptr[len] + code - t->mincode[len];
    if (idx < 0 || idx > 255) {
        return -1;
    }
    return t->vals[idx];
}

/* EXTEND (T.81 F.2.2.1): a size-s value to its signed meaning. */
static s32 extend(u32 v, int s)
{
    return v < (1u << (s - 1)) ? (s32)v - (s32)((1u << s) - 1) : (s32)v;
}

/* --------------------------------------------------------------- block -- */

static u8 clamp8(s32 v)
{
    return (u8)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

/* Decodes one 8x8 block into out (row stride `stride`). Returns 0 on a bad
 * code. */
static int decode_block(jdec *d, comp *c, u8 *out, u32 stride)
{
    s32 blk[64];
    const u16 *q = d->q[c->tq];
    mos_memset(blk, 0, sizeof(blk));

    int s = decode_sym(d, &d->dc[c->td]);
    if (s < 0 || s > 11) {
        return 0;
    }
    c->pred += s ? extend(getbits(d, s), s) : 0;
    blk[0] = c->pred * (s32)q[0];
    int last = 0;
    for (int k = 1; k < 64;) {
        const int rs = decode_sym(d, &d->ac[c->ta]);
        if (rs < 0) {
            return 0;
        }
        const int r = rs >> 4;
        s = rs & 15;
        if (s == 0) {
            if (r != 15) {
                break;                      /* EOB */
            }
            k += 16;                        /* ZRL */
            continue;
        }
        k += r;
        if (k > 63) {
            return 0;
        }
        s32 v = extend(getbits(d, s), s) * (s32)q[k];
        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        blk[k_zz[k]] = v;
        last = k;
        k++;
    }

    if (last == 0) {
        /* DC only: a flat block, f = F(0,0) * c0 * c0 (= F/8). */
        const s32 dcv = blk[0] >= 0 ? (blk[0] + 4) / 8 : -((-blk[0] + 4) / 8);
        const u8 v = clamp8(dcv + 128);
        for (int y = 0; y < 8; y++) {
            mos_memset(out + (u32)y * stride, v, 8);
        }
        return 1;
    }

    /* Rows: t[v][x] = sum_u c[x][u] F[v][u], kept at scale 16. */
    s32 t[64];
    for (int v = 0; v < 8; v++) {
        const s32 *F = blk + v * 8;
        for (int x = 0; x < 8; x++) {
            const s16 *cx = k_idct[x];
            s32 sum = 0;
            for (int u = 0; u < 8; u++) {
                sum += cx[u] * F[u];
            }
            t[v * 8 + x] = (sum + 32) >> 6;     /* 1024 -> 16 */
        }
    }
    /* Columns: f[y][x] = sum_v c[y][v] t[v][x]; scale 16 * 1024. */
    for (int y = 0; y < 8; y++) {
        const s16 *cy = k_idct[y];
        u8 *row = out + (u32)y * stride;
        for (int x = 0; x < 8; x++) {
            s32 sum = 0;
            for (int v = 0; v < 8; v++) {
                sum += cy[v] * t[v * 8 + x];
            }
            row[x] = clamp8(((sum + 8192) >> 14) + 128);
        }
    }
    return 1;
}

/* ------------------------------------------------------------- headers -- */

typedef struct {
    u32 w, h;
    int ok;
} jinfo;

int mre_jpeg_size(const u8 *data, u32 len, u32 *w, u32 *h)
{
    if (data == MOS_NULL || len < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        return 0;
    }
    u32 i = 2;
    while (i + 4 <= len) {
        if (data[i] != 0xFF) {
            return 0;
        }
        const u32 m = data[i + 1];
        if (m == 0xFF) {
            i++;
            continue;
        }
        const u32 l = be16(data + i + 2);
        if ((m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) && i + 9 <= len) {
            *h = be16(data + i + 5);
            *w = be16(data + i + 7);
            return *w > 0 && *h > 0;
        }
        if (m == 0xDA || m == 0xD9) {
            return 0;
        }
        i += 2 + l;
    }
    return 0;
}

u32 mre_jpeg_work_bytes(const u8 *data, u32 len)
{
    u32 w = 0, h = 0;
    if (!mre_jpeg_size(data, len, &w, &h)) {
        return 0;
    }
    /* Planes: at most 3 components, each at most (mcux * 16) x 16 bytes. */
    const u32 mcux = (w + 15) / 16;
    return (u32)sizeof(jdec) + 3u * mcux * 16u * 16u + 16u;   /* + alignment slack */
}

/* Parses tables and the frame header, stopping after SOS. */
static mcr_status parse_headers(jdec *d, const u8 *data, u32 len, const char **why)
{
    u32 i = 2;
    int have_frame = 0;
    while (i + 4 <= len) {
        if (data[i] != 0xFF) {
            *why = "JPEG: bad marker";
            return MCR_ERR_FORMAT;
        }
        const u32 m = data[i + 1];
        if (m == 0xFF) {
            i++;
            continue;
        }
        const u32 l = be16(data + i + 2);
        const u8 *s = data + i + 4;
        const u32 n = l >= 2 ? l - 2 : 0;
        if (i + 2 + l > len) {
            *why = "JPEG: truncated header";
            return MCR_ERR_FORMAT;
        }
        switch (m) {
        case 0xDB: {                        /* DQT */
            u32 k = 0;
            while (k < n) {
                const u32 pq = s[k] >> 4, tq = s[k] & 3;
                k++;
                for (u32 z = 0; z < 64; z++) {
                    if (pq) {
                        if (k + 2 > n) {
                            return MCR_ERR_FORMAT;
                        }
                        d->q[tq][z] = (u16)be16(s + k);
                        k += 2;
                    } else {
                        if (k >= n) {
                            return MCR_ERR_FORMAT;
                        }
                        d->q[tq][z] = s[k++];
                    }
                }
                d->qpresent[tq] = 1;
            }
            break;
        }
        case 0xC4: {                        /* DHT */
            u32 k = 0;
            while (k + 17 <= n) {
                const u32 tc = s[k] >> 4, th = s[k] & 3;
                const u8 *counts = s + k + 1;
                u32 total = 0;
                for (int c = 0; c < 16; c++) {
                    total += counts[c];
                }
                if (k + 17 + total > n || tc > 1 ||
                    !huff_build(tc ? &d->ac[th] : &d->dc[th], counts, s + k + 17, total)) {
                    *why = "JPEG: bad Huffman table";
                    return MCR_ERR_FORMAT;
                }
                k += 17 + total;
            }
            break;
        }
        case 0xDD:                          /* DRI */
            d->restart = n >= 2 ? be16(s) : 0;
            break;
        case 0xC0:
        case 0xC1: {                        /* SOF0 baseline / SOF1 extended */
            if (n < 6 || s[0] != 8) {
                *why = "JPEG: only 8-bit samples";
                return MCR_ERR_UNSUPPORTED;
            }
            d->h = be16(s + 1);
            d->w = be16(s + 3);
            d->ncomp = s[5];
            if (d->w == 0 || d->h == 0 || (d->ncomp != 1 && d->ncomp != 3) ||
                n < 6u + 3u * (u32)d->ncomp) {
                *why = "JPEG: only greyscale or 3-component YCbCr";
                return MCR_ERR_UNSUPPORTED;
            }
            for (int c = 0; c < d->ncomp; c++) {
                d->c[c].id = s[6 + 3 * c];
                d->c[c].h = (u8)(s[7 + 3 * c] >> 4);
                d->c[c].v = (u8)(s[7 + 3 * c] & 15);
                d->c[c].tq = (u8)(s[8 + 3 * c] & 3);
                if (d->ncomp == 1) {
                    d->c[c].h = d->c[c].v = 1;  /* one component: 1 block per MCU */
                }
                if (d->c[c].h < 1 || d->c[c].h > 2 || d->c[c].v < 1 || d->c[c].v > 2) {
                    *why = "JPEG: sampling factor above 2";
                    return MCR_ERR_UNSUPPORTED;
                }
            }
            have_frame = 1;
            break;
        }
        case 0xC2:
        case 0xC3:
        case 0xC5:
        case 0xC6:
        case 0xC7:
        case 0xC9:
        case 0xCA:
        case 0xCB:
        case 0xCD:
        case 0xCE:
        case 0xCF:
            *why = m == 0xC2 ? "JPEG: progressive not supported" : "JPEG: coding not supported";
            return MCR_ERR_UNSUPPORTED;
        case 0xDA: {                        /* SOS */
            if (!have_frame || n < 1 || s[0] != (u32)d->ncomp || n < 1u + 2u * s[0] + 3u) {
                *why = "JPEG: scan must carry every component";
                return MCR_ERR_UNSUPPORTED;
            }
            for (int k = 0; k < d->ncomp; k++) {
                const u8 id = s[1 + 2 * k];
                int found = 0;
                for (int c = 0; c < d->ncomp; c++) {
                    if (d->c[c].id == id) {
                        d->c[c].td = (u8)(s[2 + 2 * k] >> 4 & 3);
                        d->c[c].ta = (u8)(s[2 + 2 * k] & 3);
                        found = 1;
                    }
                }
                if (!found) {
                    return MCR_ERR_FORMAT;
                }
            }
            d->p = data + i + 2 + l;
            return MCR_OK;
        }
        case 0xD9:
            *why = "JPEG: no image data";
            return MCR_ERR_FORMAT;
        default:                            /* APPn, COM, ...: skipped */
            break;
        }
        i += 2 + l;
    }
    *why = "JPEG: truncated";
    return MCR_ERR_FORMAT;
}

/* Skips to the next RSTn marker and resets the decoder state. */
static int restart(jdec *d)
{
    d->bits = 0;
    d->nbits = 0;
    d->marker = 0;
    while (d->p + 1 < d->end) {
        if (d->p[0] == 0xFF && d->p[1] >= 0xD0 && d->p[1] <= 0xD7) {
            d->p += 2;
            for (int c = 0; c < d->ncomp; c++) {
                d->c[c].pred = 0;
            }
            return 1;
        }
        d->p++;
    }
    return 0;
}

mcr_status mre_jpeg_decode(const u8 *data, u32 len, u8 *work, u32 work_bytes,
                           mre_jpeg_sink sink, void *ctx, const char **why)
{
    const char *dummy;
    if (why == MOS_NULL) {
        why = &dummy;
    }
    *why = "";
    if (data == MOS_NULL || work == MOS_NULL || sink == MOS_NULL || work_bytes < sizeof(jdec) + 8u ||
        len < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        *why = "JPEG: bad arguments";
        return MCR_ERR_ARG;
    }
    /* The state holds pointers: align it to 8 (the work block has slack). */
    const u32 skew = (u32)(((size_t)work + 7u) & ~(size_t)7u) - (u32)(size_t)work;
    work += skew;
    work_bytes -= skew;
    jdec *d = (jdec *)(void *)work;
    mos_memset(d, 0, sizeof(*d));
    d->end = data + len;
    mcr_status st = parse_headers(d, data, len, why);
    if (st != MCR_OK) {
        return st;
    }
    for (int c = 0; c < d->ncomp; c++) {
        if (!d->qpresent[d->c[c].tq] || !d->dc[d->c[c].td].present || !d->ac[d->c[c].ta].present) {
            *why = "JPEG: missing table";
            return MCR_ERR_FORMAT;
        }
        d->hmax = d->c[c].h > d->hmax ? d->c[c].h : d->hmax;
        d->vmax = d->c[c].v > d->vmax ? d->c[c].v : d->vmax;
    }
    d->mcux = (d->w + 8 * d->hmax - 1) / (8 * d->hmax);
    d->mcuy = (d->h + 8 * d->vmax - 1) / (8 * d->vmax);

    /* One row of MCUs per component, after the state, 4-byte aligned. */
    u8 *mem = work + ((sizeof(jdec) + 3u) & ~3u);
    u32 need = (u32)((sizeof(jdec) + 3u) & ~3u);
    for (int c = 0; c < d->ncomp; c++) {
        d->c[c].stride = d->mcux * d->c[c].h * 8u;
        d->c[c].plane = mem;
        mem += d->c[c].stride * d->c[c].v * 8u;
        need += d->c[c].stride * d->c[c].v * 8u;
    }
    if (need > work_bytes) {
        *why = "JPEG: work buffer too small";
        return MCR_ERR_ARG;
    }

    u32 todo = d->restart;
    for (u32 my = 0; my < d->mcuy; my++) {
        for (u32 mx = 0; mx < d->mcux; mx++) {
            if (d->restart != 0) {
                if (todo == 0) {
                    if (!restart(d)) {
                        *why = "JPEG: missing restart marker";
                        return MCR_ERR_FORMAT;
                    }
                    todo = d->restart;
                }
                todo--;
            }
            for (int c = 0; c < d->ncomp; c++) {
                comp *cp = &d->c[c];
                for (u32 by = 0; by < cp->v; by++) {
                    for (u32 bx = 0; bx < cp->h; bx++) {
                        u8 *out = cp->plane + by * 8u * cp->stride + (mx * cp->h + bx) * 8u;
                        if (!decode_block(d, cp, out, cp->stride)) {
                            *why = "JPEG: corrupt data";
                            return MCR_ERR_FORMAT;
                        }
                    }
                }
            }
        }
        /* Colour-convert this MCU row; chroma is replicated (nearest). */
        const u32 y0 = my * 8u * d->vmax;
        for (u32 yy = 0; yy < 8u * d->vmax && y0 + yy < d->h; yy++) {
            for (u32 x = 0; x < d->w; x++) {
                const comp *c0 = &d->c[0];
                const s32 Y = c0->plane[(yy * c0->v / d->vmax) * c0->stride + x * c0->h / d->hmax];
                if (d->ncomp == 1) {
                    sink(ctx, x, y0 + yy, (u8)Y, (u8)Y, (u8)Y, 255);
                    continue;
                }
                const comp *c1 = &d->c[1];
                const comp *c2 = &d->c[2];
                const s32 cb = (s32)c1->plane[(yy * c1->v / d->vmax) * c1->stride + x * c1->h / d->hmax] - 128;
                const s32 cr = (s32)c2->plane[(yy * c2->v / d->vmax) * c2->stride + x * c2->h / d->hmax] - 128;
                /* JFIF: R = Y + 1.402 Cr, G = Y - 0.344136 Cb - 0.714136 Cr,
                 * B = Y + 1.772 Cb, at scale 65536. */
                const s32 base = (Y << 16) + 32768;
                sink(ctx, x, y0 + yy, clamp8((base + 91881 * cr) >> 16),
                     clamp8((base - 22554 * cb - 46802 * cr) >> 16), clamp8((base + 116130 * cb) >> 16),
                     255);
            }
        }
    }
    return MCR_OK;
}
