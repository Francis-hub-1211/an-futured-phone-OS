/* Francis's OS - MRE graphics bridge (layers, canvases, drawing).
 *
 * The model follows the MRE SDK header vmgraph.h:
 *
 *   Layers   vm_graphic_create_layer(x, y, w, h, trans) returns a handle
 *            (0, 1, ...). Each layer is an RGB565 buffer in guest memory, so
 *            the guest can draw into vm_graphic_get_layer_buffer(handle).
 *            Nothing reaches the display until vm_graphic_flush_layer(handles,
 *            count) composites the listed layers in order, skipping each
 *            layer's transparent colour.
 *   Canvas   vm_graphic_create_canvas / vm_graphic_load_image return a handle
 *            that IS the guest address of the canvas ("frame_buffer = hcanvas +
 *            signature + frame_prop", vmgraph.h). frame_prop sits at +8 and the
 *            RGB565 pixels at +32 (VM_CANVAS_DATA_OFFSET).
 *   Display  rt->gfx.screen, mapped at MRE_FB_BASE; what the host shows.
 *
 * Clip: vm_graphic_set_clip(x1, y1, x2, y2), inclusive corners in screen
 * coordinates, limits drawing into layers (a layer at (lx, ly) sees the clip
 * moved by -lx, -ly). Canvases are off-screen images and are not clipped.
 *
 * Transparency in vm_graphic_blt: the SDK says "just copy, no merge", but games
 * call vm_graphic_canvas_set_trans_color on sprite canvases and then blt them
 * over a background, which only works if the transparent colour is skipped.
 * So a source that is a canvas with a transparent colour skips those pixels.
 * Evidence: INFERRED (Super Mario sets it 359 times in 8 seconds).
 */
#include "mre_internal.h"

/* --------------------------------------------------------------- helpers -- */

/* Pixels at a guest address; an odd one is refused, since a halfword access
 * there would be a data abort on the phone. */
static u16 *host_px(mre_runtime *rt, u32 addr, u32 bytes)
{
    if (addr & 1u) {
        return MOS_NULL;
    }
    return (u16 *)(void *)mcr_arm_region_rw(&rt->cpu, addr, bytes);
}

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
    rt->gfx.font_id = 1;   /* vmgraph.h: VM_MEDIUM_FONT is the default */
    rt->gfx.images_refused = 0;
    rt->gfx.last_image_w = 0;
    rt->gfx.last_image_h = 0;
    rt->gfx.last_image_ctype = 0;
    rt->gfx.last_image_depth = 0;
    rt->gfx.last_image_drawn = 0;
    rt->gfx.blts = 0;
    rt->gfx.canvas_count = 0;
    rt->gfx.next_canvas_handle = 0;
    rt->gfx.flushes = 0;
    rt->gfx.alpha_layer = 0;
    rt->gfx.active_layer = 0;
    rt->gfx.key_color = 0xF81Fu;       /* magenta, the usual MRE colour key */
    for (i = 0; i < MRE_MAX_LAYERS; i++) {
        rt->gfx.layer[i].used = 0;
    }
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
    rt->gfx.clip_x0 = x1;
    rt->gfx.clip_y0 = y1;
    rt->gfx.clip_x1 = x2 + 1;
    rt->gfx.clip_y1 = y2 + 1;
}

void mre_gfx_reset_clip(mre_runtime *rt)
{
    rt->gfx.clip_x0 = 0;
    rt->gfx.clip_y0 = 0;
    rt->gfx.clip_x1 = MRE_SCREEN_W;
    rt->gfx.clip_y1 = MRE_SCREEN_H;
}

/* ---------------------------------------------------------------- canvases -- */

/* Header layout (32 bytes): "FOSCANV1" | struct frame_prop (20 bytes, natural
 * alignment: flag@0 left@2 top@4 width@6 height@8 delay@10 trans_index@12
 * trans_color@14 offset@16) | u8 has_trans | 3 spare | pixels. */
