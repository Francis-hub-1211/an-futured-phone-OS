/* Francis's OS - MRE image decoding (PNG, GIF, BMP).
 *
 * vm_graphic_load_image / draw_image_from_memory hand over a compressed image
 * in guest memory. The decoders here turn it into pixels with an alpha value
 * and pass each one to a sink: drawing (blend into a layer) or a canvas.
 *
 *   PNG  every colour type, depths 1-16, tRNS, all IDAT chunks gathered (a
 *        file may split IDAT anywhere), five filters. Not interlaced.
 *   GIF  87a/89a, first frame: global/local palette, graphic control
 *        extension transparency, LZW, interlace. Later frames are ignored.
 *   BMP  uncompressed 24/32-bit, 16-bit 565, 8/4/1-bit palette, both row orders.
 *   JPEG baseline/extended 8-bit, greyscale or YCbCr (mre_jpeg.c); progressive
 *        and others are refused with a named reason.
 *
 * In a canvas, a transparent pixel is written as the key colour (magenta
 * 0xF81F) and the canvas's transparent colour is set to it, so vm_graphic_blt
 * skips it. Scratch memory comes from the guest heap and is reused.
 */
#include "mre_internal.h"
#include "mcr_inflate.h"
#include "mre_jpeg.h"

typedef void (*img_sink)(void *ctx, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a);

static u32 be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

static u32 le16(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8);
}

static u32 le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* Two reusable scratch blocks in guest heap memory. */
static u8 *scratch(mre_runtime *rt, int which, u32 bytes)
{
    u32 *addr = which ? &rt->img_scratch2 : &rt->img_scratch;
    u32 *size = which ? &rt->img_scratch2_bytes : &rt->img_scratch_bytes;
    if (*addr != 0 && *size >= bytes) {
        return mcr_arm_region_rw(&rt->cpu, *addr, bytes);
    }
    if (*addr != 0) {
        mre_mem_free(rt, *addr);
        *addr = 0;
        *size = 0;
    }
    *addr = mre_mem_alloc(rt, bytes);
    if (*addr == 0) {
        return MOS_NULL;
    }
    *size = bytes;
    return mcr_arm_region_rw(&rt->cpu, *addr, bytes);
}

/* ------------------------------------------------------------------- PNG -- */

static int paeth(int a, int b, int c)
{
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) {
        return a;
    }
    return pb <= pc ? b : c;
}

static void unfilter(u8 *raw, u32 rows, u32 row_bytes, u32 bpp)
{
    u32 y;
    for (y = 0; y < rows; y++) {
        u8 *row = raw + y * (row_bytes + 1u);
        const u8 type = row[0];
        u8 *cur = row + 1;
        const u8 *prev = (y == 0) ? MOS_NULL : raw + (y - 1u) * (row_bytes + 1u) + 1u;
        u32 i;
        for (i = 0; i < row_bytes; i++) {
            const int a = (i >= bpp) ? cur[i - bpp] : 0;
            const int b = prev != MOS_NULL ? prev[i] : 0;
            const int c = (prev != MOS_NULL && i >= bpp) ? prev[i - bpp] : 0;
            switch (type) {
            case 1: cur[i] = (u8)(cur[i] + a); break;
            case 2: cur[i] = (u8)(cur[i] + b); break;
            case 3: cur[i] = (u8)(cur[i] + ((a + b) >> 1)); break;
            case 4: cur[i] = (u8)(cur[i] + paeth(a, b, c)); break;
            default: break;
            }
        }
    }
}

static u32 sample(const u8 *row, u32 index, u32 depth)
{
    if (depth == 8) {
        return row[index];
    }
    if (depth == 16) {
        return ((u32)row[index * 2u] << 8) | row[index * 2u + 1u];
    }
    {
        const u32 per = 8u / depth;
        const u32 shift = 8u - depth * (index % per + 1u);
        return (row[index / per] >> shift) & ((1u << depth) - 1u);
    }
}

