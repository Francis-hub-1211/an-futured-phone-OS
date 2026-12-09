/* MasstelOS - MCR GraphicsBridge implementation. */
#include "mcr_gfx.h"

static void dirty_none(mcr_gfx *g)
{
    g->dx0 = 0;
    g->dy0 = 0;
    g->dx1 = 0;
    g->dy1 = 0;
}

static void dirty_add(mcr_gfx *g, int x0, int y0, int x1, int y1)
{
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    if (g->dx1 <= g->dx0 || g->dy1 <= g->dy0) {
        g->dx0 = x0;
        g->dy0 = y0;
        g->dx1 = x1;
        g->dy1 = y1;
        return;
    }
    if (x0 < g->dx0) g->dx0 = x0;
    if (y0 < g->dy0) g->dy0 = y0;
    if (x1 > g->dx1) g->dx1 = x1;
    if (y1 > g->dy1) g->dy1 = y1;
}

mcr_status mcr_gfx_init(mcr_gfx *g, mcr_mem *mem, const mcr_profile *prof, mos_fb *fb)
{
    int i;

    if (g == MOS_NULL || mem == MOS_NULL || prof == MOS_NULL || fb == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (fb->pixels == MOS_NULL || fb->width <= 0 || fb->height <= 0) {
        return MCR_ERR_ARG;
    }
    g->mem = mem;
    g->profile = prof;
    g->fb = fb;
    g->pixels_used = 0;
    g->flush_calls = 0;
    g->pixels_flushed = 0;
    g->layers_created = 0;
    dirty_none(g);
    for (i = 0; i < MCR_MAX_LAYERS; i++) {
        g->layers[i].used = 0;
        g->layers[i].pixels = MOS_NULL;
        g->layers[i].pixel_count = 0;
    }
    g->ready = 1;
    return MCR_OK;
}

void mcr_gfx_shutdown(mcr_gfx *g)
{
    int i;
    if (g == MOS_NULL) {
        return;
    }
    /* Pixels live in the arena; dropping the references is enough. */
    for (i = 0; i < MCR_MAX_LAYERS; i++) {
        g->layers[i].used = 0;
        g->layers[i].pixels = MOS_NULL;
        g->layers[i].pixel_count = 0;
    }
    g->pixels_used = 0;
    g->ready = 0;
}

int mcr_gfx_create_layer(mcr_gfx *g, int x, int y, int w, int h, int trans)
{
    int i;
    u32 pixels, bytes;
    u16 *buf;

    if (g == MOS_NULL || !g->ready || w <= 0 || h <= 0) {
        return -MCR_ERR_ARG;
    }
    if (w > g->fb->width || h > g->fb->height) {
        return -MCR_ERR_LIMIT;
    }
    pixels = (u32)w * (u32)h;
    if (g->profile->gfx_max_layers == 0 || g->profile->gfx_max_layers > MCR_MAX_LAYERS) {
        return -MCR_ERR_LIMIT;
    }
    if (g->pixels_used + pixels > g->profile->gfx_pixel_budget) {
        /* The budget is the profile's answer to "no 48 MB phone holds four
         * full-screen layers"; refuse instead of degrading silently. */
        return -MCR_ERR_NO_MEM;
    }

    for (i = 0; i < g->profile->gfx_max_layers; i++) {
        if (!g->layers[i].used) {
            bytes = pixels * 2u;
            buf = (u16 *)mcr_mem_alloc(g->mem, MCR_TAG_GFX, bytes);
            if (buf == MOS_NULL) {
                return -MCR_ERR_NO_MEM;
            }
            g->layers[i].used = 1;
            g->layers[i].opaque = (u8)(trans < 0);
            g->layers[i].visible = 1;
            g->layers[i].x = x;
            g->layers[i].y = y;
            g->layers[i].w = w;
            g->layers[i].h = h;
            g->layers[i].trans = trans;
            g->layers[i].pixels = buf;
            g->layers[i].pixel_count = pixels;
            g->pixels_used += pixels;
            g->layers_created++;
            /* A new layer is not visible until the app flushes it. */
            return i;
        }
    }
    return -MCR_ERR_LIMIT;
}

const mcr_layer *mcr_gfx_layer(const mcr_gfx *g, int handle)
{
    if (g == MOS_NULL || handle < 0 || handle >= MCR_MAX_LAYERS) {
        return MOS_NULL;
    }
    if (!g->layers[handle].used) {
        return MOS_NULL;
    }
    return &g->layers[handle];
}

u16 *mcr_gfx_layer_pixels(mcr_gfx *g, int handle)
{
    const mcr_layer *l = mcr_gfx_layer(g, handle);
    return l == MOS_NULL ? MOS_NULL : l->pixels;
}

mcr_status mcr_gfx_delete_layer(mcr_gfx *g, int handle)
{
    mcr_layer *l;

    if (g == MOS_NULL || handle < 0 || handle >= MCR_MAX_LAYERS) {
        return MCR_ERR_ARG;
    }
    l = &g->layers[handle];
    if (!l->used) {
        return MCR_ERR_STATE;
    }
    if (g->pixels_used >= l->pixel_count) {
        g->pixels_used -= l->pixel_count;
    }
    l->used = 0;
    l->visible = 0;
    l->pixels = MOS_NULL;
    l->pixel_count = 0;
    /* The arena bytes are not returned one by one; they come back at close. */
    return MCR_OK;
}

mcr_status mcr_gfx_fill(mcr_gfx *g, int handle, int x, int y, int w, int h, u16 color)
{
    mcr_layer *l;
    int row, col, y1, x1;

    if (g == MOS_NULL || handle < 0 || handle >= MCR_MAX_LAYERS) {
        return MCR_ERR_ARG;
    }
    l = &g->layers[handle];
    if (!l->used) {
        return MCR_ERR_STATE;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > l->w) w = l->w - x;
    if (y + h > l->h) h = l->h - y;
    if (w <= 0 || h <= 0) {
        return MCR_OK;
    }
    y1 = y + h;
    x1 = x + w;
    for (row = y; row < y1; row++) {
        u16 *p = l->pixels + (u32)row * (u32)l->w;
        for (col = x; col < x1; col++) {
            p[col] = color;
        }
    }
    return MCR_OK;
}

mcr_status mcr_gfx_clear(mcr_gfx *g, int handle, u16 color)
{
    const mcr_layer *l = mcr_gfx_layer(g, handle);
    if (l == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    return mcr_gfx_fill(g, handle, 0, 0, l->w, l->h, color);
}

mcr_status mcr_gfx_flush(mcr_gfx *g, const int *handles, int count)
{
    int i;
    int total_pixels = 0;

    if (g == MOS_NULL || !g->ready || handles == MOS_NULL || count <= 0) {
        return MCR_ERR_ARG;
    }
    if (count > MCR_MAX_LAYERS) {
        count = MCR_MAX_LAYERS;
    }

    for (i = 0; i < count; i++) {
        int h = handles[i];
        const mcr_layer *l;
        int y0, y1, x0, x1, row, col;

        if (h < 0 || h >= MCR_MAX_LAYERS) {
            continue;
        }
        l = &g->layers[h];
        if (!l->used || !l->visible) {
            continue;
        }

        x0 = l->x < 0 ? 0 : l->x;
        y0 = l->y < 0 ? 0 : l->y;
        x1 = l->x + l->w;
        y1 = l->y + l->h;
        if (x1 > g->fb->width) x1 = g->fb->width;
        if (y1 > g->fb->height) y1 = g->fb->height;
        if (x1 <= x0 || y1 <= y0) {
            continue;
        }

        for (row = y0; row < y1; row++) {
            u16 *dst = g->fb->pixels + (u32)row * (u32)g->fb->width;
            const u16 *src = l->pixels + (u32)(row - l->y) * (u32)l->w;
            for (col = x0; col < x1; col++) {
                u16 c = src[col - l->x];
                if (!l->opaque && (int)c == l->trans) {
                    continue;   /* transparent pixel keeps what is below   */
                }
                dst[col] = c;
            }
        }
        total_pixels += (x1 - x0) * (y1 - y0);
        dirty_add(g, x0, y0, x1, y1);
    }

    g->flush_calls++;
    g->pixels_flushed += (u32)total_pixels;
    return MCR_OK;
}

int mcr_gfx_take_dirty(mcr_gfx *g, int *x, int *y, int *w, int *h)
{
    if (g == MOS_NULL) {
        return 0;
    }
    if (g->dx1 <= g->dx0 || g->dy1 <= g->dy0) {
        return 0;
    }
    if (x != MOS_NULL) *x = g->dx0;
    if (y != MOS_NULL) *y = g->dy0;
    if (w != MOS_NULL) *w = g->dx1 - g->dx0;
    if (h != MOS_NULL) *h = g->dy1 - g->dy0;
    dirty_none(g);
    return 1;
}
