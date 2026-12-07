/* MasstelOS - RGB565 framebuffer and drawing primitives.
 *
 * The framebuffer lives in RAM (240x320 RGB565 = 153,600 bytes) and is pushed to
 * the panel by the platform's panel_present hook. Nothing here knows a register
 * address, so the same code is exercised by host tests that dump a PNG.
 */
#ifndef MOS_FB_H
#define MOS_FB_H

#include "mos_types.h"

#define MOS_RGB565(r, g, b) \
    ((u16)((((u16)(r) & 0xF8) << 8) | (((u16)(g) & 0xFC) << 3) | (((u16)(b) & 0xF8) >> 3)))

typedef struct {
    u16 *pixels;
    int width;
    int height;
} mos_fb;

void mos_fb_attach(mos_fb *fb, u16 *pixels, int width, int height);
void mos_fb_clear(const mos_fb *fb, u16 color);
void mos_fb_pixel(const mos_fb *fb, int x, int y, u16 color);
void mos_fb_fill(const mos_fb *fb, int x, int y, int w, int h, u16 color);
void mos_fb_frame(const mos_fb *fb, int x, int y, int w, int h, u16 color);

/* Vertical two-colour gradient using an ordered 2x2 dither (no multiply). */
void mos_fb_gradient(const mos_fb *fb, int x, int y, int w, int h, u16 top, u16 bottom);

/* Draws text with a 5x7 glyph plus 1px spacing; scale 1 = 6x8 cells.
 * Returns the advance width in pixels. bg is skipped when bg == opacity key. */
int mos_fb_text(const mos_fb *fb, int x, int y, const char *text, u16 fg, int scale);
int mos_fb_text_bg(const mos_fb *fb, int x, int y, const char *text, u16 fg, u16 bg, int scale);
int mos_fb_text_width(const char *text, int scale);

/* Glyph access used by the font table and its tests. */
int mos_font_rows(u8 ch, u8 rows[7]);
int mos_font_count(void);

/* ---- panel wire format ---------------------------------------------------
 * The MIDP layer (board.Lcd.present) hands the platform a big-endian RGB565
 * raster, and a real panel flush wants exactly the same byte order. These two
 * helpers are the only place the byte order changes, so the J2ME port and the
 * panel driver cannot disagree about it. Neither one touches hardware.
 */

/* Copies a big-endian RGB565 raster into fb at (0,0), clipping to whichever of
 * src_w/src_h and the framebuffer is smaller. Returns the number of rows copied
 * (0 on a null argument). */
int mos_fb_blit_be565(mos_fb *fb, const u8 *src, int src_w, int src_h);

/* Packs the whole framebuffer into dst as big-endian RGB565 (2 bytes/pixel).
 * Returns the bytes written, or 0 when dst is too small (cap is checked before
 * a single byte is written) or an argument is null. */
u32 mos_fb_to_be565(const mos_fb *fb, u8 *dst, u32 cap);

#endif /* MOS_FB_H */
