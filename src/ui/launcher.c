#include "mos_launcher.h"

#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_theme.h"

/* Symbian S60 styled main menu for a 240x320 panel.
 *
 *   0    status bar: signal bars, battery
 *   16   title: application icon + "GAMES", white with a drop shadow
 *   50   a 3x3 icon grid, label under each icon, scrollbar when it overflows
 *   ...  soft keys "Options" / "Exit", the Options pop-up list and the info panel
 *
 * Layout follows the Nokia S60 UI Style Guide v1.2 (see docs/S60_UI_CHECKLIST.md):
 * a grid item in focus is drawn as a FRAME over the item (p.32, Figure 23b), a
 * list item in focus as a filled bar (Figure 23a); browsing goes down a column
 * and wraps to the next column (p.35); empty cells are never focused (p.34).
 * No Nokia image or font is bundled - icons are drawn from primitives.
 */
#define STATUS_H 16
#define HEADER_H MOS_UI_HEADER_H
#define CELL_H 76
#define GRID_TOP (HEADER_H + 4)
#define ICON_SIZE 44
#define FOOTER_H 24
#define LABEL_MAX 12

/* Options pop-up list (S60 p.37). */
#define MENU_ITEMS 3

static const char *const k_menu_items[MENU_ITEMS] = {"Play", "Game info", "Back"};

/* Live palette. The shell sets the theme palette once per frame; without one
 * the launcher falls back to the built-in S60 navy (theme 0), so a standalone
 * mos_ui_draw looks exactly as it always did. */
static const mos_palette *g_pal;

void mos_ui_set_palette(const mos_palette *pal)
{
    g_pal = pal;
}

static const mos_palette *pal(void)
{
    return g_pal != MOS_NULL ? g_pal : mos_settings_palette(0);
}

/* ------------------------------------------------------------- navigation -- */

/* Items fill the grid left-to-right, then top-to-bottom (S60 p.34, Figure 25),
 * so the item index doubles as its row-major position. */
static int rows_total(const mos_launcher *ui)
{
    return (ui->count + MOS_LAUNCHER_COLS - 1) / MOS_LAUNCHER_COLS;
}

/* Top-most and bottom-most filled item of a column, or -1 when it is empty. */
static int top_of_col(const mos_launcher *ui, int col)
{
    const int rows = rows_total(ui);
    for (int r = 0; r < rows; r++) {
        const int index = r * MOS_LAUNCHER_COLS + col;
        if (index < ui->count) {
            return index;
        }
    }
    return -1;
}

static int bottom_of_col(const mos_launcher *ui, int col)
{
    const int rows = rows_total(ui);
    int best = -1;
    for (int r = 0; r < rows; r++) {
        const int index = r * MOS_LAUNCHER_COLS + col;
        if (index < ui->count) {
            best = index;
        }
    }
    return best;
}

/* Down from the bottom of a column moves to the item at the top of the next
 * column, and the last column loops back to the first (S60 p.35). */
static int move_down(const mos_launcher *ui)
{
    const int col = ui->selected % MOS_LAUNCHER_COLS;
    const int next = ui->selected + MOS_LAUNCHER_COLS;
    if (next < ui->count) {
        return next;
    }
    for (int k = 1; k <= MOS_LAUNCHER_COLS; k++) {
        const int candidate = top_of_col(ui, (col + k) % MOS_LAUNCHER_COLS);
        if (candidate >= 0) {
            return candidate;
        }
    }
    return ui->selected;
}

/* Mirror image: up from the top of a column goes to the bottom of the previous
 * column, and the first column loops back to the last. */
static int move_up(const mos_launcher *ui)
{
    const int col = ui->selected % MOS_LAUNCHER_COLS;
    const int prev = ui->selected - MOS_LAUNCHER_COLS;
    if (prev >= 0) {
        return prev;
    }
    for (int k = 1; k <= MOS_LAUNCHER_COLS; k++) {
        const int candidate = bottom_of_col(ui, (col - k + MOS_LAUNCHER_COLS) % MOS_LAUNCHER_COLS);
        if (candidate >= 0) {
            return candidate;
        }
    }
    return ui->selected;
}

/* The grid scrolls only when the item coming into focus is not fully visible
 * (S60 p.35); `top` is always the first item of a row. */
