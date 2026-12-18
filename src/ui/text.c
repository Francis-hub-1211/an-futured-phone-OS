#include "mos_text.h"

#include "mos_string.h"

/* Anti-aliased text and shapes for the 240x320 UI. Integer only, no libc: the
 * same code runs in the host tests, the web build and the ARM payload.
 *
 * Shapes use 4x4 supersampling in 1/8-pixel units (sample offsets 1,3,5,7), so
 * an edge gets 17 coverage levels - plenty for an RGB565 panel - without any
 * square root. */

/* ------------------------------------------------------------- colours -- */

u16 mos_mix565(u16 a, u16 b, int t)
{
    if (t <= 0) {
        return a;
    }
    if (t >= 256) {
        return b;
    }
    const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
    const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
    const int r = ar + (((br - ar) * t + 128) >> 8);
    const int g = ag + (((bg - ag) * t + 128) >> 8);
    const int bl = ab + (((bb - ab) * t + 128) >> 8);
    return (u16)((r << 11) | (g << 5) | bl);
}

/* 4x4 Bayer thresholds, 0..15. Used to break the 32-level RGB565 steps of
 * wide, slow gradients into fine noise instead of visible rings. */
static const u8 k_bayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static u16 mix565_dither(u16 a, u16 b, int t, int x, int y)
{
    const int d = k_bayer4[y & 3][x & 3] * 16 + 8; /* 8..248, mean 128 */
    const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
    const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
    int r = (ar * 256 + (br - ar) * t + d) >> 8;
    int g = (ag * 256 + (bg - ag) * t + d) >> 8;
    int bl = (ab * 256 + (bb - ab) * t + d) >> 8;
    r = r > 31 ? 31 : r;
    g = g > 63 ? 63 : g;
    bl = bl > 31 ? 31 : bl;
    return (u16)((r << 11) | (g << 5) | bl);
}

void mos_fb_gradient_dither(const mos_fb *fb, int x, int y, int w, int h, u16 top, u16 bottom)
{
    if (fb->pixels == MOS_NULL || h <= 0) {
        return;
    }
    for (int row = 0; row < h; row++) {
        const int py = y + row;
        if (py < 0 || py >= fb->height) {
            continue;
        }
        const int t = h > 1 ? row * 256 / (h - 1) : 0;
        u16 *line = fb->pixels + py * fb->width;
        for (int col = 0; col < w; col++) {
            const int px = x + col;
            if (px >= 0 && px < fb->width) {
                line[px] = mix565_dither(top, bottom, t, px, py);
            }
        }
    }
}

static void blend_px(const mos_fb *fb, int x, int y, u16 color, int alpha)
{
    if (alpha <= 0 || fb->pixels == MOS_NULL || x < 0 || y < 0 || x >= fb->width ||
        y >= fb->height) {
        return;
    }
    u16 *p = fb->pixels + y * fb->width + x;
    *p = alpha >= 256 ? color : mos_mix565(*p, color, alpha);
}

void mos_fb_blend(const mos_fb *fb, int x, int y, int w, int h, u16 color, int alpha)
{
    if (alpha >= 256) {
        mos_fb_fill(fb, x, y, w, h, color);
        return;
    }
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            blend_px(fb, col, row, color, alpha);
        }
    }
}

/* ------------------------------------------------------- rounded shapes -- */

static const int k_sub[4] = {1, 3, 5, 7};

/* Coverage 0..16 of pixel (px,py) by a rounded rect, all in pixels. */
static int round_cover(int px, int py, int x, int y, int w, int h, int r)
{
    if (w <= 0 || h <= 0) {
        return 0;
    }
    const int x0 = x * 8, y0 = y * 8, x1 = (x + w) * 8, y1 = (y + h) * 8;
    int rr = r * 8;
    if (rr * 2 > x1 - x0) {
        rr = (x1 - x0) / 2;
    }
    if (rr * 2 > y1 - y0) {
        rr = (y1 - y0) / 2;
    }
    const int lim = rr * rr;
    int n = 0;
    for (int j = 0; j < 4; j++) {
        const int sy = py * 8 + k_sub[j];
        if (sy < y0 || sy >= y1) {
            continue;
        }
        for (int i = 0; i < 4; i++) {
            const int sx = px * 8 + k_sub[i];
            if (sx < x0 || sx >= x1) {
                continue;
            }
            int dx = 0, dy = 0;
            if (sx < x0 + rr) {
                dx = x0 + rr - sx;
            } else if (sx >= x1 - rr) {
                dx = sx - (x1 - rr);
            }
            if (sy < y0 + rr) {
                dy = y0 + rr - sy;
            } else if (sy >= y1 - rr) {
                dy = sy - (y1 - rr);
            }
            if (dx == 0 || dy == 0 || dx * dx + dy * dy <= lim) {
                n++;
            }
        }
    }
    return n;
}