static u8 to8(u32 v, u32 depth)
{
    switch (depth) {
    case 1: return v ? 255 : 0;
    case 2: return (u8)(v * 85u);
    case 4: return (u8)(v * 17u);
    case 16: return (u8)(v >> 8);
    default: return (u8)v;
    }
}

typedef struct {
    u32 w, h, depth, ctype;
    const u8 *plte;
    u32 plte_len;
    const u8 *trns;
    u32 trns_len;
    u32 idat_total;
} png_info;

static int png_scan(const u8 *png, u32 len, png_info *info)
{
    u32 pos = 8;
    if (len < 33u || png[0] != 0x89 || png[1] != 'P' || png[2] != 'N' || png[3] != 'G') {
        return 0;
    }
    info->w = info->h = info->depth = info->ctype = 0;
    info->plte = info->trns = MOS_NULL;
    info->plte_len = info->trns_len = info->idat_total = 0;
    while (pos + 12u <= len) {
        const u32 clen = be32(png + pos);
        const u8 *t = png + pos + 4u;
        const u8 *d = png + pos + 8u;
        if (clen > len || pos + 12u + clen > len) {
            break;
        }
        if (t[0] == 'I' && t[1] == 'H' && t[2] == 'D' && t[3] == 'R' && clen >= 13u) {
            info->w = be32(d);
            info->h = be32(d + 4);
            info->depth = d[8];
            info->ctype = d[9];
            if (d[10] != 0 || d[11] != 0 || d[12] != 0) {
                return 0;                       /* compression/filter/interlace */
            }
        } else if (t[0] == 'P' && t[1] == 'L' && t[2] == 'T' && t[3] == 'E') {
            info->plte = d;
            info->plte_len = clen;
        } else if (t[0] == 't' && t[1] == 'R' && t[2] == 'N' && t[3] == 'S') {
            info->trns = d;
            info->trns_len = clen;
        } else if (t[0] == 'I' && t[1] == 'D' && t[2] == 'A' && t[3] == 'T') {
            info->idat_total += clen;
        } else if (t[0] == 'I' && t[1] == 'E' && t[2] == 'N' && t[3] == 'D') {
            break;
        }
        pos += 12u + clen;
    }
    if (info->w == 0 || info->h == 0 || info->w > 2048u || info->h > 2048u ||
        info->idat_total == 0) {
        return 0;
    }
    return 1;
}

