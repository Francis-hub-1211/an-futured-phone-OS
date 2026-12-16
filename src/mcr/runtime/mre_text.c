/* MasstelOS - MRE text drawing.
 *
 * The guest's text calls carry a UTF-16LE string and a character count, read
 * from Tank City itself: vm_graphic_textout_to_layer(layer, x, y, wstr, len)
 * with "Enemy is coming......" as 21 UTF-16 code units. The MRE platform fonts
 * live in the phone firmware, which this OS does not have, so text is drawn
 * with the MasstelOS 5x7 glyph table. That is a stand-in, and the API matrix
 * says so; the glyphs are not the ones the app was designed with.
 *
 * Metrics are the 5x7 cell: 5 columns + 1 space = 6 px per character, 7 rows,
 * baseline at row 7.
 */
#include "mre_internal.h"
#include "mos_fb.h"

#define MRE_FONT_W 6
#define MRE_FONT_H 8
#define MRE_FONT_BASE 7

/* Reads one UTF-16LE code unit from guest memory. */
static u32 read_wchar(mre_runtime *rt, u32 addr)
{
    u8 raw[2];

    if (!mcr_arm_read_bytes(&rt->cpu, addr, raw, 2)) {
        return 0;
    }
    return (u32)raw[0] | ((u32)raw[1] << 8);
}

u32 mre_text_width(u32 len)
{
    return len * MRE_FONT_W;
}

/* Width of a NUL-ended UTF-16LE string held in guest memory. */
u32 mre_text_measure(mre_runtime *rt, u32 addr)
{
    u32 n = 0;

    if (rt == MOS_NULL || addr == 0) {
        return 0;
    }
    while (n < 512u) {
        u8 raw[2];
        if (!mcr_arm_read_bytes(&rt->cpu, addr + n * 2u, raw, 2)) {
            break;
        }
        if (raw[0] == 0 && raw[1] == 0) {
            break;
        }
        n++;
    }
    return n * MRE_FONT_W;
}

u32 mre_text_height(void)
{
    return MRE_FONT_H;
}

u32 mre_text_baseline(void)
{
    return MRE_FONT_BASE;
}

void mre_text_draw(mre_runtime *rt, const mre_surf *s, u32 addr, u32 len, int x, int y,
                   u16 color)
{
    u32 i;
    if (rt == MOS_NULL || s == MOS_NULL || len == 0 || addr == 0) {
        return;
    }
    if (len > 1024u) {
        len = 1024u;
    }
    for (i = 0; i < len; i++) {
        const u32 ch = read_wchar(rt, addr + i * 2u);
        u8 rows[7];
        const int cx = x + (int)(i * MRE_FONT_W);
        int row;
        if (ch == 0) {
            break;
        }
        if (ch < 32u) {
            continue;           /* CR, LF, tabs: no glyph, keep the cell */
        }
        if (mos_font_rows((u8)(ch < 128u ? ch : '?'), rows) == 0) {
            continue;
        }
        for (row = 0; row < 7; row++) {
            const u8 bits = rows[row];
            int col;
            for (col = 0; col < 5; col++) {
                if ((bits & (1u << (4 - col))) != 0) {
                    mre_gfx_pixel(rt, s, cx + col, y + row, color);
                }
            }
        }
    }
    rt->gfx.texts++;
}
