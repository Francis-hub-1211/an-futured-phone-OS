/* Francis's OS - MRE text drawing.
 *
 * The guest's text calls carry a UTF-16LE string and a character count, read
 * from Tank City itself: vm_graphic_textout_to_layer(layer, x, y, wstr, len)
 * with "Enemy is coming......" as 21 UTF-16 code units.
 *
 * The MRE platform fonts live in the phone firmware, which this OS does not
 * have. Text is drawn with the OS's own anti-aliased Inter fonts, one per
 * vm_graphic_set_font size (vmgraph.h font_size_t):
 *
 *   VM_SMALL_FONT  (0) -> mos_font_s, 14 px line, ascent 11
 *   VM_MEDIUM_FONT (1) -> mos_font_m, 18 px line, ascent 14   (the default,
 *                         vmgraph.h: "defaul value is VM_MEDIUM_FONT")
 *   VM_LARGE_FONT  (2) -> mos_font_l, 24 px line, ascent 19
 *
 * The three sizes must differ: Gmobi's GUI library measures all three at start
 * and stops building its widgets ("Fails to calculate the font sizes") when
 * they come back equal. These are stand-in glyphs, not the phone's; the API
 * matrix says so. A character the fonts lack (CJK, for one) is drawn as an
 * empty box one ascent wide, so text keeps its length.
 */
#include "mre_internal.h"
#include "mos_text.h"

static const mos_font *font_of(const mre_runtime *rt)
{
    switch (rt != MOS_NULL ? rt->gfx.font_id : 1u) {
    case 0:
        return &mos_font_s;
    case 2:
        return &mos_font_l;
    default:
        return &mos_font_m;
    }
}

/* Reads one UTF-16LE code unit from guest memory. */
static u32 read_wchar(mre_runtime *rt, u32 addr)
{
    u8 raw[2];

    if (!mcr_arm_read_bytes(&rt->cpu, addr, raw, 2)) {
        return 0;
    }
    return (u32)raw[0] | ((u32)raw[1] << 8);
}

/* Pen advance of one character; CR/LF/tab and other controls take none. */
static u32 advance(const mos_font *f, u32 ch)
{
    if (ch < 32u) {
        return 0;
    }
    const mos_glyph *g = mos_font_glyph(f, ch);
    return g != MOS_NULL ? g->adv : f->ascent;   /* missing: a box */
}

u32 mre_text_char_width(mre_runtime *rt, u32 ch)
{
    return advance(font_of(rt), ch);
}

/* Width of a NUL-ended UTF-16LE string held in guest memory. */
u32 mre_text_measure(mre_runtime *rt, u32 addr)
{
    u32 n = 0;
    u32 w = 0;
    const mos_font *f = font_of(rt);

    if (rt == MOS_NULL || addr == 0) {
        return 0;
    }
    while (n < 512u) {
        const u32 ch = read_wchar(rt, addr + n * 2u);
        if (ch == 0) {
            break;
        }
        w += advance(f, ch);
        n++;
    }
    return w;
}

u32 mre_text_height(mre_runtime *rt)
{
    return font_of(rt)->height;
}

u32 mre_text_baseline(mre_runtime *rt)
{
    return font_of(rt)->ascent;
}

void mre_text_draw(mre_runtime *rt, const mre_surf *s, u32 addr, u32 len, int x, int y,
                   u16 color)
{
    const mos_font *f = font_of(rt);
    const u8 r = (u8)(((color >> 11) & 31u) * 255u / 31u);
    const u8 g8 = (u8)(((color >> 5) & 63u) * 255u / 63u);
    const u8 b = (u8)((color & 31u) * 255u / 31u);
    u32 i;
    if (rt == MOS_NULL || s == MOS_NULL || len == 0 || addr == 0) {
        return;
    }
    if (len > 1024u) {
        len = 1024u;
    }
    for (i = 0; i < len; i++) {
        const u32 ch = read_wchar(rt, addr + i * 2u);
        if (ch == 0) {
            break;
        }
        if (ch < 32u) {
            continue;
        }
        const mos_glyph *gl = mos_font_glyph(f, ch);
        if (gl == MOS_NULL) {
            /* No glyph: an empty box in the ink area, then the box's width. */
            const int bw = (int)f->ascent;
            const int top = y + 2;
            const int bh = (int)f->ascent - 2;
            for (int k = 1; k < bw - 1; k++) {
                mre_gfx_pixel(rt, s, x + k, top, color);
                mre_gfx_pixel(rt, s, x + k, top + bh - 1, color);
            }
            for (int k = 0; k < bh; k++) {
                mre_gfx_pixel(rt, s, x + 1, top + k, color);
                mre_gfx_pixel(rt, s, x + bw - 2, top + k, color);
            }
            x += bw;
            continue;
        }
        /* 4-bit coverage, row-major, high nibble first (mos_text.h). */
        const u8 *bits = f->bits + gl->off;
        for (int row = 0; row < gl->h; row++) {
            for (int col = 0; col < gl->w; col++) {
                const int k = row * gl->w + col;
                const u32 level = (k & 1) ? (bits[k >> 1] & 0x0Fu) : (bits[k >> 1] >> 4);
                if (level == 0) {
                    continue;
                }
                const int px = x + gl->xo + col;
                const int py = y + gl->yo + row;
                if (level == 15u) {
                    mre_gfx_pixel(rt, s, px, py, color);
                } else {
                    mre_gfx_blend(rt, s, px, py, r, g8, b, (u8)(level * 17u));
                }
            }
        }
        x += gl->adv;
    }
    rt->gfx.texts++;
}
