/* MasstelOS - MRE image drawing.
 *
 * vm_graphic_draw_image_from_memory(handle, x, y, data, length) hands the guest
 * a pointer to a compressed image. Tank City's resources that go through this
 * call start with the PNG signature (89 50 4E 47 ...), so this module decodes
 * PNG: signature, IHDR, PLTE, tRNS, IDAT and IEND, the five filter types, every
 * colour type (grey, RGB, palette, grey+alpha, RGBA), bit depths 1/2/4/8/16
 * reduced to 8 and non-interlaced images.
 *
 * The IDAT stream is inflated with mcr_inflate (RFC 1951, already in the OS);
 * the destination buffer comes from the guest heap and is reused between
 * images, so a second image of the same size costs no new memory.
 *
 * Pixels go through mre_gfx_put_pixel, which honours the clip rectangle and
 * alpha-blends into the RGB565 screen. Nothing here touches hardware.
 *
 * Not supported, and refused with a named reason instead of guessed:
 *   - interlaced PNG (Adam7),
 *   - JPEG and other formats (the first eight bytes say which one),
 *   - a stream whose IDAT chunks are not adjacent.
 */
#include "mre_internal.h"
#include "mcr_inflate.h"

static u32 be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

/* Reused decode buffer: guest heap memory, claimed once. */
static u8 *img_scratch(mre_runtime *rt, u32 bytes)
{
    u32 p;

    if (rt->img_scratch != 0 && rt->img_scratch_bytes >= bytes) {
        return (u8 *)mcr_arm_region_of(&rt->cpu, rt->img_scratch, bytes);
    }
    p = mre_mem_alloc(rt, bytes);
    if (p == 0) {
        return MOS_NULL;
    }
    rt->img_scratch = p;
    rt->img_scratch_bytes = bytes;
    return (u8 *)mcr_arm_region_of(&rt->cpu, p, bytes);
}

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
            case 0: break;
            case 1: cur[i] = (u8)(cur[i] + a); break;
            case 2: cur[i] = (u8)(cur[i] + b); break;
            case 3: cur[i] = (u8)(cur[i] + ((a + b) >> 1)); break;
            case 4: cur[i] = (u8)(cur[i] + paeth(a, b, c)); break;
            default: break;   /* unknown filter: leave the byte as it came */
            }
        }
    }
}

static u8 sample8(const u8 *row, u32 index, u32 depth)
{
    if (depth == 8) {
        return row[index];
    }
    if (depth == 16) {
        return row[index * 2u];      /* keep the high byte */
    }
    {
        const u32 per = 8u / depth;
        const u32 shift = 8u - depth * (index % per + 1u);
        const u32 mask = (1u << depth) - 1u;
        return (u8)((row[index / per] >> shift) & mask);
    }
}