static mcr_status png_decode(mre_runtime *rt, const u8 *png, u32 len, img_sink sink, void *ctx)
{
    png_info in;
    u32 channels;
    u32 row_bytes, raw_size, out_len = 0, pos = 8, got = 0, y;
    u8 *raw;
    u8 *z;
    if (!png_scan(png, len, &in)) {
        return MCR_ERR_FORMAT;
    }
    switch (in.ctype) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: return MCR_ERR_UNSUPPORTED;
    }
    row_bytes = (in.w * channels * in.depth + 7u) / 8u;
    raw_size = (row_bytes + 1u) * in.h;
    z = scratch(rt, 1, in.idat_total);
    raw = scratch(rt, 0, raw_size);
    if (z == MOS_NULL || raw == MOS_NULL) {
        return MCR_ERR_NO_MEM;
    }
    /* raw may have moved z: fetch z again after both are claimed */
    z = mcr_arm_region_rw(&rt->cpu, rt->img_scratch2, in.idat_total);
    while (pos + 12u <= len) {
        const u32 clen = be32(png + pos);
        const u8 *t = png + pos + 4u;
        if (clen > len || pos + 12u + clen > len) {
            break;
        }
        if (t[0] == 'I' && t[1] == 'D' && t[2] == 'A' && t[3] == 'T') {
            u32 k;
            for (k = 0; k < clen; k++) {
                z[got + k] = png[pos + 8u + k];
            }
            got += clen;
        }
        pos += 12u + clen;
    }
    if (mcr_inflate_zlib(z, got, raw, raw_size, &out_len, MOS_NULL) != MCR_OK && out_len == 0) {
        return MCR_ERR_FORMAT;
    }
    unfilter(raw, in.h, row_bytes, (channels * in.depth + 7u) / 8u);
    for (y = 0; y < in.h; y++) {
        const u8 *row = raw + y * (row_bytes + 1u) + 1u;
        u32 x;
        for (x = 0; x < in.w; x++) {
            u8 r = 0, g = 0, b = 0, a = 255;
            if (in.ctype == 3) {
                const u32 idx = sample(row, x, in.depth);
                if (idx * 3u + 3u <= in.plte_len) {
                    r = in.plte[idx * 3u];
                    g = in.plte[idx * 3u + 1u];
                    b = in.plte[idx * 3u + 2u];
                }
                if (in.trns != MOS_NULL && idx < in.trns_len) {
                    a = in.trns[idx];
                }
            } else if (in.ctype == 0 || in.ctype == 4) {
                const u32 v = sample(row, x * channels, in.depth);
                r = g = b = to8(v, in.depth);
                if (in.ctype == 4) {
                    a = to8(sample(row, x * channels + 1u, in.depth), in.depth);
                } else if (in.trns != MOS_NULL && in.trns_len >= 2u &&
                           v == (((u32)in.trns[0] << 8) | in.trns[1])) {
                    a = 0;
                }
            } else {
                const u32 vr = sample(row, x * channels, in.depth);
                const u32 vg = sample(row, x * channels + 1u, in.depth);
                const u32 vb = sample(row, x * channels + 2u, in.depth);
                r = to8(vr, in.depth);
                g = to8(vg, in.depth);
                b = to8(vb, in.depth);
                if (in.ctype == 6) {
                    a = to8(sample(row, x * channels + 3u, in.depth), in.depth);
                } else if (in.trns != MOS_NULL && in.trns_len >= 6u &&
                           vr == (((u32)in.trns[0] << 8) | in.trns[1]) &&
                           vg == (((u32)in.trns[2] << 8) | in.trns[3]) &&
                           vb == (((u32)in.trns[4] << 8) | in.trns[5])) {
                    a = 0;
                }
            }
            sink(ctx, x, y, r, g, b, a);
        }
    }
    return MCR_OK;
}

/* ------------------------------------------------------------------- GIF -- */

static int gif_size(const u8 *g, u32 len, u32 *w, u32 *h)
{
    if (len < 13u || g[0] != 'G' || g[1] != 'I' || g[2] != 'F') {
        return 0;
    }
    *w = le16(g + 6);
    *h = le16(g + 8);
    return *w != 0 && *h != 0;
}

/* LZW decode of one image's sub-blocks into idx[w*h]. Returns pixels made. */
static u32 gif_lzw(const u8 *data, u32 dlen, u32 min_code, u8 *idx, u32 npix,
                   u16 *prefix, u8 *suffix, u8 *stack)
{
    const u32 clear = 1u << min_code;
    const u32 eoi = clear + 1u;
    u32 code_size = min_code + 1u;
    u32 next = clear + 2u;
    u32 old = 0xFFFFu;
    u8 first = 0;
    u32 bits = 0, nbits = 0, pos = 0, out = 0;
    u32 i;
    if (min_code < 2u || min_code > 8u) {
        return 0;
    }
    for (i = 0; i < clear; i++) {
        prefix[i] = 0xFFFFu;
        suffix[i] = (u8)i;
    }
    while (out < npix) {
        u32 code, in;
        u32 sp = 0;
        while (nbits < code_size) {
            if (pos >= dlen) {
                return out;
            }
            bits |= (u32)data[pos++] << nbits;
            nbits += 8u;
        }
        code = bits & ((1u << code_size) - 1u);
        bits >>= code_size;
        nbits -= code_size;
        if (code == clear) {
            code_size = min_code + 1u;
            next = clear + 2u;
            old = 0xFFFFu;
            continue;
        }
        if (code == eoi) {
            break;
        }
        if (old == 0xFFFFu) {
            if (code >= clear) {
                return out;
            }
            idx[out++] = (u8)code;
            old = code;
            first = (u8)code;
            continue;
        }
        in = code;
        if (code >= next) {
            stack[sp++] = first;
            code = old;
        }
        while (code >= clear && sp < 4096u) {
            if (code >= 4096u || prefix[code] == 0xFFFFu) {
                return out;
            }
            stack[sp++] = suffix[code];
            code = prefix[code];
        }
        stack[sp++] = (u8)code;
        first = (u8)code;
        while (sp > 0 && out < npix) {
            idx[out++] = stack[--sp];
        }
        if (next < 4096u) {
            prefix[next] = (u16)old;
            suffix[next] = first;
            next++;
            if (next == (1u << code_size) && code_size < 12u) {
                code_size++;
            }
        }
        old = in;
    }
    return out;
}