void mos_fb_round(const mos_fb *fb, int x, int y, int w, int h, int r, u16 color, int alpha)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r < 0) {
        r = 0;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }
    /* The middle band and the side columns have no curve: plain blends. */
    mos_fb_blend(fb, x, y + r, w, h - 2 * r, color, alpha);
    mos_fb_blend(fb, x + r, y, w - 2 * r, r, color, alpha);
    mos_fb_blend(fb, x + r, y + h - r, w - 2 * r, r, color, alpha);
    for (int cy = 0; cy < 2; cy++) {
        const int by = cy == 0 ? y : y + h - r;
        for (int cx = 0; cx < 2; cx++) {
            const int bx = cx == 0 ? x : x + w - r;
            for (int py = by; py < by + r; py++) {
                for (int px = bx; px < bx + r; px++) {
                    const int c = round_cover(px, py, x, y, w, h, r);
                    blend_px(fb, px, py, color, c * alpha / 16);
                }
            }
        }
    }
}

void mos_fb_round_grad(const mos_fb *fb, int x, int y, int w, int h, int r, u16 top, u16 bottom)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }
    for (int row = 0; row < h; row++) {
        const u16 c = mos_mix565(top, bottom, h > 1 ? row * 256 / (h - 1) : 0);
        const int py = y + row;
        const int corner_row = row < r || row >= h - r;
        for (int col = 0; col < w; col++) {
            const int px = x + col;
            if (corner_row && (col < r || col >= w - r)) {
                blend_px(fb, px, py, c, round_cover(px, py, x, y, w, h, r) * 16);
            } else {
                blend_px(fb, px, py, c, 256);
            }
        }
    }
}