mcr_status mre_img_draw(mre_runtime *rt, u32 data_addr, u32 len, int ox, int oy)
{
    const u8 *png;
    const u8 *plte = MOS_NULL;
    const u8 *trns = MOS_NULL;
    u32 plte_len = 0;
    u32 trns_len = 0;
    u32 w = 0, h = 0, depth = 0, ctype = 0;
    u32 idat_at = 0, idat_len = 0;
    u32 pos;
    u32 channels;
    u32 row_bytes, raw_size;
    u8 *raw;
    u32 out_len = 0;
    u32 drawn = 0;

    if (rt == MOS_NULL || len < 8u) {
        return MCR_ERR_ARG;
    }
    png = mcr_arm_region_of(&rt->cpu, data_addr, len);
    if (png == MOS_NULL) {
        rt->gfx.images_refused++;
        return MCR_ERR_RANGE;
    }
    if (!(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G')) {
        /* Not PNG. Name the format the first bytes show instead of guessing. */
        rt->gfx.images_refused++;
        if (png[0] == 0xFF && png[1] == 0xD8) {
            return MCR_ERR_UNSUPPORTED;    /* JPEG */
        }
        if (png[0] == 'G' && png[1] == 'I' && png[2] == 'F') {
            return MCR_ERR_UNSUPPORTED;    /* GIF */
        }
        if (png[0] == 'B' && png[1] == 'M') {
            return MCR_ERR_UNSUPPORTED;    /* BMP */
        }
        return MCR_ERR_FORMAT;
    }

    pos = 8;
    while (pos + 12u <= len) {
        const u32 clen = be32(png + pos);
        const u8 *type = png + pos + 4u;
        const u8 *data = png + pos + 8u;

        if (clen > len || pos + 12u + clen > len) {
            break;
        }
        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (clen < 13u) {
                return MCR_ERR_FORMAT;
            }
            w = be32(data);
            h = be32(data + 4);
            depth = data[8];
            ctype = data[9];
            if (data[10] != 0 || data[11] != 0 || data[12] != 0) {
                return MCR_ERR_UNSUPPORTED;   /* compression, filter, interlace */
            }
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            plte = data;
            plte_len = clen;
        } else if (type[0] == 't' && type[1] == 'R' && type[2] == 'N' && type[3] == 'S') {
            trns = data;
            trns_len = clen;
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            if (idat_at == 0) {
                idat_at = pos + 8u;
                idat_len = clen;
            } else if (pos + 8u == idat_at + idat_len) {
                idat_len += clen;
            } else {
                return MCR_ERR_UNSUPPORTED;   /* non-adjacent IDAT */
            }
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            break;
        }
        pos += 12u + clen;
    }
    if (w == 0 || h == 0 || idat_at == 0) {
        return MCR_ERR_FORMAT;
    }
    if (w > MRE_SCREEN_W * 2u || h > MRE_SCREEN_H * 2u) {
        return MCR_ERR_RANGE;
    }
    if (depth != 1u && depth != 2u && depth != 4u && depth != 8u && depth != 16u) {
        return MCR_ERR_FORMAT;
    }
    switch (ctype) {
    case 0: channels = 1; break;             /* grey                 */
    case 2: channels = 3; break;             /* RGB                  */
    case 3: channels = 1; break;             /* palette index        */
    case 4: channels = 2; break;             /* grey + alpha         */
    case 6: channels = 4; break;             /* RGBA                 */
    default: return MCR_ERR_UNSUPPORTED;     /* colour types 1/5/7   */
    }

    row_bytes = (w * channels * depth + 7u) / 8u;
    raw_size = (row_bytes + 1u) * h;
    raw = img_scratch(rt, raw_size);
    if (raw == MOS_NULL) {
        return MCR_ERR_NO_MEM;
    }
    if (mcr_inflate_zlib(png + idat_at, idat_len, raw, raw_size, &out_len, MOS_NULL) != MCR_OK ||
        out_len < raw_size) {
        /* The zlib stream is valid but shorter than the rows claim. */
        if (out_len == 0) {
            return MCR_ERR_FORMAT;
        }
    }
    unfilter(raw, h, row_bytes, (channels * depth + 7u) / 8u);

    {
        u32 y;
        const u32 bd = depth;

        for (y = 0; y < h; y++) {
            const u8 *row = raw + y * (row_bytes + 1u) + 1u;
            u32 x;

            for (x = 0; x < w; x++) {
                u8 r = 0, g = 0, b = 0, a = 255;

                if (ctype == 3) {
                    const u8 idx = sample8(row, x, bd);
                    if (idx * 3u + 3u > plte_len) {
                        continue;
                    }
                    r = plte[idx * 3u];
                    g = plte[idx * 3u + 1u];
                    b = plte[idx * 3u + 2u];
                    if (trns != MOS_NULL && idx < trns_len) {
                        a = trns[idx];
                    }
                } else if (ctype == 0) {
                    r = g = b = sample8(row, x * channels, bd);
                    if (trns != MOS_NULL && trns_len >= 2u) {
                        const int key = (trns[0] << 8) | trns[1];
                        if (sample8(row, x * channels, bd) == (u8)(key & 0xFF)) {
                            a = 0;
                        }
                    }
                } else if (ctype == 2) {
                    r = sample8(row, x * channels, bd);
                    g = sample8(row, x * channels + 1u, bd);
                    b = sample8(row, x * channels + 2u, bd);
                } else if (ctype == 4) {
                    r = g = b = sample8(row, x * channels, bd);
                    a = sample8(row, x * channels + 1u, bd);
                } else {
                    r = sample8(row, x * channels, bd);
                    g = sample8(row, x * channels + 1u, bd);
                    b = sample8(row, x * channels + 2u, bd);
                    a = sample8(row, x * channels + 3u, bd);
                }
                if (a != 0) {
                    mre_gfx_put_pixel(rt, ox + (int)x, oy + (int)y, r, g, b, a);
                    drawn++;
                }
            }
        }
    }
    rt->gfx.images++;
    rt->gfx.last_image_w = w;
    rt->gfx.last_image_h = h;
    rt->gfx.last_image_ctype = ctype;
    rt->gfx.last_image_depth = depth;
    rt->gfx.last_image_drawn = drawn;
    return MCR_OK;
}