static mcr_status gif_decode(mre_runtime *rt, const u8 *g, u32 len, img_sink sink, void *ctx)
{
    u32 w, h, pos;
    const u8 *gct = MOS_NULL;
    u32 gct_n = 0;
    s32 trans = -1;
    if (!gif_size(g, len, &w, &h)) {
        return MCR_ERR_FORMAT;
    }
    if (g[10] & 0x80u) {
        gct = g + 13;
        gct_n = 1u << ((g[10] & 7u) + 1u);
    }
    pos = 13u + gct_n * 3u;
    while (pos < len) {
        const u8 tag = g[pos];
        if (tag == 0x21u) {                         /* extension */
            const u8 label = pos + 1u < len ? g[pos + 1u] : 0;
            pos += 2u;
            if (label == 0xF9u && pos + 5u < len && g[pos] >= 4u) {
                if (g[pos + 1u] & 1u) {
                    trans = g[pos + 4u];
                }
            }
            while (pos < len && g[pos] != 0) {
                pos += 1u + g[pos];
            }
            pos++;
        } else if (tag == 0x2Cu) {                  /* image descriptor */
            u32 ix, iy, iw, ih, npix, dlen = 0, p2, k, row;
            const u8 *ct = gct;
            u32 ct_n = gct_n;
            int interlaced;
            u8 *buf;
            u8 *codes;
            u16 *prefix;
            u8 *suffix;
            u8 *stack;
            u32 min_code;
            if (pos + 10u > len) {
                return MCR_ERR_FORMAT;
            }
            ix = le16(g + pos + 1u);
            iy = le16(g + pos + 3u);
            iw = le16(g + pos + 5u);
            ih = le16(g + pos + 7u);
            interlaced = (g[pos + 9u] & 0x40u) != 0;
            if (g[pos + 9u] & 0x80u) {
                ct = g + pos + 10u;
                ct_n = 1u << ((g[pos + 9u] & 7u) + 1u);
                pos += ct_n * 3u;
            }
            pos += 10u;
            if (pos >= len || iw == 0 || ih == 0 || iw > 2048u || ih > 2048u) {
                return MCR_ERR_FORMAT;
            }
            min_code = g[pos++];
            /* gather the sub-blocks, measure first */
            p2 = pos;
            while (p2 < len && g[p2] != 0) {
                dlen += g[p2];
                p2 += 1u + g[p2];
            }
            npix = iw * ih;
            /* one scratch block: indices | codes | prefix | suffix | stack */
            buf = scratch(rt, 1, npix + dlen + 4096u * 2u + 4096u + 4100u + 8u);
            if (buf == MOS_NULL) {
                return MCR_ERR_NO_MEM;
            }
            codes = buf + npix;
            prefix = (u16 *)(void *)(codes + dlen + ((4u - ((npix + dlen) & 3u)) & 3u));
            suffix = (u8 *)(prefix + 4096);
            stack = suffix + 4096;
            {
                u32 q = pos, o = 0;
                while (q < len && g[q] != 0) {
                    const u32 n = g[q];
                    for (k = 0; k < n && q + 1u + k < len; k++) {
                        codes[o++] = g[q + 1u + k];
                    }
                    q += 1u + n;
                }
            }
            for (k = 0; k < npix; k++) {
                buf[k] = (u8)(trans >= 0 ? trans : 0);
            }
            gif_lzw(codes, dlen, min_code, buf, npix, prefix, suffix, stack);
            /* background outside the frame is transparent */
            for (row = 0; row < h; row++) {
                u32 x;
                for (x = 0; x < w; x++) {
                    if (x < ix || x >= ix + iw || row < iy || row >= iy + ih) {
                        sink(ctx, x, row, 0, 0, 0, 0);
                    }
                }
            }
            for (row = 0; row < ih; row++) {
                u32 src_row = row;
                u32 x;
                if (interlaced) {
                    /* rows were stored in 4 passes: 0,8,.. 4,12,.. 2,6,.. 1,3,.. */
                    const u32 p1 = (ih + 7u) / 8u, pp2 = (ih + 3u) / 8u, p3 = (ih + 1u) / 4u;
                    if ((row & 7u) == 0) src_row = row / 8u;
                    else if ((row & 7u) == 4u) src_row = p1 + row / 8u;
                    else if ((row & 3u) == 2u) src_row = p1 + pp2 + row / 4u;
                    else src_row = p1 + pp2 + p3 + row / 2u;
                }
                for (x = 0; x < iw; x++) {
                    const u32 v = buf[src_row * iw + x];
                    if ((s32)v == trans || ct == MOS_NULL || v >= ct_n) {
                        sink(ctx, ix + x, iy + row, 0, 0, 0, 0);
                    } else {
                        sink(ctx, ix + x, iy + row, ct[v * 3u], ct[v * 3u + 1u], ct[v * 3u + 2u], 255);
                    }
                }
            }
            return MCR_OK;
        } else {
            break;                                   /* trailer or junk */
        }
    }
    return MCR_ERR_FORMAT;
}

