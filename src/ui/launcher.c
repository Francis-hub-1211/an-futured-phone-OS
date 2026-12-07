#include "mos_launcher.h"

#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_theme.h"

/* Symbian S60 styled main menu for a 240x320 panel.
 *
 *   0    status bar: signal bars, battery
 *   16   title: application icon + "GAMES", white with a drop shadow
 *   50   a 3x3 icon grid (one page = 9 applications), label under each icon
 *   ...  page chevrons and soft keys, white on the wallpaper
 *
 * Colours and proportions follow real S60 3rd Edition screenshots: dark blue
 * themed wallpaper, icons in a light tile, the selected cell drawn as a pale
 * translucent block behind the icon, soft-key labels at the bottom. No Nokia
 * image or font is bundled - icons are drawn from primitives.
 */
#define STATUS_H 16
#define TITLE_H 30
#define HEADER_H (STATUS_H + TITLE_H)
#define CELL_H 76
#define GRID_TOP (HEADER_H + 4)
#define ICON_SIZE 44
#define FOOTER_H 24
#define LABEL_MAX 12

static int page_of(int index)
{
    return (index / MOS_LAUNCHER_PAGE) * MOS_LAUNCHER_PAGE;
}

static void clamp_top(mos_launcher *ui)
{
    int top = page_of(ui->selected);
    if (top > ui->count - 1 && ui->count > 0) {
        top = page_of(ui->count - 1);
    }
    if (top < 0) {
        top = 0;
    }
    ui->top = top;
}

void mos_ui_init(mos_launcher *ui)
{
    mos_memset(ui, 0, sizeof(*ui));
}

void mos_ui_set_games(mos_launcher *ui, const mos_image *img)
{
    ui->count = 0;
    ui->selected = 0;
    ui->top = 0;

    if (img == MOS_NULL || !img->valid) {
        return;
    }
    const u32 limit = img->count < MOS_LAUNCHER_MAX_GAMES ? img->count : MOS_LAUNCHER_MAX_GAMES;
    for (u32 i = 0; i < limit; i++) {
        const mos_game_entry *entry = mos_image_entry(img, i);
        if (entry == MOS_NULL) {
            break;
        }
        mos_strlcpy(ui->names[ui->count], entry->name, MOS_IMAGE_NAME_LEN);
        ui->blob_offset[ui->count] = entry->offset;
        ui->blob_size[ui->count] = entry->size;
        ui->count++;
    }
}

int mos_ui_add_name(mos_launcher *ui, const char *name)
{
    if (ui->count >= MOS_LAUNCHER_MAX_GAMES) {
        return -1;
    }
    const int index = ui->count;
    mos_strlcpy(ui->names[index], name != MOS_NULL ? name : "?", MOS_IMAGE_NAME_LEN);
    ui->blob_offset[index] = 0;
    ui->blob_size[index] = 0;
    ui->count++;
    return index;
}

/* ---------------------------------------------------------------- drawing -- */

/* Icon tints, one per grid slot (see MOS_COL_APP* in mos_theme.h). */
static const u16 k_app_tints[] = {MOS_COL_APP0, MOS_COL_APP1, MOS_COL_APP2, MOS_COL_APP3, MOS_COL_APP4,
                                  MOS_COL_APP5, MOS_COL_APP6, MOS_COL_APP7, MOS_COL_APP8, MOS_COL_APP9};
#define APP_TINT_COUNT ((int)(sizeof(k_app_tints) / sizeof(k_app_tints[0])))

static u16 tint_for(int index)
{
    if (index < 0) {
        return MOS_COL_ICON_EDGE;
    }
    return k_app_tints[index % APP_TINT_COUNT];
}

/* Linear mix of two RGB565 colours; t is 0..256 (0 = a, 256 = b). Channels are
 * interpolated in their native width so the result stays a valid 565 value. */
static u16 mix565(u16 a, u16 b, int t)
{
    const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
    const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
    const int r = ar + (br - ar) * t / 256;
    const int g = ag + (bg - ag) * t / 256;
    const int bl = ab + (bb - ab) * t / 256;
    return (u16)((r << 11) | (g << 5) | bl);
}

