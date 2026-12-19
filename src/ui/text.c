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

/* Fast RGB565 blend for per-pixel work. Spreads a pixel to 0x07E0F81F form
 * (green in the high half, red and blue in the low half, with guard bits) so
 * all three channels blend with one multiply. Alpha is quantised to 0..32,
 * which is finer than the 16 coverage levels the shapes and glyphs produce; a
 * channel is at most 1 LSB from an exact blend, and 0 and 256 are exact.
 * mos_mix565 stays exact for colour arithmetic (gradient stops, tints). */
static inline u32 spread565(u16 c)
{
    const u32 v = c;
    return (v | (v << 16)) & 0x07E0F81Fu;
}

static inline u16 blend_spread(u16 dst, u32 src_spread, u32 a32)
{
    const u32 d = spread565(dst);
    const u32 r = (d + (((src_spread - d) * a32) >> 5)) & 0x07E0F81Fu;
    return (u16)(r | (r >> 16));
}

static inline u32 alpha32(int alpha)
{
    return (u32)(alpha + 4) >> 3; /* 0..256 -> 0..32 */
}

static void blend_px(const mos_fb *fb, int x, int y, u16 color, int alpha)
{
    if (alpha <= 0 || (unsigned)x >= (unsigned)fb->width || (unsigned)y >= (unsigned)fb->height ||
        fb->pixels == MOS_NULL) {
        return;
    }
    u16 *p = fb->pixels + y * fb->width + x;
    *p = alpha >= 256 ? color : blend_spread(*p, spread565(color), alpha32(alpha));
}

/* Clips (x, y, w, h) to the framebuffer. Returns 0 when nothing is left. */
static int clip_rect(const mos_fb *fb, int *x, int *y, int *w, int *h)
{
    int x0 = *x < 0 ? 0 : *x;
    int y0 = *y < 0 ? 0 : *y;
    int x1 = *x + *w;
    int y1 = *y + *h;
    if (x1 > fb->width) {
        x1 = fb->width;
    }
    if (y1 > fb->height) {
        y1 = fb->height;
    }
    if (fb->pixels == MOS_NULL || x0 >= x1 || y0 >= y1) {
        return 0;
    }
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return 1;
}

void mos_fb_blend(const mos_fb *fb, int x, int y, int w, int h, u16 color, int alpha)
{
    if (alpha <= 0) {
        return;
    }
    if (alpha >= 256) {
        mos_fb_fill(fb, x, y, w, h, color);
        return;
    }
    if (!clip_rect(fb, &x, &y, &w, &h)) {
        return;
    }
    const u32 sc = spread565(color);
    const u32 a = alpha32(alpha);
    if (a == 0) {
        return;
    }
    for (int row = 0; row < h; row++) {
        u16 *p = fb->pixels + (y + row) * fb->width + x;
        for (int col = 0; col < w; col++) {
            p[col] = blend_spread(p[col], sc, a);
        }
    }
}

