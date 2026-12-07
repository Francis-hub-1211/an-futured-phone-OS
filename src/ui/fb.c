#include "mos_fb.h"

#include "mos_string.h"

void mos_fb_attach(mos_fb *fb, u16 *pixels, int width, int height)
{
    fb->pixels = pixels;
    fb->width = width;
    fb->height = height;
}

void mos_fb_clear(const mos_fb *fb, u16 color)
{
    mos_fb_fill(fb, 0, 0, fb->width, fb->height, color);
}

void mos_fb_pixel(const mos_fb *fb, int x, int y, u16 color)
{
    if (fb->pixels == MOS_NULL || x < 0 || y < 0 || x >= fb->width || y >= fb->height) {
        return;
    }
    fb->pixels[y * fb->width + x] = color;
}

void mos_fb_fill(const mos_fb *fb, int x, int y, int w, int h, u16 color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;

    if (fb->pixels == MOS_NULL) {
        return;
    }
    if (x1 > fb->width) {
        x1 = fb->width;
    }
    if (y1 > fb->height) {
        y1 = fb->height;
    }
    for (int row = y0; row < y1; row++) {
        u16 *line = fb->pixels + row * fb->width;
        for (int col = x0; col < x1; col++) {
            line[col] = color;
        }
    }
}

void mos_fb_frame(const mos_fb *fb, int x, int y, int w, int h, u16 color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    mos_fb_fill(fb, x, y, w, 1, color);
    mos_fb_fill(fb, x, y + h - 1, w, 1, color);
    mos_fb_fill(fb, x, y, 1, h, color);
    mos_fb_fill(fb, x + w - 1, y, 1, h, color);
}

/* Interpolates per channel. (An earlier version picked one of the two colours,
 * which drew the gradient upside down in two flat bands: the first half came out
 * as `bottom`.) Three multiplies per row, once per pixel is still cheap enough
 * on a 1 GHz Cortex-A7 for a 240x320 background. */
static u16 blend565(u16 top, u16 bottom, int step, int steps)
{
    if (steps <= 1 || step <= 0) {
        return top;
    }
    if (step >= steps - 1) {
        return bottom;
    }
    const int tr = (top >> 11) & 0x1F;
    const int tg = (top >> 5) & 0x3F;
    const int tb = top & 0x1F;
    const int br = (bottom >> 11) & 0x1F;
    const int bg = (bottom >> 5) & 0x3F;
    const int bb = bottom & 0x1F;
    const int span = steps - 1;
    const int r = tr + (br - tr) * step / span;
    const int g = tg + (bg - tg) * step / span;
    const int b = tb + (bb - tb) * step / span;
    return (u16)((r << 11) | (g << 5) | b);
}

void mos_fb_gradient(const mos_fb *fb, int x, int y, int w, int h, u16 top, u16 bottom)
{
    if (h <= 0) {
        return;
    }
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            const u16 c = blend565(top, bottom, row, h);
            mos_fb_pixel(fb, x + col, y + row, c);
        }
    }
}

static int glyph_advance(int scale)
{
    return 6 * scale;
}

int mos_fb_text_width(const char *text, int scale)
{
    if (text == MOS_NULL || scale <= 0) {
        return 0;
    }
    const int n = (int)mos_strlen(text);
    if (n == 0) {
        return 0;
    }
    return n * glyph_advance(scale) - scale; /* no trailing column gap */
}

static void draw_glyph(const mos_fb *fb, int x, int y, u8 ch, u16 fg, int scale)
{
    u8 rows[7];
    mos_font_rows(ch, rows);
    for (int gy = 0; gy < 7; gy++) {
        for (int gx = 0; gx < 5; gx++) {
            if ((rows[gy] & (0x10u >> gx)) == 0) {
                continue;
            }
            mos_fb_fill(fb, x + gx * scale, y + gy * scale, scale, scale, fg);
        }
    }
}

int mos_fb_text(const mos_fb *fb, int x, int y, const char *text, u16 fg, int scale)
{
    if (text == MOS_NULL || scale <= 0) {
        return 0;
    }
    const int origin_x = x;
    for (const char *p = text; *p != '\0'; p++) {
        draw_glyph(fb, x, y, (u8)*p, fg, scale);
        x += glyph_advance(scale);
    }
    (void)origin_x;
    /* Report the drawn width (no trailing gap), matching mos_fb_text_width. */
    return mos_fb_text_width(text, scale);
}

int mos_fb_text_bg(const mos_fb *fb, int x, int y, const char *text, u16 fg, u16 bg, int scale)
{
    if (text == MOS_NULL || scale <= 0) {
        return 0;
    }
    const int w = mos_fb_text_width(text, scale);
    if (w > 0) {
        mos_fb_fill(fb, x, y, w, 7 * scale, bg);
    }
    return mos_fb_text(fb, x, y, text, fg, scale);
}

/* ---- panel wire format -------------------------------------------------- */

int mos_fb_blit_be565(mos_fb *fb, const u8 *src, int src_w, int src_h)
{
    if (fb == MOS_NULL || fb->pixels == MOS_NULL || src == MOS_NULL || src_w <= 0 ||
        src_h <= 0) {
        return 0;
    }
    int w = src_w < fb->width ? src_w : fb->width;
    int h = src_h < fb->height ? src_h : fb->height;
    if (w <= 0 || h <= 0) {
        return 0;
    }
    for (int row = 0; row < h; row++) {
        const u8 *line = src + (u32)row * (u32)src_w * 2u;
        u16 *dest = fb->pixels + row * fb->width;
        for (int col = 0; col < w; col++) {
            /* Big-endian on the wire, native u16 in RAM. */
            dest[col] = (u16)(((u16)line[col * 2] << 8) | (u16)line[col * 2 + 1]);
        }
    }
    return h;
}

u32 mos_fb_to_be565(const mos_fb *fb, u8 *dst, u32 cap)
{
    if (fb == MOS_NULL || fb->pixels == MOS_NULL || dst == MOS_NULL) {
        return 0;
    }
    const u32 count = (u32)(fb->width * fb->height);
    const u32 need = count * 2u;
    if (cap < need) {
        return 0;
    }
    for (u32 i = 0; i < count; i++) {
        const u16 c = fb->pixels[i];
        dst[i * 2u] = (u8)(c >> 8);
        dst[i * 2u + 1u] = (u8)(c & 0xFFu);
    }
    return need;
}