static void text_shadow(const mos_fb *fb, int x, int y, const char *text, u16 color, int scale)
{
    mos_fb_text(fb, x + 1, y + 1, text, MOS_COL_TEXT_SHADOW, scale);
    mos_fb_text(fb, x, y, text, color, scale);
}

static void text_centered(const mos_fb *fb, int cx, int y, const char *text, u16 color,
                          int scale)
{
    text_shadow(fb, cx - mos_fb_text_width(text, scale) / 2, y, text, color, scale);
}

/* Application icon: a glossy coloured S60-style tile with the first letter of
 * the name. `accent` is the slot tint; `size` lets the same routine draw the 44px
 * grid icon and the 24px title icon. The gloss is a vertical ramp from a light
 * wash of the tint at the top to the tint itself, with a darker bevel and a
 * white glyph so every tint stays readable. */
static void draw_icon(const mos_fb *fb, int x, int y, int size, const char *name, u16 accent)
{
    const u16 light = mix565(accent, MOS_COL_TITLE, 168);
    const u16 deep = mix565(accent, MOS_COL_STATUS, 56);
    const u16 edge = mix565(accent, MOS_COL_STATUS, 150);

    mos_fb_gradient(fb, x, y, size, size, light, deep);
    /* Gloss: a bright band across the top third, like the S60 icon highlight. */
    const int gloss_h = size / 3;
    mos_fb_gradient(fb, x + 1, y + 1, size - 2, gloss_h, mix565(accent, MOS_COL_TITLE, 214),
                    mix565(accent, MOS_COL_TITLE, 150));
    mos_fb_frame(fb, x, y, size, size, edge);
    /* Bottom-right corner mark, the way S60 icons carry a small shadow tab. */
    const int tab = size / 4;
    mos_fb_fill(fb, x + size - tab, y + size - tab, tab - 1, tab - 1, edge);

    char glyph[2];
    glyph[0] = (name != MOS_NULL && name[0] != '\0') ? name[0] : '?';
    glyph[1] = '\0';
    const int scale = size >= 40 ? 3 : 2;
    const int w = mos_fb_text_width(glyph, scale);
    const int gx = x + (size - w) / 2;
    const int gy = y + (size - scale * 7) / 2 - 1;
    mos_fb_text(fb, gx + 1, gy + 1, glyph, mix565(accent, MOS_COL_STATUS, 170), scale);
    mos_fb_text(fb, gx, gy, glyph, MOS_COL_TITLE, scale);
}

static void draw_status_bar(const mos_fb *fb)
{
    mos_fb_fill(fb, 0, 0, fb->width, STATUS_H, MOS_COL_STATUS);

    const int baseline = STATUS_H - 3;
    for (int i = 0; i < 4; i++) {
        const int h = 3 + i * 2;
        mos_fb_fill(fb, 6 + i * 5, baseline - h, 3, h, MOS_COL_TEXT_DIM);
    }

    const int bx = fb->width - 26;
    mos_fb_frame(fb, bx, 4, 16, 9, MOS_COL_TEXT_DIM);
    mos_fb_fill(fb, bx + 3, 6, 8, 5, MOS_COL_OK);
    mos_fb_fill(fb, bx + 16, 6, 2, 3, MOS_COL_TEXT_DIM);
}

static void draw_title(const mos_fb *fb, const mos_launcher *ui)
{
    const u16 accent = ui->count > 0 ? tint_for(ui->selected) : MOS_COL_ACCENT;
    draw_icon(fb, 8, STATUS_H + 3, 24, "G", MOS_COL_APP0);
    text_shadow(fb, 40, STATUS_H + 8, "GAMES", MOS_COL_TITLE, 2);
    /* Thin accent rule under the header, tinted by the focused application. */
    for (int x = 0; x < fb->width; x += 4) {
        const u16 c = mix565(accent, MOS_COL_BG, (x * 160) / fb->width);
        mos_fb_fill(fb, x, HEADER_H - 2, 4, 2, c);
    }
}

