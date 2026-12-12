/* MasstelOS - MRE graphics bridge.
 *
 * The guest draws with vm_graphic_* calls. We keep one RGB565 screen buffer in
 * the runtime (240x320 = 150 KiB) and the caller blits it to mos_fb. Layer
 * calls are recorded but a layer handle is a placeholder: no verified evidence
 * says what a layer actually contains, and inventing a pixel format would give
 * the app a pointer it cannot safely use.
 *
 * Colour: vm_graphic_setcolor takes a pointer to a structure whose first half
 * word is the RGB565 value (that is what the host harness reads, and it is the
 * only reading that produced sane colours). We copy only those 2 bytes.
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
}

void mre_gfx_set_color(mre_runtime *rt, const u8 *raw8)
{
    if (rt == MOS_NULL || raw8 == MOS_NULL) {
        return;
    }
    rt->gfx.color = (u16)(raw8[0] | ((u16)raw8[1] << 8));
}

void mre_gfx_set_clip(mre_runtime *rt, int x, int y, int w, int h)
{
    if (rt == MOS_NULL) {
        return;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    rt->gfx.clip_x0 = x;
    rt->gfx.clip_y0 = y;
    rt->gfx.clip_x1 = x + w;
    rt->gfx.clip_y1 = y + h;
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