static const u8 k_sig[8] = {'F', 'O', 'S', 'C', 'A', 'N', 'V', '1'};

static int header_at(mre_runtime *rt, u32 base, mre_canvas *out)
{
    const u8 *h;
    u32 i, w, hh;
    if (base < MRE_HEAP_BASE || mre_mem_size(rt, base) < MRE_CANVAS_HDR) {
        return 0;                       /* not the start of a live heap block */
    }
    h = mcr_arm_region_of(&rt->cpu, base, MRE_CANVAS_HDR);
    if (h == MOS_NULL) {
        return 0;
    }
    for (i = 0; i < 8u; i++) {
        if (h[i] != k_sig[i]) {
            return 0;
        }
    }
    w = (u32)h[8 + 6] | ((u32)h[8 + 7] << 8);
    hh = (u32)h[8 + 8] | ((u32)h[8 + 9] << 8);
    if (w == 0 || hh == 0 || MRE_CANVAS_HDR + w * hh * 2u > mre_mem_size(rt, base)) {
        return 0;                       /* header overwritten by the guest */
    }
    out->base = base;
    out->w = w;
    out->h = hh;
    out->trans = h[28] ? (s32)((u32)h[8 + 14] | ((u32)h[8 + 15] << 8)) : MRE_NO_TRANS;
    return 1;
}

/* A handle, or the address of a canvas's pixels (what get_canvas_buffer gave). */
static mre_canvas *canvas_find(mre_runtime *rt, u32 addr)
{
    if (addr == 0) {
        return MOS_NULL;
    }
    if (header_at(rt, addr, &rt->gfx.view)) {
        return &rt->gfx.view;
    }
    if (addr >= MRE_CANVAS_HDR && header_at(rt, addr - MRE_CANVAS_HDR, &rt->gfx.view)) {
        return &rt->gfx.view;
    }
    return MOS_NULL;
}

mre_canvas *mre_gfx_canvas_by_handle(mre_runtime *rt, u32 handle)
{
    return rt == MOS_NULL ? MOS_NULL : canvas_find(rt, handle);
}

static void write_header(mre_runtime *rt, u32 base, u32 w, u32 h, s32 trans)
{
    u8 hd[MRE_CANVAS_HDR];
    u32 i;
    const u16 t = trans == MRE_NO_TRANS ? 0u : (u16)trans;
    for (i = 0; i < MRE_CANVAS_HDR; i++) {
        hd[i] = i < 8u ? k_sig[i] : 0;
    }
    hd[8 + 0] = 1;                                  /* frame beginning */
    hd[8 + 6] = (u8)(w & 0xFF); hd[8 + 7] = (u8)((w >> 8) & 0xFF);
    hd[8 + 8] = (u8)(h & 0xFF); hd[8 + 9] = (u8)((h >> 8) & 0xFF);
    hd[8 + 14] = (u8)(t & 0xFF); hd[8 + 15] = (u8)(t >> 8);
    mre_wr32(&hd[8 + 16], w * h * 2u);
    hd[28] = trans == MRE_NO_TRANS ? 0u : 1u;
    mcr_arm_write_bytes(&rt->cpu, base, hd, MRE_CANVAS_HDR);
}

/* New canvas of w x h; returns its handle (guest address) or 0. */
u32 mre_gfx_create_canvas(mre_runtime *rt, u32 w, u32 h)
{
    u32 base;
    if (rt == MOS_NULL || w == 0 || h == 0 || w > 2048u || h > 2048u) {
        return 0;
    }
    base = mre_mem_alloc(rt, MRE_CANVAS_HDR + w * h * 2u);
    if (base == 0) {
        return 0;
    }
    write_header(rt, base, w, h, MRE_NO_TRANS);
    rt->gfx.canvas_count++;
    return base;
}