void mos_fb_glow(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
{
    if (r <= 0 || alpha <= 0 || fb->pixels == MOS_NULL) {
        return;
    }
    const s32 r2 = (s32)r * r;
    int y0 = cy - r, y1 = cy + r, x0 = cx - r, x1 = cx + r;
    if (y0 < 0) {
        y0 = 0;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    if (y1 >= fb->height) {
        y1 = fb->height - 1;
    }
    if (x1 >= fb->width) {
        x1 = fb->width - 1;
    }
    for (int py = y0; py <= y1; py++) {
        const s32 dy = py - cy;
        for (int px = x0; px <= x1; px++) {
            const s32 dx = px - cx;
            const s32 d2 = dx * dx + dy * dy;
            if (d2 >= r2) {
                continue;
            }
            /* f = 1 - d^2/r^2, squared for a soft shoulder. */
            const s32 f = ((r2 - d2) << 8) / r2; /* r <= 2896 keeps this in 32 bits */
            const int a = (int)((f * f >> 8) * alpha >> 8);
            if (a > 0) {
                u16 *q = fb->pixels + py * fb->width + px;
                *q = mix565_dither(*q, color, a, px, py);
            }
        }
    }
}

void mos_fb_round_ring(const mos_fb *fb, int x, int y, int w, int h, int r, int t, u16 color)
{
    if (t <= 0 || w <= 0 || h <= 0) {
        return;
    }
    const int ir = r - t > 0 ? r - t : 0;
    for (int py = y; py < y + h; py++) {
        const int edge_row = py < y + t + r || py >= y + h - t - r;
        for (int px = x; px < x + w; px++) {
            if (!edge_row && px >= x + t && px < x + w - t) {
                px = x + w - t - 1; /* skip the hollow middle of the row */
                continue;
            }
            const int outer = round_cover(px, py, x, y, w, h, r);
            const int inner = round_cover(px, py, x + t, y + t, w - 2 * t, h - 2 * t, ir);
            const int c = outer - inner;
            if (c > 0) {
                blend_px(fb, px, py, color, c * 16);
            }
        }
    }
}

void mos_fb_disc(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
{
    if (r <= 0) {
        return;
    }
    /* Centre at the middle of pixel (cx, cy). */
    const int ox = cx * 8 + 4, oy = cy * 8 + 4, lim = r * 8 * r * 8;
    for (int py = cy - r - 1; py <= cy + r + 1; py++) {
        for (int px = cx - r - 1; px <= cx + r + 1; px++) {
            int n = 0;
            for (int j = 0; j < 4; j++) {
                const int dy = py * 8 + k_sub[j] - oy;
                for (int i = 0; i < 4; i++) {
                    const int dx = px * 8 + k_sub[i] - ox;
                    if (dx * dx + dy * dy <= lim) {
                        n++;
                    }
                }
            }
            if (n > 0) {
                blend_px(fb, px, py, color, n * alpha / 16);
            }
        }
    }
}

void mos_fb_line(const mos_fb *fb, int x0, int y0, int x1, int y1, int width, u16 color)
{
    if (width <= 0) {
        return;
    }
    /* Distance from each subsample to the segment, compared squared. Endpoints
     * sit on pixel centres; everything is in 1/8 px. */
    const s64 ax = x0 * 8 + 4, ay = y0 * 8 + 4, bx = x1 * 8 + 4, by = y1 * 8 + 4;
    const s64 vx = bx - ax, vy = by - ay;
    const s64 len2 = vx * vx + vy * vy;
    const s64 half = (s64)width * 4; /* width/2 in 1/8 px */
    const s64 lim = half * half;
    const int pad = width / 2 + 2;
    const int minx = (x0 < x1 ? x0 : x1) - pad, maxx = (x0 > x1 ? x0 : x1) + pad;
    const int miny = (y0 < y1 ? y0 : y1) - pad, maxy = (y0 > y1 ? y0 : y1) + pad;
    for (int py = miny; py <= maxy; py++) {
        for (int px = minx; px <= maxx; px++) {
            int n = 0;
            for (int j = 0; j < 4; j++) {
                const s64 sy = py * 8 + k_sub[j];
                for (int i = 0; i < 4; i++) {
                    const s64 sx = px * 8 + k_sub[i];
                    const s64 wx = sx - ax, wy = sy - ay;
                    s64 dx, dy;
                    const s64 dot = wx * vx + wy * vy;
                    if (len2 == 0 || dot <= 0) {
                        dx = wx;
                        dy = wy;
                    } else if (dot >= len2) {
                        dx = sx - bx;
                        dy = sy - by;
                    } else {
                        /* Perpendicular distance squared = cross^2 / len2. */
                        const s64 cross = wx * vy - wy * vx;
                        if (cross * cross <= lim * len2) {
                            n++;
                        }
                        continue;
                    }
                    if (dx * dx + dy * dy <= lim) {
                        n++;
                    }
                }
            }
            if (n > 0) {
                blend_px(fb, px, py, color, n * 16);
            }
        }
    }
}

void mos_fb_mask4(const mos_fb *fb, int x, int y, int w, int h, const u8 *bits, u16 color)
{
    mos_fb_mask4_alpha(fb, x, y, w, h, bits, color, 256);
}

void mos_fb_mask4_alpha(const mos_fb *fb, int x, int y, int w, int h, const u8 *bits, u16 color,
                        int alpha)
{
    if (bits == MOS_NULL || fb->pixels == MOS_NULL || alpha <= 0) {
        return;
    }
    int i = 0;
    for (int row = 0; row < h; row++) {
        const int py = y + row;
        for (int col = 0; col < w; col++, i++) {
            const u8 b = bits[i >> 1];
            const int level = (i & 1) ? (b & 0x0F) : (b >> 4);
            if (level == 0 || py < 0 || py >= fb->height) {
                continue;
            }
            const int a = level == 15 ? 256 : level * 17;
            blend_px(fb, x + col, py, color, alpha >= 256 ? a : a * alpha >> 8);
        }
    }
}

void mos_fb_blit_scaled_alpha(const mos_fb *dst, const u16 *src, int sw, int sh, int dx, int dy,
                              int dw, int dh, int alpha)
{
    if (dst == MOS_NULL || dst->pixels == MOS_NULL || src == MOS_NULL || sw <= 0 || sh <= 0 ||
        dw <= 0 || dh <= 0 || alpha <= 0) {
        return;
    }
    /* Fixed-point source step per destination pixel (16.16). */
    const u32 step_x = ((u32)sw << 16) / (u32)dw;
    const u32 step_y = ((u32)sh << 16) / (u32)dh;
    int x0 = dx < 0 ? 0 : dx;
    int y0 = dy < 0 ? 0 : dy;
    int x1 = dx + dw;
    int y1 = dy + dh;
    if (x1 > dst->width) {
        x1 = dst->width;
    }
    if (y1 > dst->height) {
        y1 = dst->height;
    }
    for (int oy = y0; oy < y1; oy++) {
        const u32 sy = ((u32)(oy - dy) * step_y) >> 16;
        const u16 *srow = src + (sy < (u32)sh ? sy : (u32)sh - 1) * (u32)sw;
        u16 *drow = dst->pixels + oy * dst->width;
        u32 sx_fp = (u32)(x0 - dx) * step_x;
        if (alpha >= 256) {
            for (int ox = x0; ox < x1; ox++) {
                drow[ox] = srow[sx_fp >> 16];
                sx_fp += step_x;
            }
        } else {
            for (int ox = x0; ox < x1; ox++) {
                drow[ox] = mos_mix565(drow[ox], srow[sx_fp >> 16], alpha);
                sx_fp += step_x;
            }
        }
    }
}

/* ---------------------------------------------------------------- text -- */

u32 mos_utf8_next(const char **p)
{
    const u8 *s = (const u8 *)*p;
    const u32 c = s[0];
    if (c < 0x80) {
        *p += 1;
        return c;
    }
    int n;
    u32 cp;
    if ((c & 0xE0) == 0xC0) {
        n = 1;
        cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        n = 2;
        cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        n = 3;
        cp = c & 0x07;
    } else {
        *p += 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p += 1; /* also stops at the NUL: s[i] == 0 is not a continuation */
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p += n + 1;
    return cp;
}

const mos_glyph *mos_font_glyph(const mos_font *font, u32 cp)
{
    if (font == MOS_NULL || cp > 0xFFFF) {
        return MOS_NULL;
    }
    int lo = 0, hi = (int)font->count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const u16 v = font->glyphs[mid].cp;
        if (v == cp) {
            return &font->glyphs[mid];
        }
        if (v < cp) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return MOS_NULL;
}

static const mos_glyph *glyph_or_fallback(const mos_font *font, u32 cp)
{
    const mos_glyph *g = mos_font_glyph(font, cp);
    if (g == MOS_NULL) {
        g = mos_font_glyph(font, '?');
    }
    if (g == MOS_NULL) {
        g = mos_font_glyph(font, ' ');
    }
    return g;
}

int mos_text_width(const mos_font *font, const char *utf8)
{
    if (font == MOS_NULL || utf8 == MOS_NULL) {
        return 0;
    }
    int w = 0;
    const char *p = utf8;
    while (*p != '\0') {
        const mos_glyph *g = glyph_or_fallback(font, mos_utf8_next(&p));
        if (g != MOS_NULL) {
            w += g->adv;
        }
    }
    return w;
}

int mos_text_draw(const mos_fb *fb, int x, int y, const char *utf8, u16 color,
                  const mos_font *font)
{
    if (fb == MOS_NULL || font == MOS_NULL || utf8 == MOS_NULL) {
        return 0;
    }
    const int x_start = x;
    const char *p = utf8;
    while (*p != '\0') {
        const mos_glyph *g = glyph_or_fallback(font, mos_utf8_next(&p));
        if (g == MOS_NULL) {
            continue;
        }
        if (g->w > 0) {
            mos_fb_mask4(fb, x + g->xo, y + g->yo, g->w, g->h, font->bits + g->off, color);
        }
        x += g->adv;
    }
    return x - x_start;
}

int mos_text_center(const mos_fb *fb, int cx, int y, const char *utf8, u16 color,
                    const mos_font *font)
{
    return mos_text_draw(fb, cx - mos_text_width(font, utf8) / 2, y, utf8, color, font);
}

int mos_text_right(const mos_fb *fb, int right, int y, const char *utf8, u16 color,
                   const mos_font *font)
{
    return mos_text_draw(fb, right - mos_text_width(font, utf8), y, utf8, color, font);
}

int mos_text_fit(const mos_font *font, const char *utf8, int max_w, char *out, int cap)
{
    if (out == MOS_NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (utf8 == MOS_NULL || font == MOS_NULL) {
        return 0;
    }
    if (mos_text_width(font, utf8) <= max_w) {
        mos_strlcpy(out, utf8, (size_t)cap);
        return 0;
    }
    static const char k_ellipsis[] = "\xE2\x80\xA6"; /* U+2026 */
    const int ell_w = mos_text_width(font, k_ellipsis);
    int w = 0;
    int len = 0;
    const char *p = utf8;
    while (*p != '\0') {
        const char *start = p;
        const mos_glyph *g = glyph_or_fallback(font, mos_utf8_next(&p));
        const int adv = g != MOS_NULL ? g->adv : 0;
        const int bytes = (int)(p - start);
        if (w + adv + ell_w > max_w || len + bytes + 4 > cap) {
            break;
        }
        for (int i = 0; i < bytes; i++) {
            out[len++] = start[i];
        }
        w += adv;
    }
    for (int i = 0; i < 3 && len + 1 < cap; i++) {
        out[len++] = k_ellipsis[i];
    }
    out[len] = '\0';
    return 1;
}

/* --------------------------------------------------------------- icons -- */

void mos_icon_draw(const mos_fb *fb, int x, int y, int icon, u16 color)
{
    if (icon < 0 || icon >= MOS_ICON_COUNT) {
        return;
    }
    mos_fb_mask4(fb, x, y, MOS_ICON_SIZE, MOS_ICON_SIZE, mos_icon_bits[icon], color);
}

void mos_icon_draw_l(const mos_fb *fb, int x, int y, int icon, u16 color)
{
    if (icon < 0 || icon >= MOS_ICON_COUNT) {
        return;
    }
    mos_fb_mask4(fb, x, y, MOS_ICON_SIZE_L, MOS_ICON_SIZE_L, mos_icon_bits_l[icon], color);
}