/* ------------------------------------------------------------------- BMP -- */

static int bmp_size(const u8 *b, u32 len, u32 *w, u32 *h)
{
    s32 hh;
    if (len < 54u || b[0] != 'B' || b[1] != 'M') {
        return 0;
    }
    *w = le32(b + 18);
    hh = (s32)le32(b + 22);
    *h = (u32)(hh < 0 ? -hh : hh);
    return *w != 0 && *h != 0 && *w <= 2048u && *h <= 2048u;
}

static mcr_status bmp_decode(const u8 *b, u32 len, img_sink sink, void *ctx)
{
    u32 w, h, y;
    const u32 off = le32(b + 10);
    const u32 hdr = le32(b + 14);
    const s32 hh = (s32)le32(b + 22);
    const u32 bpp = le16(b + 28);
    const u32 comp = le32(b + 30);
    const u8 *pal = b + 14 + hdr;
    u32 stride;
    if (!bmp_size(b, len, &w, &h)) {
        return MCR_ERR_FORMAT;
    }
    if (comp != 0 && comp != 3u) {
        return MCR_ERR_UNSUPPORTED;               /* RLE */
    }
    stride = ((w * bpp + 31u) / 32u) * 4u;
    if (off + stride * h > len) {
        return MCR_ERR_FORMAT;
    }
    for (y = 0; y < h; y++) {
        const u8 *row = b + off + (hh < 0 ? y : h - 1u - y) * stride;
        u32 x;
        for (x = 0; x < w; x++) {
            u8 r = 0, g = 0, bl = 0;
            if (bpp == 24u || bpp == 32u) {
                const u8 *p = row + x * (bpp / 8u);
                bl = p[0]; g = p[1]; r = p[2];
            } else if (bpp == 16u) {
                const u32 v = le16(row + x * 2u);
                r = (u8)(((v >> 11) & 31u) * 255u / 31u);
                g = (u8)(((v >> 5) & 63u) * 255u / 63u);
                bl = (u8)((v & 31u) * 255u / 31u);
            } else if (bpp == 8u || bpp == 4u || bpp == 1u) {
                const u32 i = bpp == 8u ? row[x] :
                              bpp == 4u ? ((row[x / 2u] >> ((x & 1u) ? 0 : 4)) & 15u) :
                              ((row[x / 8u] >> (7u - (x & 7u))) & 1u);
                if (14u + hdr + i * 4u + 3u < off) {
                    bl = pal[i * 4u]; g = pal[i * 4u + 1u]; r = pal[i * 4u + 2u];
                }
            } else {
                return MCR_ERR_UNSUPPORTED;
            }
            sink(ctx, x, y, r, g, bl, 255);
        }
    }
    return MCR_OK;
}