void mre_gfx_canvas_set_trans(mre_runtime *rt, mre_canvas *c, s32 trans)
{
    c->trans = trans < 0 ? MRE_NO_TRANS : (s32)(trans & 0xFFFF);
    write_header(rt, c->base, c->w, c->h, c->trans);
}

void mre_gfx_release_canvas(mre_runtime *rt, u32 handle)
{
    mre_canvas *c = canvas_find(rt, handle);
    if (c == MOS_NULL || c->base != handle) {
        return;
    }
    {
        const u8 zero[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        mcr_arm_write_bytes(&rt->cpu, c->base, zero, 8);   /* stale handle stops matching */
    }
    mre_mem_free(rt, c->base);
    if (rt->gfx.canvas_count > 0) {
        rt->gfx.canvas_count--;
    }
}

u32 mre_gfx_canvas_pixels(const mre_canvas *c)
{
    return c->base + MRE_CANVAS_HDR;
}

/* ----------------------------------------------------------------- layers -- */

static mre_layer *layer_get(mre_runtime *rt, s32 handle)
{
    if (handle < 0 || handle >= MRE_MAX_LAYERS || !rt->gfx.layer[handle].used) {
        return MOS_NULL;
    }
    return &rt->gfx.layer[handle];
}

/* mode: 0 plain create_layer, 1 VM_BASE_LAYER, 2 VM_FAST_LAYER, 3 VM_BUF,
 * 4 VM_CREATE_CANVAS (vmgraph.h vm_layer_mode). Returns a handle >= 0 or -1. */
s32 mre_gfx_create_layer(mre_runtime *rt, int x, int y, int w, int h, s32 trans,
                         u32 mode, u32 buf)
{
    s32 i;
    mre_layer *l;
    if (rt == MOS_NULL || w <= 0 || h <= 0 || w > 2048 || h > 2048) {
        return -1;
    }
    for (i = 0; i < MRE_MAX_LAYERS; i++) {
        if (!rt->gfx.layer[i].used) {
            break;
        }
    }
    if (i == MRE_MAX_LAYERS) {
        return -1;
    }
    l = &rt->gfx.layer[i];
    l->owns_canvas = 0;
    l->canvas = 0;
    if (mode == 3u && buf != 0) {
        l->buf = buf;
    } else if (mode == 4u) {
        const u32 cv = mre_gfx_create_canvas(rt, (u32)w, (u32)h);
        if (cv == 0) {
            return -1;
        }
        l->buf = cv + MRE_CANVAS_HDR;
        l->owns_canvas = 1;
        l->canvas = cv;
    } else {
        l->buf = mre_mem_alloc(rt, (u32)w * (u32)h * 2u);
        if (l->buf == 0) {
            return -1;
        }
    }
    l->used = 1;
    l->x = x;
    l->y = y;
    l->w = w;
    l->h = h;
    l->trans = trans < 0 ? MRE_NO_TRANS : (s32)(trans & 0xFFFF);
    return i;
}

s32 mre_gfx_delete_layer(mre_runtime *rt, s32 handle)
{
    mre_layer *l = layer_get(rt, handle);
    if (l == MOS_NULL) {
        return -1;
    }
    if (l->owns_canvas) {
        mre_gfx_release_canvas(rt, l->canvas);
    } else {
        mre_mem_free(rt, l->buf);
    }
    l->used = 0;
    return 0;
}

u32 mre_gfx_get_layer_buffer(mre_runtime *rt, u32 handle)
{
    mre_layer *l = layer_get(rt, (s32)handle);
    return l != MOS_NULL ? l->buf : 0u;
}

s32 mre_gfx_layer_set_trans(mre_runtime *rt, s32 handle, s32 trans)
{
    mre_layer *l = layer_get(rt, handle);
    if (l == MOS_NULL) {
        return -1;
    }
    l->trans = trans < 0 ? MRE_NO_TRANS : (s32)(trans & 0xFFFF);
    return 0;
}

s32 mre_gfx_translate_layer(mre_runtime *rt, s32 handle, int x, int y)
{
    mre_layer *l = layer_get(rt, handle);
    if (l == MOS_NULL) {
        return -1;
    }
    l->x = x;
    l->y = y;
    return 0;
}

s32 mre_gfx_layer_exists(mre_runtime *rt, s32 handle)
{
    return layer_get(rt, handle) != MOS_NULL;
}

/* ---------------------------------------------------------------- surfaces -- */

int mre_gfx_layer_surf(mre_runtime *rt, s32 handle, mre_surf *s)
{
    mre_layer *l = layer_get(rt, handle);
    if (l == MOS_NULL) {
        return 0;
    }
    s->px = host_px(rt, l->buf, (u32)l->w * (u32)l->h * 2u);
    if (s->px == MOS_NULL) {
        return 0;
    }
    s->addr = l->buf;
    s->w = l->w;
    s->h = l->h;
    s->ox = l->x;
    s->oy = l->y;
    s->clipped = 1;
    s->trans = l->trans;
    return 1;
}

/* A guest pixel pointer: the display, a layer buffer or a canvas. */
int mre_gfx_buf_surf(mre_runtime *rt, u32 addr, mre_surf *s)
{
    s32 i;
    mre_canvas *c;
    if (addr == 0) {
        return 0;
    }
    if (addr == MRE_FB_BASE && rt->gfx.screen != MOS_NULL) {
        s->px = rt->gfx.screen;
        s->addr = addr;
        s->w = MRE_SCREEN_W;
        s->h = MRE_SCREEN_H;
        s->ox = 0;
        s->oy = 0;
        s->clipped = 1;
        s->trans = MRE_NO_TRANS;
        return 1;
    }
    for (i = 0; i < MRE_MAX_LAYERS; i++) {
        if (rt->gfx.layer[i].used && rt->gfx.layer[i].buf == addr) {
            return mre_gfx_layer_surf(rt, i, s);
        }
    }
    c = canvas_find(rt, addr);
    if (c != MOS_NULL) {
        s->px = host_px(rt, c->base + MRE_CANVAS_HDR, c->w * c->h * 2u);
        if (s->px == MOS_NULL) {
            return 0;
        }
        s->addr = c->base + MRE_CANVAS_HDR;
        s->w = (int)c->w;
        s->h = (int)c->h;
        s->ox = 0;
        s->oy = 0;
        s->clipped = 0;
        s->trans = c->trans;
        return 1;
    }
    return 0;
}

/* Pixels a draw may touch on s: the surface, cut by the clip if it applies. */
static void bounds(const mre_runtime *rt, const mre_surf *s, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = 0;
    *y0 = 0;
    *x1 = s->w;
    *y1 = s->h;
    if (s->clipped) {
        const int cx0 = rt->gfx.clip_x0 - s->ox;
        const int cy0 = rt->gfx.clip_y0 - s->oy;
        const int cx1 = rt->gfx.clip_x1 - s->ox;
        const int cy1 = rt->gfx.clip_y1 - s->oy;
        if (cx0 > *x0) *x0 = cx0;
        if (cy0 > *y0) *y0 = cy0;
        if (cx1 < *x1) *x1 = cx1;
        if (cy1 < *y1) *y1 = cy1;
    }
}

static void touched(mre_runtime *rt, const mre_surf *s, u32 n)
{
    if (s->px == rt->gfx.screen) {
        rt->gfx.pixels_written += n;
    }
}

/* ------------------------------------------------------------ primitives -- */

void mre_gfx_pixel(mre_runtime *rt, const mre_surf *s, int x, int y, u16 c)
{
    int x0, y0, x1, y1;
    bounds(rt, s, &x0, &y0, &x1, &y1);
    if (x < x0 || y < y0 || x >= x1 || y >= y1) {
        return;
    }
    s->px[y * s->w + x] = c;
    touched(rt, s, 1);
}

void mre_gfx_blend(mre_runtime *rt, const mre_surf *s, int x, int y,
                   u8 r, u8 g, u8 b, u8 a)
{
    int x0, y0, x1, y1;
    u16 src;
    u16 *p;
    if (a == 0) {
        return;
    }
    bounds(rt, s, &x0, &y0, &x1, &y1);
    if (x < x0 || y < y0 || x >= x1 || y >= y1) {
        return;
    }
    src = (u16)(((u16)(r >> 3) << 11) | ((u16)(g >> 2) << 5) | (u16)(b >> 3));
    p = &s->px[y * s->w + x];
    if (a == 255) {
        *p = src;
    } else {
        const u32 d = *p;
        const u32 dr = (d >> 11) & 0x1Fu, dg = (d >> 5) & 0x3Fu, db = d & 0x1Fu;
        const u32 sr = (src >> 11) & 0x1Fu, sg = (src >> 5) & 0x3Fu, sb = src & 0x1Fu;
        const u32 ia = 255u - a;
        *p = (u16)((((sr * a + dr * ia) / 255u) << 11) |
                   (((sg * a + dg * ia) / 255u) << 5) | ((sb * a + db * ia) / 255u));
    }
    touched(rt, s, 1);
}

void mre_gfx_fill(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h, u16 c)
{
    int x0, y0, x1, y1;
    int row;
    bounds(rt, s, &x0, &y0, &x1, &y1);
    if (x > x0) x0 = x;
    if (y > y0) y0 = y;
    if (x + w < x1) x1 = x + w;
    if (y + h < y1) y1 = y + h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    rt->gfx.fills++;
    for (row = y0; row < y1; row++) {
        u16 *line = &s->px[row * s->w];
        int col;
        for (col = x0; col < x1; col++) {
            line[col] = c;
        }
    }
    touched(rt, s, (u32)(x1 - x0) * (u32)(y1 - y0));
}

void mre_gfx_frame(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h, u16 c)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    rt->gfx.rects++;
    mre_gfx_fill(rt, s, x, y, w, 1, c);
    mre_gfx_fill(rt, s, x, y + h - 1, w, 1, c);
    mre_gfx_fill(rt, s, x, y, 1, h, c);
    mre_gfx_fill(rt, s, x + w - 1, y, 1, h, c);
}

