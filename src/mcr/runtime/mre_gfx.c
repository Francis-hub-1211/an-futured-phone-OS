/* MasstelOS - MRE graphics bridge.
 *
 * The guest draws with vm_graphic_* calls. We keep one RGB565 screen buffer in
 * the backing block (240x320 = 150 KiB). It is mapped into guest memory at
 * MRE_FB_BASE so the guest can also draw through vm_graphic_get_layer_buffer(0)
 * and vm_graphic_blt, the way Tank City does.
 *
 * Colour: vm_graphic_setcolor reads vm_graphic_color {word565, word888}; the
 * 888 word wins when it is not zero (exact channels), else 565 is expanded.
 * Clip: vm_graphic_set_clip takes two inclusive corners (x1,y1,x2,y2), as the
 * SDK header says; we store an exclusive rectangle for the blitters.
 * Canvas: vm_graphic_load_image decodes a PNG into a guest RGB565 buffer and
 * returns a 1-based handle; get_canvas_buffer hands that buffer to the guest.
 * Layers: only the base layer (handle 0) exists; layer 0 is the screen.
 */
#include "mre_internal.h"

void mre_gfx_reset(mre_runtime *rt)
{
    u32 i;

    if (rt == MOS_NULL) {
        return;
    }
    if (rt->gfx.screen != MOS_NULL) {
        for (i = 0; i < (u32)(MRE_SCREEN_W * MRE_SCREEN_H); i++) {
            rt->gfx.screen[i] = 0;
        }
    }
    rt->gfx.clip_x0 = 0;
    rt->gfx.clip_y0 = 0;
    rt->gfx.clip_x1 = MRE_SCREEN_W;
    rt->gfx.clip_y1 = MRE_SCREEN_H;
    rt->gfx.color = 0;
    rt->gfx.pixels_written = 0;
    rt->gfx.fills = 0;
    rt->gfx.rects = 0;
    rt->gfx.images = 0;
    rt->gfx.texts = 0;
    rt->gfx.font_id = 0;
    rt->gfx.images_refused = 0;
    rt->gfx.last_image_w = 0;
    rt->gfx.last_image_h = 0;
    rt->gfx.last_image_ctype = 0;
    rt->gfx.last_image_depth = 0;
    rt->gfx.last_image_drawn = 0;
    rt->gfx.blts = 0;
    rt->gfx.canvas_count = 0;
    rt->gfx.next_canvas_handle = 0;
    for (i = 0; i < MRE_MAX_CANVASES; i++) {
        rt->gfx.canvas[i].handle = 0;
        rt->gfx.canvas[i].buf = 0;
        rt->gfx.canvas[i].prop = 0;
        rt->gfx.canvas[i].w = 0;
        rt->gfx.canvas[i].h = 0;
    }
}

/* One source pixel, clipped and alpha-blended into the RGB565 screen. */
void mre_gfx_put_pixel(mre_runtime *rt, int x, int y, u8 r, u8 g, u8 b, u8 a)
{
    u16 src;
    u16 *p;

    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL || a == 0) {
        return;
    }
    if (x < rt->gfx.clip_x0 || y < rt->gfx.clip_y0 ||
        x >= rt->gfx.clip_x1 || y >= rt->gfx.clip_y1 ||
        x < 0 || y < 0 || x >= MRE_SCREEN_W || y >= MRE_SCREEN_H) {
        return;
    }
    src = (u16)(((u16)(r >> 3) << 11) | ((u16)(g >> 2) << 5) | (u16)(b >> 3));
    p = &rt->gfx.screen[y * MRE_SCREEN_W + x];
    if (a == 255) {
        *p = src;
    } else {
        const u32 d = *p;
        const u32 dr = (d >> 11) & 0x1Fu, dg = (d >> 5) & 0x3Fu, db = d & 0x1Fu;
        const u32 sr = (src >> 11) & 0x1Fu, sg = (src >> 5) & 0x3Fu, sb = src & 0x1Fu;
        const u32 ia = 255u - a;
        const u32 rr = (sr * a + dr * ia) / 255u;
        const u32 gg = (sg * a + dg * ia) / 255u;
        const u32 bb = (sb * a + db * ia) / 255u;
        *p = (u16)((rr << 11) | (gg << 5) | bb);
    }
    rt->gfx.pixels_written++;
}