static void ensure_visible(mos_launcher *ui)
{
    const int row = ui->selected / MOS_LAUNCHER_COLS;
    int top_row = ui->top / MOS_LAUNCHER_COLS;
    if (row < top_row) {
        top_row = row;
    } else if (row > top_row + MOS_LAUNCHER_ROWS - 1) {
        top_row = row - (MOS_LAUNCHER_ROWS - 1);
    }
    if (top_row < 0) {
        top_row = 0;
    }
    ui->top = top_row * MOS_LAUNCHER_COLS;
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
    ui->menu_open = 0;
    ui->menu_index = 0;
    ui->info_open = 0;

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
    const u16 light = mix565(accent, pal()->title, 168);
    const u16 deep = mix565(accent, pal()->status, 56);
    const u16 edge = mix565(accent, pal()->status, 150);

    mos_fb_gradient(fb, x, y, size, size, light, deep);
    /* Gloss: a bright band across the top third, like the S60 icon highlight. */
    const int gloss_h = size / 3;
    mos_fb_gradient(fb, x + 1, y + 1, size - 2, gloss_h, mix565(accent, pal()->title, 214),
                    mix565(accent, pal()->title, 150));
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
    mos_fb_text(fb, gx + 1, gy + 1, glyph, mix565(accent, pal()->status, 170), scale);
    mos_fb_text(fb, gx, gy, glyph, pal()->title, scale);
}

void mos_ui_icon(const mos_fb *fb, int x, int y, int size, const char *name, u16 accent)
{
    draw_icon(fb, x, y, size, name, accent);
}

void mos_ui_status_bar(const mos_fb *fb)
{
    mos_fb_fill(fb, 0, 0, fb->width, STATUS_H, pal()->status);

    const int baseline = STATUS_H - 3;
    for (int i = 0; i < 4; i++) {
        const int h = 3 + i * 2;
        mos_fb_fill(fb, 6 + i * 5, baseline - h, 3, h, pal()->text_dim);
    }

    const int bx = fb->width - 26;
    mos_fb_frame(fb, bx, 4, 16, 9, pal()->text_dim);
    mos_fb_fill(fb, bx + 3, 6, 8, 5, MOS_COL_OK);
    mos_fb_fill(fb, bx + 16, 6, 2, 3, pal()->text_dim);
}

void mos_ui_header(const mos_fb *fb, const char *title, const char *glyph, u16 tint)
{
    draw_icon(fb, 8, STATUS_H + 3, 24, glyph, tint);
    text_shadow(fb, 40, STATUS_H + 8, title, pal()->title, 2);
    /* Thin accent rule under the header, tinted by the screen's icon. */
    for (int x = 0; x < fb->width; x += 4) {
        const u16 c = mix565(tint, pal()->bg, (x * 160) / fb->width);
        mos_fb_fill(fb, x, HEADER_H - 2, 4, 2, c);
    }
}

static void draw_title(const mos_fb *fb, const mos_launcher *ui)
{
    const u16 accent = ui->count > 0 ? tint_for(ui->selected) : MOS_COL_APP0;
    mos_ui_header(fb, "GAMES", "G", accent);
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
        /* S60 p.32, Figure 23b: a grid item in focus gets a frame over it, not a
         * filled bar - the bar is the list highlight. Two rings keep the frame
         * readable on both the wallpaper and the bright icon. */
        mos_fb_frame(fb, cell_x + 3, cell_y + 2, cell_w - 6, CELL_H - 6, pal()->sel_edge);
        mos_fb_frame(fb, cell_x + 4, cell_y + 3, cell_w - 8, CELL_H - 8, pal()->sel_edge);
    }

    const int icon_x = cell_x + (cell_w - ICON_SIZE) / 2;
    const int icon_y = cell_y + 8;
    draw_icon(fb, icon_x, icon_y, ICON_SIZE, ui->names[index], tint_for(index));

    char label[LABEL_MAX + 1];
    truncate_label(label, ui->names[index]);
    text_centered(fb, cell_x + cell_w / 2, icon_y + ICON_SIZE + 5, label, pal()->text, 1);
}

/* S60 scrolls a grid vertically instead of paging it (p.34) and shows a
 * scrollbar on the right edge while there is more than one screen of items. */
