/* Francis's OS - anti-aliased text, icons and soft shapes.
 *
 * The UI font is Inter (SIL OFL 1.1) pre-rendered by tools/mkfont.py into 4-bit
 * coverage bitmaps (src/ui/font_data.c): five sizes, Latin + Vietnamese. Text
 * is UTF-8; a code point the font lacks is drawn as '?'. Drawing blends each
 * pixel with what is already in the framebuffer, so text and icons sit on any
 * wallpaper without a box behind them.
 *
 * The 5x7 font in mos_fb.h stays for debug overlays and panic screens: it needs
 * no table and works before anything else is up.
 */
#ifndef MOS_TEXT_H
#define MOS_TEXT_H

#include "mos_fb.h"
#include "mos_types.h"

typedef struct {
    u16 cp;   /* Unicode code point (BMP) */
    u8 w, h;  /* ink box */
    s8 xo;    /* ink x from the pen position */
    s8 yo;    /* ink y from the top of the line box */
    u8 adv;   /* pen advance */
    u32 off;  /* first byte in the font's bitmap */
} mos_glyph;

typedef struct {
    u8 height; /* line box: ascent + descent */
    u8 ascent;
    u16 count;
    const mos_glyph *glyphs; /* sorted by cp */
    const u8 *bits;          /* 4-bit coverage, high nibble first */
} mos_font;

extern const mos_font mos_font_s;   /* Inter Medium 11px   - captions, soft keys */
extern const mos_font mos_font_m;   /* Inter SemiBold 14px - list rows, body */
extern const mos_font mos_font_l;   /* Inter Bold 19px     - screen titles */
extern const mos_font mos_font_xl;  /* Inter Display 30px  - numbers (ASCII) */
extern const mos_font mos_font_xxl; /* Inter Display 58px  - clock digits only */

#define MOS_FONT_S (&mos_font_s)
#define MOS_FONT_M (&mos_font_m)
#define MOS_FONT_L (&mos_font_l)
#define MOS_FONT_XL (&mos_font_xl)
#define MOS_FONT_XXL (&mos_font_xxl)

/* Decodes one UTF-8 sequence at *p and advances *p. Malformed bytes come back
 * as U+FFFD one byte at a time, so a bad string can never stall a loop. */
u32 mos_utf8_next(const char **p);

/* Glyph for cp, or NULL when the font does not have it. */
const mos_glyph *mos_font_glyph(const mos_font *font, u32 cp);

/* Width in pixels of the pen advances (what the next string would start at). */
int mos_text_width(const mos_font *font, const char *utf8);

/* Draws with the top of the line box at y. Returns the advance width. */
int mos_text_draw(const mos_fb *fb, int x, int y, const char *utf8, u16 color,
                  const mos_font *font);
int mos_text_center(const mos_fb *fb, int cx, int y, const char *utf8, u16 color,
                    const mos_font *font);
int mos_text_right(const mos_fb *fb, int right, int y, const char *utf8, u16 color,
                   const mos_font *font);

/* Copies utf8 into out, cutting whole code points and adding "…" so the result
 * fits max_w. Returns 1 when it had to cut. */
int mos_text_fit(const mos_font *font, const char *utf8, int max_w, char *out, int cap);

/* ---- soft shapes --------------------------------------------------------- */

/* t = 0..256, 0 = a, 256 = b. */
u16 mos_mix565(u16 a, u16 b, int t);

/* Blends color over a rectangle with alpha 0..256. */
void mos_fb_blend(const mos_fb *fb, int x, int y, int w, int h, u16 color, int alpha);
/* fb = src blended toward color by alpha, whole frame, in one pass. Same result
 * as copying src into fb and then mos_fb_blend over the full frame. src must be
 * fb->width * fb->height pixels and must not alias fb->pixels. */
void mos_fb_copy_blend(const mos_fb *fb, const u16 *src, u16 color, int alpha);

/* Filled rounded rectangle with anti-aliased corners, alpha 0..256. */
void mos_fb_round(const mos_fb *fb, int x, int y, int w, int h, int r, u16 color, int alpha);