/* ----------------------------------------------------------------- common -- */

static const u8 *guest_bytes(mre_runtime *rt, u32 addr, u32 len)
{
    if (addr == 0 || len < 8u || len > 4u * 1024u * 1024u) {
        return MOS_NULL;
    }
    return mcr_arm_region_of(&rt->cpu, addr, len);
}

int mre_img_size(mre_runtime *rt, u32 addr, u32 len, u32 *w, u32 *h)
{
    const u8 *d = guest_bytes(rt, addr, len);
    png_info pi;
    if (d == MOS_NULL) {
        return 0;
    }
    if (png_scan(d, len, &pi)) {
        *w = pi.w;
        *h = pi.h;
        return 1;
    }
    return gif_size(d, len, w, h) || bmp_size(d, len, w, h) || mre_jpeg_size(d, len, w, h);
}

static mcr_status decode(mre_runtime *rt, const u8 *d, u32 len, img_sink sink, void *ctx)
{
    /* The decoders may claim scratch memory, which never moves `d`: d points
     * at the app's own buffer, not at scratch. */
    if (d[0] == 0x89 && d[1] == 'P') {
        return png_decode(rt, d, len, sink, ctx);
    }
    if (d[0] == 'G' && d[1] == 'I' && d[2] == 'F') {
        return gif_decode(rt, d, len, sink, ctx);
    }
    if (d[0] == 'B' && d[1] == 'M') {
        return bmp_decode(d, len, sink, ctx);
    }
    if (d[0] == 0xFF && d[1] == 0xD8) {
        const u32 need = mre_jpeg_work_bytes(d, len);
        u8 *work = need != 0 ? scratch(rt, 1, need) : MOS_NULL;
        const char *why = "";
        if (work == MOS_NULL) {
            return need != 0 ? MCR_ERR_ARG : MCR_ERR_FORMAT;
        }
        return mre_jpeg_decode(d, len, work, need, sink, ctx, &why);
    }
    return MCR_ERR_UNSUPPORTED;
}

typedef struct {
    mre_runtime *rt;
    mre_surf s;
    int ox, oy;
    u32 sw, sh, dw, dh;         /* source/target size for scaling (draw) */
} draw_ctx;

static void draw_sink(void *vctx, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a)
{
    draw_ctx *c = (draw_ctx *)vctx;
    if (c->dw != 0 && (c->dw != c->sw || c->dh != c->sh)) {
        /* nearest-neighbour scale: this source pixel covers a target block */
        const u32 tx0 = x * c->dw / c->sw, tx1 = (x + 1u) * c->dw / c->sw;
        const u32 ty0 = y * c->dh / c->sh, ty1 = (y + 1u) * c->dh / c->sh;
        u32 tx, ty;
        for (ty = ty0; ty < ty1; ty++) {
            for (tx = tx0; tx < tx1; tx++) {
                mre_gfx_blend(c->rt, &c->s, c->ox + (int)tx, c->oy + (int)ty, r, g, b, a);
            }
        }
        return;
    }
    mre_gfx_blend(c->rt, &c->s, c->ox + (int)x, c->oy + (int)y, r, g, b, a);
}