static void draw_scrollbar(const mos_fb *fb, const mos_launcher *ui)
{
    if (ui->count <= MOS_LAUNCHER_PAGE) {
        return;
    }
    const int track_x = fb->width - 4;
    const int track_y = GRID_TOP;
    const int track_h = MOS_LAUNCHER_ROWS * CELL_H;
    const int rows = rows_total(ui);
    int thumb_h = track_h * MOS_LAUNCHER_ROWS / rows;
    if (thumb_h < 12) {
        thumb_h = 12;
    }
    if (thumb_h > track_h) {
        thumb_h = track_h;
    }
    int thumb_y = track_y;
    const int max_row = rows - MOS_LAUNCHER_ROWS;
    if (max_row > 0) {
        thumb_y += (track_h - thumb_h) * (ui->top / MOS_LAUNCHER_COLS) / max_row;
    }
    mos_fb_fill(fb, track_x, track_y, 2, track_h, pal()->text_faint);
    mos_fb_fill(fb, track_x - 1, thumb_y, 4, thumb_h, pal()->sel_edge);
}

static void draw_softkeys(const mos_fb *fb, const mos_launcher *ui)
{
    const int y = fb->height - FOOTER_H + 7;
    const int half = fb->width / 2;
    /* S60 application shell: the left soft key opens Options, the right one
     * exits (p.82, Figure 91). */
    const char *left = ui->soft_left != MOS_NULL ? ui->soft_left : "Options";
    const char *right = ui->soft_right != MOS_NULL ? ui->soft_right : "Exit";
    text_shadow(fb, (half - mos_fb_text_width(left, 1)) / 2, y, left, pal()->text, 1);
    text_shadow(fb, half + (half - mos_fb_text_width(right, 1)) / 2, y, right, pal()->text, 1);
}

static void draw_empty_state(const mos_fb *fb)
{
    const int cx = fb->width / 2;
    const int card_w = 168;
    const int card_h = 150;
    const int card_x = cx - card_w / 2;
    const int card_y = 84;

    mos_fb_fill(fb, card_x, card_y, card_w, card_h, pal()->panel);
    mos_fb_frame(fb, card_x, card_y, card_w, card_h, pal()->panel_edge);
    draw_icon(fb, cx - ICON_SIZE / 2, card_y + 14, ICON_SIZE, "?", MOS_COL_ICON_EDGE);

    text_centered(fb, cx, card_y + 70, "NO GAMES", pal()->text, 2);
    text_centered(fb, cx, card_y + 92, "LOADED", pal()->text_dim, 2);
    text_centered(fb, cx, card_y + 124, "PUSH GAMES.IMG OVER USB", pal()->text_faint, 1);
}

/* Options pop-up list. The focused row is a filled bar, which is exactly the
 * list highlight from S60 p.32, Figure 23a. */
static void draw_options_menu(const mos_fb *fb, const mos_launcher *ui)
{
    const int w = 136;
    const int row_h = 17;
    const int h = MENU_ITEMS * row_h + 4;
    const int x = 4;
    const int y = fb->height - FOOTER_H - h - 2;

    mos_fb_fill(fb, x, y, w, h, pal()->panel);
    mos_fb_frame(fb, x, y, w, h, pal()->panel_edge);
    for (int i = 0; i < MENU_ITEMS; i++) {
        const int ry = y + 2 + i * row_h;
        if (i == ui->menu_index) {
            mos_fb_fill(fb, x + 2, ry, w - 4, row_h - 1, pal()->sel);
            mos_fb_text(fb, x + 7, ry + 5, k_menu_items[i], pal()->status, 1);
        } else {
            mos_fb_text(fb, x + 7, ry + 5, k_menu_items[i], pal()->text, 1);
        }
    }
}

/* Modal panel with the focused entry's name and blob size. */
static void draw_info_panel(const mos_fb *fb, const mos_launcher *ui)
{
    const int w = 190;
    const int h = 96;
    const int x = (fb->width - w) / 2;
    const int y = 96;

    mos_fb_fill(fb, x, y, w, h, pal()->panel);
    mos_fb_frame(fb, x, y, w, h, pal()->sel_edge);
    text_centered(fb, fb->width / 2, y + 10, "GAME INFO", pal()->text_dim, 1);

    char name[LABEL_MAX + 1];
    truncate_label(name, ui->names[ui->selected]);
    text_centered(fb, fb->width / 2, y + 30, name, pal()->text, 2);

    char size[32];
    mos_snprintf(size, sizeof(size), "%u BYTES", (unsigned)ui->blob_size[ui->selected]);
    text_centered(fb, fb->width / 2, y + 60, size, pal()->text_dim, 1);
    text_centered(fb, fb->width / 2, y + 78, "PRESS ANY KEY", pal()->text_faint, 1);
}