static void truncate_label(char *out, const char *name)
{
    int i = 0;
    for (; i < LABEL_MAX && name[i] != '\0'; i++) {
        out[i] = name[i];
    }
    if (name[i] != '\0' && i >= 3) {
        out[i - 1] = '.';
        out[i - 2] = '.';
    }
    out[i] = '\0';
}

static void draw_cell(const mos_fb *fb, const mos_launcher *ui, int cell_x, int cell_y, int index)
{
    const int is_sel = index == ui->selected;
    const int cell_w = fb->width / MOS_LAUNCHER_COLS;

    if (is_sel) {
        mos_fb_fill(fb, cell_x + 3, cell_y + 2, cell_w - 6, CELL_H - 6, MOS_COL_SEL);
        mos_fb_frame(fb, cell_x + 3, cell_y + 2, cell_w - 6, CELL_H - 6, MOS_COL_SEL_EDGE);
    }

    const int icon_x = cell_x + (cell_w - ICON_SIZE) / 2;
    const int icon_y = cell_y + 8;
    draw_icon(fb, icon_x, icon_y, ICON_SIZE, ui->names[index], tint_for(index));

    char label[LABEL_MAX + 1];
    truncate_label(label, ui->names[index]);
    text_centered(fb, cell_x + cell_w / 2, icon_y + ICON_SIZE + 5, label, MOS_COL_TEXT, 1);
}

static void draw_page_hint(const mos_fb *fb, const mos_launcher *ui)
{
    if (ui->count <= MOS_LAUNCHER_PAGE) {
        return;
    }
    /* S60 shows a small up/down pair in the middle of the soft-key bar when the
     * menu has more than one page. */
    const int cx = fb->width / 2;
    const int y = fb->height - 15;
    for (int i = 0; i < 3; i++) {
        const int w = 7 - i * 2;
        mos_fb_fill(fb, cx - w / 2, y + i * 2, w, 1, MOS_COL_TEXT_DIM);
        mos_fb_fill(fb, cx - w / 2, y + 12 - i * 2, w, 1, MOS_COL_TEXT_DIM);
    }
    char pages[16];
    mos_snprintf(pages, sizeof(pages), "%d/%d", ui->top / MOS_LAUNCHER_PAGE + 1,
                 (ui->count + MOS_LAUNCHER_PAGE - 1) / MOS_LAUNCHER_PAGE);
    mos_fb_text(fb, cx + 8, y + 5, pages, MOS_COL_TEXT_FAINT, 1);
}

static void draw_softkeys(const mos_fb *fb, const mos_launcher *ui)
{
    const int y = fb->height - FOOTER_H + 7;
    const int half = fb->width / 2;
    text_shadow(fb, (half - mos_fb_text_width("PLAY", 1)) / 2, y, "PLAY", MOS_COL_TEXT, 1);
    text_shadow(fb, half + (half - mos_fb_text_width("EXIT", 1)) / 2, y, "EXIT", MOS_COL_TEXT, 1);
    (void)ui;
}

static void draw_empty_state(const mos_fb *fb)
{
    const int cx = fb->width / 2;
    const int card_w = 168;
    const int card_h = 150;
    const int card_x = cx - card_w / 2;
    const int card_y = 84;

    mos_fb_fill(fb, card_x, card_y, card_w, card_h, MOS_COL_PANEL);
    mos_fb_frame(fb, card_x, card_y, card_w, card_h, MOS_COL_PANEL_EDGE);
    draw_icon(fb, cx - ICON_SIZE / 2, card_y + 14, ICON_SIZE, "?", MOS_COL_ICON_EDGE);

    text_centered(fb, cx, card_y + 70, "NO GAMES", MOS_COL_TEXT, 2);
    text_centered(fb, cx, card_y + 92, "LOADED", MOS_COL_TEXT_DIM, 2);
    text_centered(fb, cx, card_y + 124, "PUSH GAMES.IMG OVER USB", MOS_COL_TEXT_FAINT, 1);
}