/* Draws the image at (x, y) of surface s; dw/dh 0 = natural size. */
mcr_status mre_img_draw_to(mre_runtime *rt, const mre_surf *s, u32 addr, u32 len,
                           int x, int y, u32 dw, u32 dh)
{
    const u8 *d = guest_bytes(rt, addr, len);
    draw_ctx c;
    mcr_status st;
    u32 w = 0, h = 0;
    if (d == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (!mre_img_size(rt, addr, len, &w, &h)) {
        rt->gfx.images_refused++;
        return MCR_ERR_UNSUPPORTED;
    }
    c.rt = rt;
    c.s = *s;
    c.ox = x;
    c.oy = y;
    c.sw = w;
    c.sh = h;
    c.dw = dw;
    c.dh = dh;
    st = decode(rt, d, len, draw_sink, &c);
    if (st == MCR_OK) {
        rt->gfx.images++;
        rt->gfx.last_image_w = w;
        rt->gfx.last_image_h = h;
    } else {
        rt->gfx.images_refused++;
    }
    return st;
}

typedef struct {
    u16 *px;
    u32 w;
    u32 key;
    u32 transparent;
} canvas_ctx;

static void canvas_sink(void *vctx, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a)
{
    canvas_ctx *c = (canvas_ctx *)vctx;
    u16 v;
    if (a < 128u) {
        v = (u16)c->key;
        c->transparent++;
    } else {
        /* Opaque magenta stays magenta: MRE games paint sprite backgrounds
         * in 0xF81F and then name it with vm_graphic_canvas_set_trans_color. */
        v = (u16)(((u16)(r >> 3) << 11) | ((u16)(g >> 2) << 5) | (u16)(b >> 3));
    }
    c->px[y * c->w + x] = v;
}

/* Decodes into a new canvas; returns the canvas handle or 0. dw/dh resize. */
u32 mre_img_load_canvas(mre_runtime *rt, u32 addr, u32 len, u32 dw, u32 dh)
{
    const u8 *d = guest_bytes(rt, addr, len);
    u32 w = 0, h = 0, cv;
    canvas_ctx c;
    mre_canvas *canvas;
    if (d == MOS_NULL || !mre_img_size(rt, addr, len, &w, &h)) {
        rt->gfx.images_refused++;
        return 0;
    }
    cv = mre_gfx_create_canvas(rt, w, h);
    if (cv == 0) {
        return 0;
    }
    /* creating the canvas may have moved nothing the decoder reads: d is the
     * app's buffer. Fetch the pixel pointer only now. */
    canvas = mre_gfx_canvas_by_handle(rt, cv);
    c.px = (u16 *)(void *)mcr_arm_region_rw(&rt->cpu, cv + MRE_CANVAS_HDR, w * h * 2u);
    c.w = w;
    c.key = rt->gfx.key_color;
    c.transparent = 0;
    if (c.px == MOS_NULL || decode(rt, d, len, canvas_sink, &c) != MCR_OK) {
        mre_gfx_release_canvas(rt, cv);
        rt->gfx.images_refused++;
        return 0;
    }
    if (c.transparent != 0) {
        mre_gfx_canvas_set_trans(rt, canvas, (s32)c.key);
    }
    rt->gfx.images++;
    rt->gfx.last_image_w = w;
    rt->gfx.last_image_h = h;
    if (dw != 0 && dh != 0 && (dw != w || dh != h)) {
        /* nearest-neighbour resize into a second canvas */
        const u32 cv2 = mre_gfx_create_canvas(rt, dw, dh);
        mre_canvas *c2 = cv2 ? mre_gfx_canvas_by_handle(rt, cv2) : MOS_NULL;
        const u16 *src = (const u16 *)(const void *)mcr_arm_region_of(&rt->cpu, cv + MRE_CANVAS_HDR, w * h * 2u);
        u16 *dst = cv2 ? (u16 *)(void *)mcr_arm_region_rw(&rt->cpu, cv2 + MRE_CANVAS_HDR, dw * dh * 2u) : MOS_NULL;
        u32 x, y;
        if (c2 == MOS_NULL || src == MOS_NULL || dst == MOS_NULL) {
            return cv;
        }
        for (y = 0; y < dh; y++) {
            for (x = 0; x < dw; x++) {
                dst[y * dw + x] = src[(y * h / dh) * w + x * w / dw];
            }
        }
        if (c.transparent != 0) {
            mre_gfx_canvas_set_trans(rt, c2, (s32)c.key);
        }
        mre_gfx_release_canvas(rt, cv);
        return cv2;
    }
    return cv;
}