void mre_gfx_set_color(mre_runtime *rt, const u8 *raw8)
{
    u32 w888;

    if (rt == MOS_NULL || raw8 == MOS_NULL) {
        return;
    }
    w888 = (u32)raw8[4] | ((u32)raw8[5] << 8) | ((u32)raw8[6] << 16) |
           ((u32)raw8[7] << 24);
    if (w888 != 0) {
        const u32 r = (w888 >> 16) & 0xFFu;
        const u32 g = (w888 >> 8) & 0xFFu;
        const u32 b = w888 & 0xFFu;
        rt->gfx.color = (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    } else {
        rt->gfx.color = (u16)((u32)raw8[0] | ((u32)raw8[1] << 8));
    }
}

/* Inclusive corners (SDK: vm_graphic_set_clip(x1, y1, x2, y2)). */
void mre_gfx_set_clip(mre_runtime *rt, int x1, int y1, int x2, int y2)
{
    int t;

    if (rt == MOS_NULL) {
        return;
    }
    if (x1 > x2) { t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { t = y1; y1 = y2; y2 = t; }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > MRE_SCREEN_W - 1) x2 = MRE_SCREEN_W - 1;
    if (y2 > MRE_SCREEN_H - 1) y2 = MRE_SCREEN_H - 1;
    if (x2 < x1 || y2 < y1) {
        rt->gfx.clip_x0 = 0;
        rt->gfx.clip_y0 = 0;
        rt->gfx.clip_x1 = 0;
        rt->gfx.clip_y1 = 0;
        return;
    }
    rt->gfx.clip_x0 = x1;
    rt->gfx.clip_y0 = y1;
    rt->gfx.clip_x1 = x2 + 1;
    rt->gfx.clip_y1 = y2 + 1;
}

void mre_gfx_fill_rect(mre_runtime *rt, int x, int y, int w, int h)
{
    int x0, y0, x1, y1;
    int row;

    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL) {
        return;
    }
    x0 = x;
    y0 = y;
    x1 = x + w;
    y1 = y + h;
    if (x0 < rt->gfx.clip_x0) x0 = rt->gfx.clip_x0;
    if (y0 < rt->gfx.clip_y0) y0 = rt->gfx.clip_y0;
    if (x1 > rt->gfx.clip_x1) x1 = rt->gfx.clip_x1;
    if (y1 > rt->gfx.clip_y1) y1 = rt->gfx.clip_y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > MRE_SCREEN_W) x1 = MRE_SCREEN_W;
    if (y1 > MRE_SCREEN_H) y1 = MRE_SCREEN_H;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    rt->gfx.fills++;
    for (row = y0; row < y1; row++) {
        int col;
        u16 *line = &rt->gfx.screen[row * MRE_SCREEN_W];
        for (col = x0; col < x1; col++) {
            line[col] = rt->gfx.color;
        }
    }
    rt->gfx.pixels_written += (u32)(x1 - x0) * (u32)(y1 - y0);
}

void mre_gfx_rect(mre_runtime *rt, int x, int y, int w, int h)
{
    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL) {
        return;
    }
    rt->gfx.rects++;
    mre_gfx_fill_rect(rt, x, y, w, 1);
    mre_gfx_fill_rect(rt, x, y + h - 1, w, 1);
    mre_gfx_fill_rect(rt, x, y, 1, h);
    mre_gfx_fill_rect(rt, x + w - 1, y, 1, h);
}

/* ------------------------------------------------------------- canvases -- */

u32 mre_gfx_add_canvas(mre_runtime *rt, u32 buf, u32 prop, u32 w, u32 h)
{
    u32 i;

    if (rt == MOS_NULL || buf == 0) {
        return 0;
    }
    for (i = 0; i < MRE_MAX_CANVASES; i++) {
        if (rt->gfx.canvas[i].handle == 0) {
            const u32 handle = ++rt->gfx.next_canvas_handle;
            rt->gfx.canvas[i].handle = handle;
            rt->gfx.canvas[i].buf = buf;
            rt->gfx.canvas[i].prop = prop;
            rt->gfx.canvas[i].w = w;
            rt->gfx.canvas[i].h = h;
            rt->gfx.canvas_count++;
            return handle;
        }
    }
    return 0;
}

mre_canvas *mre_gfx_canvas_by_handle(mre_runtime *rt, u32 handle)
{
    u32 i;

    if (rt == MOS_NULL || handle == 0) {
        return MOS_NULL;
    }
    for (i = 0; i < MRE_MAX_CANVASES; i++) {
        if (rt->gfx.canvas[i].handle == handle) {
            return &rt->gfx.canvas[i];
        }
    }
    return MOS_NULL;
}