void mre_gfx_line(mre_runtime *rt, const mre_surf *s, int x0, int y0, int x1, int y1, u16 c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int guard = 0;
    for (;;) {
        mre_gfx_pixel(rt, s, x0, y0, c);
        if ((x0 == x1 && y0 == y1) || ++guard > 8192) {
            break;
        }
        {
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
    }
}

/* Integer square root, for the ellipse spans. */
static int isqrt_i(int v)
{
    int r = 0;
    int bit = 1 << 30;
    if (v <= 0) {
        return 0;
    }
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

void mre_gfx_ellipse(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h,
                     u16 c, int fill)
{
    /* Span per row of the ellipse inscribed in (x, y, w, h). */
    const int a2 = w * w;
    const int b2 = h * h;
    int row;
    int prev_l = 0, prev_r = 0;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        return;
    }
    for (row = 0; row < h; row++) {
        /* (2X/w)^2 + (2Y/h)^2 <= 1 with Y at the row centre */
        const int yy = 2 * row + 1 - h;
        const int rem = b2 - yy * yy;
        const int half = rem <= 0 ? 0 : isqrt_i((int)(((long long)a2 * rem) / b2)) / 2;
        const int l = x + w / 2 - half;
        const int r = x + (w - 1) / 2 + half;
        if (fill) {
            mre_gfx_fill(rt, s, l, y + row, r - l + 1, 1, c);
        } else {
            if (row == 0 || row == h - 1) {
                mre_gfx_fill(rt, s, l, y + row, r - l + 1, 1, c);
            } else {
                const int pl = prev_l < l ? prev_l : l;
                const int pr = prev_r > r ? prev_r : r;
                mre_gfx_fill(rt, s, pl, y + row, l - pl + 1, 1, c);
                mre_gfx_fill(rt, s, r, y + row, pr - r + 1, 1, c);
            }
        }
        prev_l = l;
        prev_r = r;
    }
}

void mre_gfx_roundrect(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h,
                       int corner, u16 c, int fill)
{
    int row;
    if (w <= 0 || h <= 0) {
        return;
    }
    if (corner < 0) corner = 0;
    if (corner * 2 > w) corner = w / 2;
    if (corner * 2 > h) corner = h / 2;
    for (row = 0; row < h; row++) {
        int inset = 0;
        const int d = row < corner ? corner - row : (row >= h - corner ? row - (h - corner - 1) : 0);
        if (d > 0) {
            inset = corner - isqrt_i(corner * corner - d * d);
        }
        if (fill || row == 0 || row == h - 1) {
            mre_gfx_fill(rt, s, x + inset, y + row, w - 2 * inset, 1, c);
        } else {
            mre_gfx_pixel(rt, s, x + inset, y + row, c);
            mre_gfx_pixel(rt, s, x + w - 1 - inset, y + row, c);
        }
    }
}

/* Polygon from guest vm_graphic_point {s16 x, s16 y} array. Even-odd fill. */
void mre_gfx_polygon(mre_runtime *rt, const mre_surf *s, u32 pts, int n, u16 c, int fill)
{
    s32 px[64];
    s32 py[64];
    int i;
    int ymin = 0x7FFF, ymax = -0x7FFF;
    if (n < 2) {
        return;
    }
    if (n > 64) {
        n = 64;
    }
    for (i = 0; i < n; i++) {
        u8 raw[4];
        if (!mcr_arm_read_bytes(&rt->cpu, pts + (u32)i * 4u, raw, 4)) {
            return;
        }
        px[i] = (s32)(s16)(u16)(raw[0] | (raw[1] << 8));
        py[i] = (s32)(s16)(u16)(raw[2] | (raw[3] << 8));
        if (py[i] < ymin) ymin = py[i];
        if (py[i] > ymax) ymax = py[i];
    }
    if (!fill) {
        for (i = 0; i < n; i++) {
            const int j = (i + 1) % n;
            mre_gfx_line(rt, s, px[i], py[i], px[j], py[j], c);
        }
        return;
    }
    if (ymin < -1024) ymin = -1024;
    if (ymax > 4096) ymax = 4096;
    {
        int y;
        for (y = ymin; y <= ymax; y++) {
            s32 xs[64];
            int k = 0;
            for (i = 0; i < n; i++) {
                const int j = (i + 1) % n;
                const s32 ya = py[i], yb = py[j];
                if ((ya <= y && yb > y) || (yb <= y && ya > y)) {
                    xs[k++] = px[i] + (s32)(((long long)(y - ya) * (px[j] - px[i])) / (yb - ya));
                }
            }
            /* insertion sort of the crossings */
            {
                int a, b;
                for (a = 1; a < k; a++) {
                    const s32 v = xs[a];
                    b = a - 1;
                    while (b >= 0 && xs[b] > v) {
                        xs[b + 1] = xs[b];
                        b--;
                    }
                    xs[b + 1] = v;
                }
            }
            for (i = 0; i + 1 < k; i += 2) {
                mre_gfx_fill(rt, s, xs[i], y, xs[i + 1] - xs[i] + 1, 1, c);
            }
        }
    }
}

/* -------------------------------------------------------------- blitting -- */

/* Copies a w x h block from src (xs, ys) to dst (xd, yd). alpha 255 copies;
 * lower values blend. Source pixels equal to the source's transparent colour
 * are skipped. transform: 0 none, 1 mirror x, 2 mirror y, 90/180/270 rotate
 * clockwise (then w, h are the source size). */
void mre_gfx_blit(mre_runtime *rt, const mre_surf *dst, int xd, int yd,
                  const mre_surf *src, int xs, int ys, int w, int h,
                  u32 alpha, int transform)
{
    int x0, y0, x1, y1;
    int oy, ox;
    int ow, oh;
    u32 n = 0;
    if (w <= 0 || h <= 0) {
        return;
    }
    if (alpha > 255u) {
        alpha = 255u;
    }
    ow = (transform == 90 || transform == 270) ? h : w;
    oh = (transform == 90 || transform == 270) ? w : h;
    bounds(rt, dst, &x0, &y0, &x1, &y1);
    if (transform == 0 && alpha == 255u) {
        /* Plain copy, the common case (sprites, layer flushes): clip the
         * rectangle once, then copy rows, skipping the transparent colour. */
        int cx0 = xd, cy0 = yd, cx1 = xd + w, cy1 = yd + h;
        int row;
        if (cx0 < x0) cx0 = x0;
        if (cy0 < y0) cy0 = y0;
        if (cx1 > x1) cx1 = x1;
        if (cy1 > y1) cy1 = y1;
        /* keep the source inside its surface */
        if (xs + (cx0 - xd) < 0) cx0 = xd - xs;
        if (ys + (cy0 - yd) < 0) cy0 = yd - ys;
        if (xs + (cx1 - xd) > src->w) cx1 = xd + src->w - xs;
        if (ys + (cy1 - yd) > src->h) cy1 = yd + src->h - ys;
        if (cx0 >= cx1 || cy0 >= cy1) {
            rt->gfx.blts++;
            return;
        }
        for (row = cy0; row < cy1; row++) {
            const u16 *sp = &src->px[(ys + row - yd) * src->w + xs + (cx0 - xd)];
            u16 *dp = &dst->px[row * dst->w + cx0];
            int k;
            const int len = cx1 - cx0;
            if (src->trans == MRE_NO_TRANS) {
                for (k = 0; k < len; k++) {
                    dp[k] = sp[k];
                }
            } else {
                const u16 t = (u16)src->trans;
                for (k = 0; k < len; k++) {
                    if (sp[k] != t) {
                        dp[k] = sp[k];
                    }
                }
            }
        }
        rt->gfx.blts++;
        touched(rt, dst, (u32)(cx1 - cx0) * (u32)(cy1 - cy0));
        return;
    }
    for (oy = 0; oy < oh; oy++) {
        const int ty = yd + oy;
        if (ty < y0 || ty >= y1) {
            continue;
        }
        for (ox = 0; ox < ow; ox++) {
            const int tx = xd + ox;
            int sx, sy;
            u16 p;
            if (tx < x0 || tx >= x1) {
                continue;
            }
            switch (transform) {
            case 1:   sx = w - 1 - ox; sy = oy; break;
            case 2:   sx = ox; sy = h - 1 - oy; break;
            case 90:  sx = oy; sy = h - 1 - ox; break;
            case 180: sx = w - 1 - ox; sy = h - 1 - oy; break;
            case 270: sx = w - 1 - oy; sy = ox; break;
            default:  sx = ox; sy = oy; break;
            }
            sx += xs;
            sy += ys;
            if (sx < 0 || sy < 0 || sx >= src->w || sy >= src->h) {
                continue;
            }
            p = src->px[sy * src->w + sx];
            if (src->trans != MRE_NO_TRANS && p == (u16)src->trans) {
                continue;
            }
            if (alpha == 255u) {
                dst->px[ty * dst->w + tx] = p;
            } else {
                const u32 d = dst->px[ty * dst->w + tx];
                const u32 ia = 255u - alpha;
                const u32 r = (((p >> 11) & 0x1Fu) * alpha + ((d >> 11) & 0x1Fu) * ia) / 255u;
                const u32 g = (((p >> 5) & 0x3Fu) * alpha + ((d >> 5) & 0x3Fu) * ia) / 255u;
                const u32 b = ((p & 0x1Fu) * alpha + (d & 0x1Fu) * ia) / 255u;
                dst->px[ty * dst->w + tx] = (u16)((r << 11) | (g << 5) | b);
            }
            n++;
        }
    }
    rt->gfx.blts++;
    touched(rt, dst, n);
}

/* vm_graphic_blt / blt_ex / rotate / mirror take guest buffer pointers. */
void mre_gfx_blt(mre_runtime *rt, u32 dst, int xd, int yd, u32 src, int xs, int ys,
                 int w, int h, u32 alpha, int transform)
{
    mre_surf d, s;
    if (rt == MOS_NULL || !mre_gfx_buf_surf(rt, dst, &d) || !mre_gfx_buf_surf(rt, src, &s)) {
        return;
    }
    if (w < 0 || h < 0) {
        return;
    }
    mre_gfx_blit(rt, &d, xd, yd, &s, xs, ys, w, h, alpha, transform);
}

/* ------------------------------------------------------------------ flush -- */

/* Composites layers (guest array of handles) onto the display. */
s32 mre_gfx_flush(mre_runtime *rt, u32 handles_addr, u32 count)
{
    mre_surf disp;
    u32 i;
    int ox, oy;
    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL || count == 0 || count > MRE_MAX_LAYERS) {
        return -1;
    }
    disp.px = rt->gfx.screen;
    disp.addr = MRE_FB_BASE;
    disp.w = MRE_SCREEN_W;
    disp.h = MRE_SCREEN_H;
    disp.ox = 0;
    disp.oy = 0;
    disp.clipped = 0;
    disp.trans = MRE_NO_TRANS;
    for (i = 0; i < count; i++) {
        u32 h = 0;
        mre_surf s;
        if (!mcr_arm_read_u32(&rt->cpu, handles_addr + i * 4u, &h) ||
            !mre_gfx_layer_surf(rt, (s32)h, &s)) {
            continue;
        }
        /* Layer 0 of a flush is opaque: it is what the screen shows. */
        if (i == 0) {
            s.trans = MRE_NO_TRANS;
        }
        ox = s.ox;
        oy = s.oy;
        s.clipped = 0;
        mre_gfx_blit(rt, &disp, ox, oy, &s, 0, 0, s.w, s.h, 255u, 0);
    }
    rt->gfx.flushes++;
    rt->gfx.pixels_written += 1;     /* the display changed */
    return 0;
}

/* Fills a layer with its transparent colour (black when it has none). */
s32 mre_gfx_clear_layer(mre_runtime *rt, s32 handle)
{
    mre_surf s;
    int i;
    if (!mre_gfx_layer_surf(rt, handle, &s)) {
        return -1;
    }
    for (i = 0; i < s.w * s.h; i++) {
        s.px[i] = s.trans == MRE_NO_TRANS ? 0u : (u16)s.trans;
    }
    return 0;
}

/* What the host should show: the display once the app has flushed, before
 * that the base layer (an app that draws but never flushes still shows). */
const u16 *mre_gfx_visible(const mre_runtime *rt)
{
    if (rt->gfx.flushes == 0 && rt->gfx.layer[0].used) {
        const u8 *p = mcr_arm_region_of(&rt->cpu, rt->gfx.layer[0].buf,
                                        (u32)MRE_SCREEN_W * MRE_SCREEN_H * 2u);
        if (p != MOS_NULL && !(rt->gfx.layer[0].buf & 1u) && rt->gfx.layer[0].w == MRE_SCREEN_W &&
            rt->gfx.layer[0].h == MRE_SCREEN_H) {
            return (const u16 *)(const void *)p;
        }
    }
    return rt->gfx.screen;
}