void mos_fb_copy_blend(const mos_fb *fb, const u16 *src, u16 color, int alpha)
{
    const u32 n = (u32)fb->width * (u32)fb->height;
    const u32 a = alpha >= 256 ? 32u : (alpha <= 0 ? 0u : alpha32(alpha));
    if (a == 0) {
        mos_memcpy(fb->pixels, src, n * 2u);
        return;
    }
    if (alpha >= 256) {
        mos_fb_fill(fb, 0, 0, fb->width, fb->height, color);
        return;
    }
    const u32 sc = spread565(color);
    u16 *p = fb->pixels;
    for (u32 i = 0; i < n; i++) {
        p[i] = blend_spread(src[i], sc, a);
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
    /* Fast paths, exact: the 16 samples of a pixel span px*8+1 .. px*8+7. */
    const int sx_lo = px * 8 + 1, sx_hi = px * 8 + 7;
    const int sy_lo = py * 8 + 1, sy_hi = py * 8 + 7;
    if (sx_hi < x0 || sx_lo >= x1 || sy_hi < y0 || sy_lo >= y1) {
        return 0; /* every sample outside the box */
    }
    if (sx_lo >= x0 && sx_hi < x1 && sy_lo >= y0 && sy_hi < y1 &&
        ((sx_lo >= x0 + rr && sx_hi < x1 - rr) || (sy_lo >= y0 + rr && sy_hi < y1 - rr))) {
        return 16; /* every sample inside, and none in a corner zone */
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

/* Coverage by table. With 2r <= w and 2r <= h every box edge and every corner
 * zone lies on pixel boundaries, so a pixel is either outside (0), inside and
 * clear of the corners (16), or in a corner zone, where its coverage depends
 * only on r and its distance (i, j) in pixels from the two nearest edges: the
 * sample offsets 1,3,5,7 are symmetric, so all four corners mirror one table.
 * Each radius's r*r table is filled once, from round_cover itself, so the
 * result is identical; other cases (a clamped radius) still take round_cover. */
#define COV_MAX_R 127
#define COV_POOL 32768  /* bytes: every radius up to 40 plus a few large dials */
#ifdef MOS_SELFTEST
int mos_fb_slow_paths; /* tests: 1 = draw with the sampled reference only */
#define FAST_OK (!mos_fb_slow_paths)
#else
#define FAST_OK 1
#endif
/* Tables are made on first use, for the radii the UI really draws, from one
 * pool; when it is full the remaining radii keep using round_cover. */
static u8 g_cov_pool[COV_POOL];
static u32 g_cov_used;
static s32 g_cov_at[COV_MAX_R + 1];   /* 0 not made yet, -1 no room, else offset + 1 */

static const u8 *cov_fill(int r)
{
    const u32 size = (u32)r * (u32)r;
    if (g_cov_used + size > COV_POOL) {
        g_cov_at[r] = -1;
        return MOS_NULL;
    }
    u8 *t = g_cov_pool + g_cov_used;
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < r; i++) {
            t[j * r + i] = (u8)round_cover(i, j, 0, 0, 2 * r, 2 * r, r);
        }
    }
    g_cov_at[r] = (s32)g_cov_used + 1;
    g_cov_used += size;
    return t;
}

/* 1 <= r <= COV_MAX_R. The table of radius r (r*r bytes), or NULL. */
static inline const u8 *cov_table(int r)
{
    const s32 at = g_cov_at[r];
    if (at > 0) {
        return g_cov_pool + at - 1;
    }
    return at < 0 ? MOS_NULL : cov_fill(r);
}

#ifdef MOS_SELFTEST
/* Tests: forget every table, so a run starts from an empty pool. */
void mos_fb_cover_reset(void)
{
    g_cov_used = 0;
    for (int r = 0; r <= COV_MAX_R; r++) {
        g_cov_at[r] = 0;
    }
}
#endif

/* The radius round_cover really uses, in pixels: it clamps the radius to
 * half the box in 1/8 px (min(8r, 4w, 4h)). When that lands on a whole pixel
 * the box draws exactly like one with that radius; -1 when it does not. */
static int whole_radius(int w, int h, int r)
{
    if (r < 0) {
        return -1;
    }
    int rr = r * 8;
    if (rr > 4 * w) {
        rr = 4 * w;
    }
    if (rr > 4 * h) {
        rr = 4 * h;
    }
    return (rr & 7) == 0 ? rr / 8 : -1;
}

static int cover_fast(int px, int py, int x, int y, int w, int h, int r)
{
    if (w <= 0 || h <= 0) {
        return 0;
    }
    const int r0 = r;
    if (r * 2 > w || r * 2 > h) {
        r = whole_radius(w, h, r);  /* e.g. a pill on an even height */
    }
    if (!FAST_OK || r < 0 || r > COV_MAX_R) {
        return round_cover(px, py, x, y, w, h, r0);
    }
    if (px < x || px >= x + w || py < y || py >= y + h) {
        return 0;
    }
    int i = px - x;
    if (i >= r) {
        i = x + w - 1 - px;
        if (i >= r) {
            return 16;
        }
    }
    int j = py - y;
    if (j >= r) {
        j = y + h - 1 - py;
        if (j >= r) {
            return 16;
        }
    }
    const u8 *t = cov_table(r);
    return t != MOS_NULL ? t[j * r + i] : round_cover(px, py, x, y, w, h, r0);
}

#ifdef MOS_SELFTEST
/* Test hook: pixels where the table disagrees with the sampled coverage, over
 * every pixel around many boxes (offset, size, radius, clamped radii too). */
int mos_fb_cover_mismatches(void)
{
    int bad = 0;
    mos_fb_cover_reset();
    /* Every radius to 40, then large ones near and past COV_MAX_R; on the way
     * the pool fills up, so the no-room path is covered too. */
    static const int big[] = {63, 79, 80, 100, 127, 128, 140};
    for (int k = 0; k <= 40 + (int)(sizeof(big) / sizeof(big[0])); k++) {
        const int r = k <= 40 ? k : big[k - 41];
        const int sizes[] = {r + 3, 2 * r - 1, 2 * r, 2 * r + 1, 2 * r + 6};
        for (int a = 1; a <= 2 * r + 6; a += (r <= 40 ? (a < 2 * r - 2 ? 3 : 1) : 1000)) {
            for (int si = 0; si < (r <= 40 ? 1 : 5); si++) {
                for (int sj = 0; sj < (r <= 40 ? 2 * r + 6 : 5); sj++) {
                    int w, h;
                    if (r <= 40) {
                        w = a;
                        h = 1 + sj;
                        if (h > 2 * r + 6) {
                            break;
                        }
                        if (sj >= 2 && sj < 2 * r - 2 && (sj % 3) != 0) {
                            continue;
                        }
                    } else {
                        w = sizes[si];
                        h = sizes[sj];
                    }
                    if (w < 1 || h < 1) {
                        continue;
                    }
                    const int x = 3 + (r & 3), y = 5 - (r & 1);
                    for (int py = y - 2; py < y + h + 2; py++) {
                        for (int px = x - 2; px < x + w + 2; px++) {
                            bad += cover_fast(px, py, x, y, w, h, r) !=
                                   round_cover(px, py, x, y, w, h, r);
                        }
                    }
                }
            }
        }
    }
    bad += g_cov_used > COV_POOL;
    bad += g_cov_at[127] != -1;   /* the pool ran out before the largest radius */
    mos_fb_cover_reset();
    return bad;
}
#endif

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
    const u8 *t = FAST_OK && r > 0 && r <= COV_MAX_R ? cov_table(r) : MOS_NULL;
    if (t != MOS_NULL) {
        /* The four corners mirror one table (see cover_fast); 2r <= w, h here,
         * so they never overlap. */
        for (int j = 0; j < r; j++) {
            for (int i = 0; i < r; i++) {
                const int a = t[j * r + i] * alpha / 16;
                if (a <= 0) {
                    continue;
                }
                blend_px(fb, x + i, y + j, color, a);
                blend_px(fb, x + w - 1 - i, y + j, color, a);
                blend_px(fb, x + i, y + h - 1 - j, color, a);
                blend_px(fb, x + w - 1 - i, y + h - 1 - j, color, a);
            }
        }
        return;
    }
    for (int cy = 0; cy < 2; cy++) {
        const int by = cy == 0 ? y : y + h - r;
        for (int cx = 0; cx < 2; cx++) {
            const int bx = cx == 0 ? x : x + w - r;
            for (int py = by; py < by + r; py++) {
                for (int px = bx; px < bx + r; px++) {
                    const int c = cover_fast(px, py, x, y, w, h, r);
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
                blend_px(fb, px, py, c, cover_fast(px, py, x, y, w, h, r) * 16);
            } else {
                blend_px(fb, px, py, c, 256);
            }
        }
    }
}

#ifdef MOS_SELFTEST
/* Reference for the tests: the per-pixel loop the fast version replaced. */
static void glow_ref(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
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
#endif

void mos_fb_glow(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
{
    if (r <= 0 || alpha <= 0 || fb->pixels == MOS_NULL) {
        return;
    }
#ifdef MOS_SELFTEST
    if (mos_fb_slow_paths) {
        glow_ref(fb, cx, cy, r, color, alpha);
        return;
    }
#endif
    /* The strength depends only on the distance, so each (|dx|, |dy|) is
     * worked out once (one division) and used for up to four pixels. */
    const s32 r2 = (s32)r * r;
    for (int dy = 0; dy < r; dy++) {
        const int ya = cy + dy, yb = cy - dy;
        const int row_a = (unsigned)ya < (unsigned)fb->height;
        const int row_b = dy > 0 && (unsigned)yb < (unsigned)fb->height;
        if (!row_a && !row_b) {
            continue;
        }
        for (int dx = 0; dx < r; dx++) {
            const s32 d2 = (s32)dx * dx + (s32)dy * dy;
            if (d2 >= r2) {
                break;                          /* the rest of the row is outside */
            }
            /* f = 1 - d^2/r^2, squared for a soft shoulder. */
            const s32 f = ((r2 - d2) << 8) / r2; /* r <= 2896 keeps this in 32 bits */
            const int a = (int)((f * f >> 8) * alpha >> 8);
            if (a <= 0) {
                continue;
            }
            const int xa = cx + dx, xb = cx - dx;
            const int col_a = (unsigned)xa < (unsigned)fb->width;
            const int col_b = dx > 0 && (unsigned)xb < (unsigned)fb->width;
            if (row_a) {
                u16 *q = fb->pixels + ya * fb->width;
                if (col_a) {
                    q[xa] = mix565_dither(q[xa], color, a, xa, ya);
                }
                if (col_b) {
                    q[xb] = mix565_dither(q[xb], color, a, xb, ya);
                }
            }
            if (row_b) {
                u16 *q = fb->pixels + yb * fb->width;
                if (col_a) {
                    q[xa] = mix565_dither(q[xa], color, a, xa, yb);
                }
                if (col_b) {
                    q[xb] = mix565_dither(q[xb], color, a, xb, yb);
                }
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
    const int iw = w - 2 * t, ih = h - 2 * t;
    const int inner_empty = iw <= 0 || ih <= 0;
    /* The radii the two boxes really draw with (see whole_radius). */
    const int re = whole_radius(w, h, r);
    const int ire = inner_empty ? 0 : whole_radius(iw, ih, ir);
    if (FAST_OK && re >= 0 && ire >= 0) {   /* cover_fast handles any radius */
        /* Only the K = max(re, t + ire) columns at each end of a row can be
         * partly covered. Between them the outer box covers fully and the
         * inner box covers fully on its own rows, nothing elsewhere: so the
         * middle of a row is either solid ring or hollow. */
        const int k = re > t + ire ? re : t + ire;
        const int left = k < w ? x + k : x + w;
        const int right = x + w - k > left ? x + w - k : left;
        for (int py = y; py < y + h; py++) {
            for (int px = x; px < x + w; px++) {
                if (px == left && right > left) {
                    if (inner_empty || py < y + t || py >= y + h - t) {
                        for (int q = left; q < right; q++) {
                            blend_px(fb, q, py, color, 256);
                        }
                    }
                    px = right - 1;     /* > left - 1, so the loop moves on */
                    continue;
                }
                const int c = cover_fast(px, py, x, y, w, h, r) -
                              cover_fast(px, py, x + t, y + t, iw, ih, ir);
                if (c > 0) {
                    blend_px(fb, px, py, color, c * 16);
                }
            }
        }
        return;
    }
    for (int py = y; py < y + h; py++) {
        const int edge_row = py < y + t + r || py >= y + h - t - r;
        for (int px = x; px < x + w; px++) {
            if (!edge_row && px >= x + t && px < x + w - t) {
                px = x + w - t - 1; /* skip the hollow middle of the row */
                continue;
            }
            const int outer = cover_fast(px, py, x, y, w, h, r);
            const int inner = cover_fast(px, py, x + t, y + t, w - 2 * t, h - 2 * t, ir);
            const int c = outer - inner;
            if (c > 0) {
                blend_px(fb, px, py, color, c * 16);
            }
        }
    }
}

#ifdef MOS_SELFTEST
/* Reference for the tests: the per-pixel loop the fast version replaced. */
static void disc_ref(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
{
    if (r <= 0) {
        return;
    }
    /* Centre at the middle of pixel (cx, cy). */
    const int ox = cx * 8 + 4, oy = cy * 8 + 4, lim = r * 8 * r * 8;
    /* A pixel's samples lie within 3*sqrt(2) < 5 (1/8 px) of its centre, so a
     * centre within R-5 has all 16 inside and one beyond R+5 has none: exact. */
    const int R = r * 8;
    const int full = R > 5 ? (R - 5) * (R - 5) : -1;
    const int none = (R + 5) * (R + 5);
    for (int py = cy - r - 1; py <= cy + r + 1; py++) {
        if ((unsigned)py >= (unsigned)fb->height) {
            continue;
        }
        const int pcy = py * 8 + 4 - oy;
        for (int px = cx - r - 1; px <= cx + r + 1; px++) {
            const int pcx = px * 8 + 4 - ox;
            const int d2 = pcx * pcx + pcy * pcy;
            if (d2 >= none) {
                continue;
            }
            if (d2 <= full) {
                blend_px(fb, px, py, color, alpha);
                continue;
            }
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
#endif

/* Coverage 0..16 of the pixel (dx, dy) away from the centre pixel, for a disc
 * of radius R (1/8 px); samples sit at -3, -1, 1, 3 around the pixel centre. */
static int disc_cover(int dx, int dy, int lim)
{
    int n = 0;
    for (int j = 0; j < 4; j++) {
        const int sy = dy * 8 + k_sub[j] - 4;
        for (int i = 0; i < 4; i++) {
            const int sx = dx * 8 + k_sub[i] - 4;
            if (sx * sx + sy * sy <= lim) {
                n++;
            }
        }
    }
    return n;
}

void mos_fb_disc(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha)
{
    if (r <= 0) {
        return;
    }
#ifdef MOS_SELFTEST
    if (mos_fb_slow_paths) {
        disc_ref(fb, cx, cy, r, color, alpha);
        return;
    }
#endif
    /* Centre at the middle of pixel (cx, cy). A pixel's samples lie within
     * 3*sqrt(2) < 5 (1/8 px) of its centre, so a centre within R-5 has all 16
     * inside and one beyond R+5 has none: exact. The samples are symmetric
     * about the centre, so (|dx|, |dy|) gives the coverage of up to four
     * pixels; the solid middle of each row is one span. */
    const int R = r * 8, lim = R * R;
    const int full = R > 5 ? (R - 5) * (R - 5) : -1;
    const int none = (R + 5) * (R + 5);
    for (int dy = 0; dy <= r + 1; dy++) {
        const int ya = cy + dy, yb = cy - dy;
        const int row_a = (unsigned)ya < (unsigned)fb->height;
        const int row_b = dy > 0 && (unsigned)yb < (unsigned)fb->height;
        if (!row_a && !row_b) {
            continue;
        }
        const int pcy = dy * 8;
        int dx = r + 1;
        for (; dx >= 0; dx--) {
            const int pcx = dx * 8;
            const int d2 = pcx * pcx + pcy * pcy;
            if (d2 >= none) {
                continue;
            }
            if (d2 <= full) {
                break;                          /* dx and everything nearer: solid */
            }
            const int n = disc_cover(dx, dy, lim);
            if (n > 0) {
                const int a = n * alpha / 16;
                if (row_a) {
                    blend_px(fb, cx + dx, ya, color, a);
                    if (dx > 0) {
                        blend_px(fb, cx - dx, ya, color, a);
                    }
                }
                if (row_b) {
                    blend_px(fb, cx + dx, yb, color, a);
                    if (dx > 0) {
                        blend_px(fb, cx - dx, yb, color, a);
                    }
                }
            }
        }
        if (dx >= 0) {
            if (row_a) {
                mos_fb_blend(fb, cx - dx, ya, 2 * dx + 1, 1, color, alpha);
            }
            if (row_b) {
                mos_fb_blend(fb, cx - dx, yb, 2 * dx + 1, 1, color, alpha);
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
    /* Exact fast paths, as for the disc: decide from the pixel centre when it
     * is more than 5/8 px (> the 3*sqrt(2)/8 sample spread) from the edge. */
    const s64 in_r = half > 5 ? half - 5 : -1;
    const s64 out_r = half + 5;
    for (int py = miny; py <= maxy; py++) {
        if ((unsigned)py >= (unsigned)fb->height) {
            continue;
        }
        for (int px = minx; px <= maxx; px++) {
            {
                const s64 cxp = px * 8 + 4, cyp = py * 8 + 4;
                const s64 wx = cxp - ax, wy = cyp - ay;
                const s64 dot = wx * vx + wy * vy;
                s64 num, den; /* centre distance^2 = num / den */
                if (len2 == 0 || dot <= 0) {
                    num = wx * wx + wy * wy;
                    den = 1;
                } else if (dot >= len2) {
                    const s64 ex = cxp - bx, ey = cyp - by;
                    num = ex * ex + ey * ey;
                    den = 1;
                } else {
                    const s64 cross = wx * vy - wy * vx;
                    num = cross * cross;
                    den = len2;
                }
                if (num >= out_r * out_r * den) {
                    continue;
                }
                if (in_r >= 0 && num <= in_r * in_r * den) {
                    blend_px(fb, px, py, color, 256);
                    continue;
                }
            }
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
    /* Coverage level 0..15 -> blend weight 0..32, scaled by alpha. */
    u32 lut[16];
    for (int level = 0; level < 16; level++) {
        const int a = level == 15 ? 256 : level * 17;
        lut[level] = alpha32(alpha >= 256 ? a : a * alpha >> 8);
    }
    const u32 sc = spread565(color);
    /* Visible columns of the mask. */
    const int c0 = x < 0 ? -x : 0;
    const int c1 = x + w > fb->width ? fb->width - x : w;
    for (int row = 0; row < h; row++) {
        const int py = y + row;
        if ((unsigned)py >= (unsigned)fb->height || c0 >= c1) {
            continue;
        }
        u16 *line = fb->pixels + py * fb->width + x;
        int i = row * w + c0;
        for (int col = c0; col < c1; col++, i++) {
            const u8 b = bits[i >> 1];
            const u32 a = lut[(i & 1) ? (b & 0x0F) : (b >> 4)];
            if (a == 0) {
                continue;
            }
            line[col] = a >= 32 ? color : blend_spread(line[col], sc, a);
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
            const u32 a = alpha32(alpha);
            for (int ox = x0; ox < x1; ox++) {
                drow[ox] = blend_spread(drow[ox], spread565(srow[sx_fp >> 16]), a);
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