void mos_ui_draw(const mos_launcher *ui, const mos_fb *fb)
{
    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, pal()->bg, pal()->bg_bottom);
    mos_ui_status_bar(fb);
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
    draw_scrollbar(fb, ui);
    draw_softkeys(fb, ui);
    if (ui->menu_open) {
        draw_options_menu(fb, ui);
    }
    if (ui->info_open) {
        draw_info_panel(fb, ui);
    }
}

void mos_ui_draw_splash(const mos_fb *fb, int progress_percent)
{
    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, pal()->bg, pal()->bg_bottom);

    const int cx = fb->width / 2;
    text_centered(fb, cx, 104, "MASSTELOS", pal()->title, 2);
    text_centered(fb, cx, 128, "GAMES EDITION", pal()->text_dim, 1);

    /* S60 progress bar: a thin outline with a chunky solid fill. */
    const int bar_w = 150;
    const int bar_x = cx - bar_w / 2;
    mos_fb_frame(fb, bar_x, 214, bar_w, 10, pal()->text_dim);
    if (progress_percent < 0) {
        progress_percent = 0;
    }
    if (progress_percent > 100) {
        progress_percent = 100;
    }
    const int filled = (bar_w - 4) * progress_percent / 100;
    for (int x = 0; x + 6 <= filled; x += 9) {
        mos_fb_fill(fb, bar_x + 2 + x, 216, 6, 6, pal()->sel);
    }
    if (filled > 0 && filled < 6) {
        mos_fb_fill(fb, bar_x + 2, 216, filled, 6, pal()->sel);
    }
    text_centered(fb, cx, 290, "V0.2 PAYLOAD", pal()->text_faint, 1);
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

    /* The info panel is modal: any key dismisses it. */
    if (ui->info_open) {
        ui->info_open = 0;
        return MOS_UI_NONE;
    }

    /* Options list: Up/Down move, OK picks, Back/soft-left closes (S60 p.37). */
    if (ui->menu_open) {
        switch (key) {
        case MOS_KEY_UP:
            ui->menu_index = (ui->menu_index + MENU_ITEMS - 1) % MENU_ITEMS;
            return MOS_UI_NONE;
        case MOS_KEY_DOWN:
            ui->menu_index = (ui->menu_index + 1) % MENU_ITEMS;
            return MOS_UI_NONE;
        case MOS_KEY_OK:
            if (ui->menu_index == 0) {
                ui->menu_open = 0;
                return MOS_UI_PLAY;
            }
            if (ui->menu_index == 1) {
                ui->menu_open = 0;
                ui->info_open = 1;
                return MOS_UI_NONE;
            }
            ui->menu_open = 0;
            return MOS_UI_NONE;
        case MOS_KEY_BACK:
        case MOS_KEY_SOFT_LEFT:
        case MOS_KEY_SOFT_RIGHT:
            ui->menu_open = 0;
            return MOS_UI_NONE;
        default:
            return MOS_UI_NONE;
        }
    }

    switch (key) {
    case MOS_KEY_UP:
        ui->selected = move_up(ui);
        break;
    case MOS_KEY_DOWN:
        ui->selected = move_down(ui);
        break;
    case MOS_KEY_LEFT:
        ui->selected = ui->selected > 0 ? ui->selected - 1 : ui->count - 1;
        break;
    case MOS_KEY_RIGHT:
        ui->selected = ui->selected + 1 < ui->count ? ui->selected + 1 : 0;
        break;
    case MOS_KEY_OK:
        return MOS_UI_PLAY;
    case MOS_KEY_SOFT_LEFT:
        ui->menu_index = 0;
        ui->menu_open = 1;
        return MOS_UI_NONE;
    case MOS_KEY_BACK:
    case MOS_KEY_SOFT_RIGHT:
        return MOS_UI_EXIT;
    default:
        /* Number keys jump to the cell with that position on screen, as the S60
         * 3x3 keypad does. */
        if (key >= MOS_KEY_1 && key <= MOS_KEY_9) {
            const int row = ui->top / MOS_LAUNCHER_COLS + (key - MOS_KEY_1) / MOS_LAUNCHER_COLS;
            const int col = (key - MOS_KEY_1) % MOS_LAUNCHER_COLS;
            const int index = row * MOS_LAUNCHER_COLS + col;
            if (index < ui->count) {
                ui->selected = index;
            }
        }
        return MOS_UI_NONE;
    }
    ensure_visible(ui);
    return MOS_UI_NONE;
}