void mos_ui_draw(const mos_launcher *ui, const mos_fb *fb)
{
    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, MOS_COL_BG, MOS_COL_BG_BOTTOM);
    draw_status_bar(fb);
    draw_title(fb, ui);

    if (ui->count == 0) {
        draw_empty_state(fb);
    } else {
        const int cell_w = fb->width / MOS_LAUNCHER_COLS;
        for (int row = 0; row < MOS_LAUNCHER_ROWS; row++) {
            for (int col = 0; col < MOS_LAUNCHER_COLS; col++) {
                const int index = ui->top + row * MOS_LAUNCHER_COLS + col;
                if (index >= ui->count) {
                    break;
                }
                draw_cell(fb, ui, col * cell_w, GRID_TOP + row * CELL_H, index);
            }
        }
    }
    draw_page_hint(fb, ui);
    draw_softkeys(fb, ui);
}

void mos_ui_draw_splash(const mos_fb *fb, int progress_percent)
{
    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, MOS_COL_BG, MOS_COL_BG_BOTTOM);

    const int cx = fb->width / 2;
    text_centered(fb, cx, 104, "MASSTELOS", MOS_COL_TITLE, 2);
    text_centered(fb, cx, 128, "GAMES EDITION", MOS_COL_TEXT_DIM, 1);

    /* S60 progress bar: a thin outline with a chunky solid fill. */
    const int bar_w = 150;
    const int bar_x = cx - bar_w / 2;
    mos_fb_frame(fb, bar_x, 214, bar_w, 10, MOS_COL_TEXT_DIM);
    if (progress_percent < 0) {
        progress_percent = 0;
    }
    if (progress_percent > 100) {
        progress_percent = 100;
    }
    const int filled = (bar_w - 4) * progress_percent / 100;
    for (int x = 0; x + 6 <= filled; x += 9) {
        mos_fb_fill(fb, bar_x + 2 + x, 216, 6, 6, MOS_COL_SEL);
    }
    if (filled > 0 && filled < 6) {
        mos_fb_fill(fb, bar_x + 2, 216, filled, 6, MOS_COL_SEL);
    }
    text_centered(fb, cx, 290, "V0.1 PAYLOAD", MOS_COL_TEXT_FAINT, 1);
}

int mos_ui_selected_index(const mos_launcher *ui)
{
    if (ui->count <= 0) {
        return -1;
    }
    return ui->selected;
}

int mos_ui_handle(mos_launcher *ui, int key)
{
    if (ui->count <= 0) {
        return key == MOS_KEY_BACK ? MOS_UI_EXIT : MOS_UI_NONE;
    }

    switch (key) {
    case MOS_KEY_UP:
        if (ui->selected >= MOS_LAUNCHER_COLS) {
            ui->selected -= MOS_LAUNCHER_COLS;
        }
        break;
    case MOS_KEY_DOWN:
        if (ui->selected + MOS_LAUNCHER_COLS < ui->count) {
            ui->selected += MOS_LAUNCHER_COLS;
        }
        break;
    case MOS_KEY_LEFT:
        if (ui->selected > 0) {
            ui->selected--;
        }
        break;
    case MOS_KEY_RIGHT:
        if (ui->selected + 1 < ui->count) {
            ui->selected++;
        }
        break;
    case MOS_KEY_OK:
        return MOS_UI_PLAY;
    case MOS_KEY_BACK:
    case MOS_KEY_SOFT_RIGHT:
        return MOS_UI_EXIT;
    default:
        /* Number keys jump straight to a cell of the current page, as S60 does
         * with its 3x3 keypad layout. */
        if (key >= MOS_KEY_1 && key <= MOS_KEY_9) {
            const int index = ui->top + (key - MOS_KEY_1);
            if (index < ui->count) {
                ui->selected = index;
            }
        }
        return MOS_UI_NONE;
    }
    clamp_top(ui);
    return MOS_UI_NONE;
}