/* Rounded rectangle filled with a vertical gradient (top -> bottom). */
void mos_fb_round_grad(const mos_fb *fb, int x, int y, int w, int h, int r, u16 top, u16 bottom);

/* Vertical gradient with ordered dithering (no 565 banding on wide areas). */
void mos_fb_gradient_dither(const mos_fb *fb, int x, int y, int w, int h, u16 top, u16 bottom);

/* Soft radial glow (dithered): color blended with alpha falling from `alpha` at the
 * centre to 0 at radius r (smooth, no hard edge). */
void mos_fb_glow(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha);

/* Rounded outline `t` pixels thick, anti-aliased. */
void mos_fb_round_ring(const mos_fb *fb, int x, int y, int w, int h, int r, int t, u16 color);

/* Filled anti-aliased circle, centre (cx, cy), radius r (pixels). */
void mos_fb_disc(const mos_fb *fb, int cx, int cy, int r, u16 color, int alpha);

/* Anti-aliased line with round caps, `width` pixels thick. */
void mos_fb_line(const mos_fb *fb, int x0, int y0, int x1, int y1, int width, u16 color);

/* 4-bit coverage mask of w*h pixels drawn in one colour. */
void mos_fb_mask4(const mos_fb *fb, int x, int y, int w, int h, const u8 *bits, u16 color);

/* Nearest-neighbour blit of a raw RGB565 image (src, sw x sh) into the dest
 * rectangle (dx, dy, dw, dh), blended with alpha 0..256. Clipped to the fb.
 * Integer only; used by the shell's open/close transition. */
void mos_fb_blit_scaled_alpha(const mos_fb *dst, const u16 *src, int sw, int sh, int dx, int dy,
                              int dw, int dh, int alpha);
/* Same, scaled by alpha 0..256 (shadows, faded marks). */
void mos_fb_mask4_alpha(const mos_fb *fb, int x, int y, int w, int h, const u8 *bits, u16 color,
                        int alpha);

/* ---- icons --------------------------------------------------------------- */

/* BEGIN ICONS */
enum {
    MOS_ICON_GAMES = 0,
    MOS_ICON_CALC = 1,
    MOS_ICON_CALENDAR = 2,
    MOS_ICON_TIMER = 3,
    MOS_ICON_UNITS = 4,
    MOS_ICON_CLOCK = 5,
    MOS_ICON_SETTINGS = 6,
    MOS_ICON_DISPLAY = 7,
    MOS_ICON_SOUND = 8,
    MOS_ICON_STORAGE = 9,
    MOS_ICON_LOCK = 10,
    MOS_ICON_INFO = 11,
    MOS_ICON_PLAY = 12,
    MOS_ICON_CHEVRON = 13,
    MOS_ICON_CHECK = 14,
    MOS_ICON_FOLDER = 15,
    MOS_ICON_FILE = 16,
    MOS_ICON_EDIT = 17,
    MOS_ICON_TRASH = 18,
    MOS_ICON_FORMAT = 19,
    MOS_ICON_TORCH = 20,
    MOS_ICON_ALARM = 21,
    MOS_ICON_MUSIC = 22,
    MOS_ICON_COUNT = 23
};
#define MOS_ICON_SIZE 20
#define MOS_ICON_SIZE_L 32
/* END ICONS */

extern const u8 mos_icon_bits[MOS_ICON_COUNT][MOS_ICON_SIZE * MOS_ICON_SIZE / 2];
extern const u8 mos_icon_bits_l[MOS_ICON_COUNT][MOS_ICON_SIZE_L * MOS_ICON_SIZE_L / 2];

void mos_icon_draw(const mos_fb *fb, int x, int y, int icon, u16 color);
/* The same icon at MOS_ICON_SIZE_L, for big buttons. */
void mos_icon_draw_l(const mos_fb *fb, int x, int y, int icon, u16 color);

#endif /* MOS_TEXT_H */