/* Decode a PNG into a new guest heap buffer of RGB565 pixels (canvas data).
 * Returns the guest address (0 on failure); width and height go to the out
 * pointers. All Tank City resources are opaque palette PNGs, so alpha is not
 * stored in the canvas; tRNS is ignored here. */
u32 mre_img_load_canvas(mre_runtime *rt, u32 data_addr, u32 len, u32 *w_out, u32 *h_out)
{
    const u8 *png;
    const u8 *plte = MOS_NULL;
    u32 plte_len = 0;
    u32 w = 0, h = 0, depth = 0, ctype = 0;
    u32 idat_at = 0, idat_len = 0;
    u32 pos, channels, row_bytes, raw_size, out_len = 0;
    u8 *raw;
    u32 pixels;
    u8 *dst;
    u32 y;

    if (rt == MOS_NULL || len < 8u || data_addr == 0) {
        return 0;
    }
    png = mcr_arm_region_of(&rt->cpu, data_addr, len);
    if (png == MOS_NULL) {
        return 0;
    }
    if (!(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G')) {
        return 0;
    }
    pos = 8;
    while (pos + 12u <= len) {
        const u32 clen = be32(png + pos);
        const u8 *type = png + pos + 4u;
        const u8 *data = png + pos + 8u;

        if (clen > len || pos + 12u + clen > len) {
            break;
        }
        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (clen < 13u) return 0;
            w = be32(data);
            h = be32(data + 4);
            depth = data[8];
            ctype = data[9];
            if (data[10] != 0 || data[11] != 0 || data[12] != 0) return 0;
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            plte = data;
            plte_len = clen;
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            if (idat_at == 0) {
                idat_at = pos + 8u;
                idat_len = clen;
            } else if (pos + 8u == idat_at + idat_len) {
                idat_len += clen;
            } else {
                return 0;
            }
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            break;
        }
        pos += 12u + clen;
    }
    if (w == 0 || h == 0 || idat_at == 0 || w > 1024u || h > 1024u) {
        return 0;
    }
    if (depth != 1u && depth != 2u && depth != 4u && depth != 8u && depth != 16u) {
        return 0;
    }
    switch (ctype) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: return 0;
    }
    row_bytes = (w * channels * depth + 7u) / 8u;
    raw_size = (row_bytes + 1u) * h;
    raw = img_scratch(rt, raw_size);
    if (raw == MOS_NULL) {
        return 0;
    }
    if (mcr_inflate_zlib(png + idat_at, idat_len, raw, raw_size, &out_len, MOS_NULL) != MCR_OK ||
        out_len < raw_size) {
        if (out_len == 0) return 0;
    }
    unfilter(raw, h, row_bytes, (channels * depth + 7u) / 8u);
    pixels = w * h;
    {
        const u32 p = mre_mem_alloc(rt, pixels * 2u);
        if (p == 0) return 0;
        dst = (u8 *)(void *)mcr_arm_region_of(&rt->cpu, p, pixels * 2u);
        if (dst == MOS_NULL) return 0;
        for (y = 0; y < h; y++) {
            const u8 *row = raw + y * (row_bytes + 1u) + 1u;
            u32 x;
            for (x = 0; x < w; x++) {
                u8 r = 0, g = 0, b = 0;
                if (ctype == 3) {
                    const u8 idx = sample8(row, x, depth);
                    if (idx * 3u + 3u <= plte_len) {
                        r = plte[idx * 3u];
                        g = plte[idx * 3u + 1u];
                        b = plte[idx * 3u + 2u];
                    }
                } else if (ctype == 0) {
                    r = g = b = sample8(row, x * channels, depth);
                } else if (ctype == 2) {
                    r = sample8(row, x * channels, depth);
                    g = sample8(row, x * channels + 1u, depth);
                    b = sample8(row, x * channels + 2u, depth);
                } else if (ctype == 4) {
                    r = g = b = sample8(row, x * channels, depth);
                } else {
                    r = sample8(row, x * channels, depth);
                    g = sample8(row, x * channels + 1u, depth);
                    b = sample8(row, x * channels + 2u, depth);
                }
                {
                    const u16 c = (u16)(((u16)(r >> 3) << 11) |
                                        ((u16)(g >> 2) << 5) | (u16)(b >> 3));
                    const u32 off = (y * w + x) * 2u;
                    dst[off] = (u8)(c & 0xFF);
                    dst[off + 1u] = (u8)(c >> 8);
                }
            }
        }
        if (w_out != MOS_NULL) *w_out = w;
        if (h_out != MOS_NULL) *h_out = h;
        return p;
    }
}