static const mre_canvas *canvas_by_buf(const mre_runtime *rt, u32 buf)
{
    u32 i;

    for (i = 0; i < MRE_MAX_CANVASES; i++) {
        if (rt->gfx.canvas[i].handle != 0 && rt->gfx.canvas[i].buf == buf) {
            return &rt->gfx.canvas[i];
        }
    }
    return MOS_NULL;
}

void mre_gfx_release_canvas(mre_runtime *rt, u32 handle)
{
    mre_canvas *c = mre_gfx_canvas_by_handle(rt, handle);

    if (c == MOS_NULL) {
        return;
    }
    c->handle = 0;
    c->buf = 0;
    c->prop = 0;
    c->w = 0;
    c->h = 0;
    if (rt->gfx.canvas_count > 0) {
        rt->gfx.canvas_count--;
    }
}

/* Layer 0 is the screen. Other handles are not modelled. */
u32 mre_gfx_get_layer_buffer(mre_runtime *rt, u32 handle)
{
    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL) {
        return 0;
    }
    return handle == 0 ? MRE_FB_BASE : 0;
}

/* Resolve a guest display buffer pointer to (stride, width, height). */
static int display_desc(const mre_runtime *rt, u32 addr, int *w, int *h)
{
    if (addr == MRE_FB_BASE) {
        *w = MRE_SCREEN_W;
        *h = MRE_SCREEN_H;
        return 1;
    }
    {
        const mre_canvas *c = canvas_by_buf(rt, addr);
        if (c != MOS_NULL) {
            *w = (int)c->w;
            *h = (int)c->h;
            return 1;
        }
    }
    return 0;
}

/* vm_graphic_blt(dst, xd, yd, src, xs, ys, w, h, frame): raw RGB565 copy. */
void mre_gfx_blt(mre_runtime *rt, u32 dst, int xd, int yd, u32 src, int xs, int ys,
                 int w, int h)
{
    int dw, dh, sw, sh;
    int dx0, dx1, dy0, dy1;
    int dx, dy;
    u8 row[512];

    if (rt == MOS_NULL || w <= 0 || h <= 0) {
        return;
    }
    if (!display_desc(rt, dst, &dw, &dh) || !display_desc(rt, src, &sw, &sh)) {
        return;
    }
    dx0 = 0;
    dx1 = w;
    if (xd + dx0 < 0) dx0 = -xd;
    if (xd + dx1 > dw) dx1 = dw - xd;
    dy0 = 0;
    dy1 = h;
    if (yd + dy0 < 0) dy0 = -yd;
    if (yd + dy1 > dh) dy1 = dh - yd;
    if (xs + dx0 < 0) dx0 = -xs;
    if (xs + dx1 > sw) dx1 = sw - xs;
    if (ys + dy0 < 0) dy0 = -ys;
    if (ys + dy1 > sh) dy1 = sh - ys;
    /* A blit to the screen obeys the current clip rectangle (the guest sets
     * it right before the blit and animates it, e.g. Tank City's banner). */
    if (dst == MRE_FB_BASE) {
        if (xd + dx0 < rt->gfx.clip_x0) dx0 = rt->gfx.clip_x0 - xd;
        if (xd + dx1 > rt->gfx.clip_x1) dx1 = rt->gfx.clip_x1 - xd;
        if (yd + dy0 < rt->gfx.clip_y0) dy0 = rt->gfx.clip_y0 - yd;
        if (yd + dy1 > rt->gfx.clip_y1) dy1 = rt->gfx.clip_y1 - yd;
    }
    if (dx1 <= dx0 || dy1 <= dy0) {
        return;
    }
    for (dy = dy0; dy < dy1; dy++) {
        int x = dx0;
        const int sy = ys + dy;
        const int ty = yd + dy;
        while (x < dx1) {
            int chunk = dx1 - x;
            const int bytes = chunk * 2;
            const u32 saddr = src + (u32)((sy * sw + xs + x) * 2);
            const u32 daddr = dst + (u32)((ty * dw + xd + x) * 2);
            if (bytes > (int)sizeof(row)) {
                chunk = (int)sizeof(row) / 2;
            }
            {
                const u32 n = (u32)chunk * 2u;
                if (!mcr_arm_read_bytes(&rt->cpu, saddr, row, n) ||
                    !mcr_arm_write_bytes(&rt->cpu, daddr, row, n)) {
                    break;
                }
            }
            x += chunk;
            rt->gfx.pixels_written += (u32)chunk;
        }
    }
    rt->gfx.blts++;
}
