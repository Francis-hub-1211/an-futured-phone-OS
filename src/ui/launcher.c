#include "mos_launcher.h"

#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_text.h"
#include "mos_theme.h"

/* Game launcher for a 240x320 panel, plus the drawing pieces every screen
 * shares (wallpaper, status bar, title, soft keys, tiles, cards).
 *
 *   0    status bar: clock, signal bars, battery (22px, over the wallpaper)
 *   22   title "Trò chơi" in Inter Bold, position note on the right
 *   62   a 3x3 grid of rounded gradient tiles, label under each, scrollbar
 *   290  soft keys; the Options sheet and the info card draw over a dimmed grid
 *
 * Layout follows the Nokia S60 UI Style Guide v1.2 (see docs/S60_UI_CHECKLIST.md):
 * a grid item in focus is drawn as a FRAME over the item (p.32, Figure 23b), a
 * list item in focus as a filled bar (Figure 23a); browsing goes down a column
 * and wraps to the next column (p.35); empty cells are never focused (p.34).
 * No Nokia image or font is bundled - icons are drawn from primitives.
 */
#define HEADER_H MOS_UI_HEADER_H
#define CELL_H 76
#define GRID_TOP (HEADER_H + 4)
#define TILE_SIZE 48

/* Options pop-up list (S60 p.37). */
#define MENU_ITEMS 3

static const char *const k_menu_items[MENU_ITEMS] = {"Chơi", "Thông tin", "Quay lại"};
static const int k_menu_icons[MENU_ITEMS] = {MOS_ICON_PLAY, MOS_ICON_INFO, MOS_ICON_CHEVRON};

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

const mos_palette *mos_ui_palette(void)
{
    return pal();
}

static int g_wallpaper;
static char g_status_time[16];
static int g_batt_percent = -1;
static int g_batt_charging;

static int g_torch_lit;
static int g_alarm_set;

void mos_ui_set_alarm(int on)
{
    g_alarm_set = on != 0;
}

void mos_ui_set_torch(int lit)
{
    g_torch_lit = lit != 0;
}

void mos_ui_set_battery(int percent, int charging)
{
    g_batt_percent = percent < 0 ? -1 : (percent > 100 ? 100 : percent);
    g_batt_charging = charging != 0;
}

void mos_ui_set_wallpaper(int style)
{
    g_wallpaper = style;
}

void mos_ui_set_status_time(const char *text)
{
    mos_strlcpy(g_status_time, text != MOS_NULL ? text : "", sizeof(g_status_time));
}

/* Wallpapers are drawn from primitives, so there is no image to load or store:
 * a vertical gradient plus soft glows in the theme's accent and two icon tints. */
/* The wallpaper (dithered gradient + radial glows) is the most expensive part
 * of a frame and changes only with the theme, the style and the size. It is
 * rendered once into this cache and memcpy'd on every later frame, which turns
 * a ~0.5 ms software render on the phone into a ~150 KB copy. The clock and the
 * stopwatch, which redraw often, benefit the most. */
static u16 g_wp_cache[240 * 320];
static const mos_palette *g_wp_pal;
static int g_wp_valid;
static int g_wp_style = -1;
static int g_wp_w, g_wp_h;

static void render_wallpaper(const mos_fb *fb)
{
    const mos_palette *p = pal();
    const int w = fb->width;
    const int h = fb->height;
    switch (g_wallpaper) {
    case 1: /* dots on the gradient */
        mos_fb_gradient_dither(fb, 0, 0, w, h, p->bg, p->bg_bottom);
        mos_fb_glow(fb, w / 2, 0, 200, p->accent, 40);
        for (int y = 6; y < h; y += 12) {
            for (int x = 6; x < w; x += 12) {
                mos_fb_blend(fb, x, y, 1, 1, p->text_faint, 110);
            }
        }
        break;
    case 2: /* aurora: three colour glows */
        mos_fb_gradient_dither(fb, 0, 0, w, h, p->bg, p->bg_bottom);
        mos_fb_glow(fb, 30, 70, 190, p->accent, 96);
        mos_fb_glow(fb, 230, 190, 170, MOS_COL_APP5, 70);
        mos_fb_glow(fb, 110, 340, 160, MOS_COL_APP3, 70);
        break;
    case 3: /* plain: one flat colour */
        mos_fb_fill(fb, 0, 0, w, h, p->bg);
        break;
    default: /* light: gradient with one accent glow from the top right */
        mos_fb_gradient_dither(fb, 0, 0, w, h, p->bg, p->bg_bottom);
        mos_fb_glow(fb, 200, 20, 220, p->accent, 72);
        mos_fb_glow(fb, 0, 330, 170, MOS_COL_APP3, 36);
        break;
    }
}

void mos_ui_wallpaper(const mos_fb *fb)
{
    const int w = fb->width;
    const int h = fb->height;
    const int n = w * h;
    if (fb->pixels == MOS_NULL || n > (int)(sizeof(g_wp_cache) / sizeof(g_wp_cache[0]))) {
        render_wallpaper(fb); /* bigger than the cache: just draw it */
        return;
    }
    if (g_wp_valid && g_wp_pal == pal() && g_wp_style == g_wallpaper && g_wp_w == w &&
        g_wp_h == h) {
        mos_memcpy(fb->pixels, g_wp_cache, (u32)n * sizeof(g_wp_cache[0]));
        return;
    }
    render_wallpaper(fb);
    mos_memcpy(g_wp_cache, fb->pixels, (u32)n * sizeof(g_wp_cache[0]));
    g_wp_valid = 1;
    g_wp_pal = pal();
    g_wp_style = g_wallpaper;
    g_wp_w = w;
    g_wp_h = h;
}

void mos_ui_status_bar(const mos_fb *fb)
{
    const mos_palette *p = pal();
    if (g_status_time[0] != '\0') {
        mos_text_draw(fb, 14, 5, g_status_time, p->text, MOS_FONT_S);
    }

    /* Signal: four rounded bars, the last one dimmed. */
    const int base = 16;
    const int sx = fb->width - 58;
    int ix = sx - 24;
    if (g_torch_lit) {
        mos_icon_draw(fb, ix, 2, MOS_ICON_TORCH, MOS_RGB565(255, 214, 92));
        ix -= 22;
    }
    if (g_alarm_set) {
        mos_icon_draw(fb, ix, 2, MOS_ICON_ALARM, p->text_dim);
    }
    for (int i = 0; i < 4; i++) {
        const int bh = 4 + i * 2;
        mos_fb_round(fb, sx + i * 5, base - bh, 3, bh, 1, i < 3 ? p->text : p->text_faint, 256);
    }

    /* Battery: outlined pill with a fill and a nub. Without a reading the
     * fill keeps its fixed look; with one it follows the charge (red at 15 %
     * and below), and a bolt shows while charging. */
    const int bx = fb->width - 33;
    mos_fb_round_ring(fb, bx, 6, 20, 11, 3, 1, p->text_dim);
    if (g_batt_percent < 0) {
        mos_fb_round(fb, bx + 2, 8, 12, 7, 1, MOS_COL_OK, 256);
    } else {
        const int fill = (16 * g_batt_percent + 50) / 100;          /* 0..16 px */
        if (fill > 0) {
            mos_fb_round(fb, bx + 2, 8, fill, 7, 1,
                         g_batt_percent <= 15 && !g_batt_charging ? MOS_COL_WARN : MOS_COL_OK,
                         256);
        }
        if (g_batt_charging) {
            /* bolt: two slanted strokes through the middle */
            const u16 c = p->text;
            const int cx = bx + 10;
            for (int i = 0; i < 4; i++) {
                mos_fb_pixel(fb, cx + 1 - i / 2, 7 + i, c);
                mos_fb_pixel(fb, cx - i / 2, 7 + i, c);
                mos_fb_pixel(fb, cx + 1 - i / 2, 11 + i, c);
                mos_fb_pixel(fb, cx + 2 - i / 2, 11 + i, c);
            }
            mos_fb_fill(fb, cx - 1, 10, 4, 2, c);
        }
    }
    mos_fb_round(fb, bx + 21, 9, 2, 5, 1, p->text_dim, 256);
}

void mos_ui_header(const mos_fb *fb, const char *title, const char *note)
{
    const mos_palette *p = pal();
    const int y = MOS_UI_STATUS_H + 6;
    mos_text_draw(fb, 16, y, title, p->title, MOS_FONT_L);
    if (note != MOS_NULL && note[0] != '\0') {
        const int ny = y + mos_font_l.ascent - mos_font_s.ascent;
        mos_text_right(fb, fb->width - 16, ny, note, p->text_faint, MOS_FONT_S);
    }
}

void mos_ui_softkeys(const mos_fb *fb, const char *left, const char *center, const char *right)
{
    const mos_palette *p = pal();
    const int top = fb->height - MOS_UI_FOOTER_H;
    mos_fb_blend(fb, 0, top, fb->width, MOS_UI_FOOTER_H, p->status, 200);
    mos_fb_blend(fb, 0, top, fb->width, 1, p->panel_edge, 200);
    const int y = top + (MOS_UI_FOOTER_H - mos_font_s.height) / 2;
    if (left != MOS_NULL && left[0] != '\0') {
        mos_text_draw(fb, 14, y, left, p->text, MOS_FONT_S);
    }
    if (right != MOS_NULL && right[0] != '\0') {
        mos_text_right(fb, fb->width - 14, y, right, p->text, MOS_FONT_S);
    }
    if (center != MOS_NULL && center[0] != '\0') {
        const int cw = mos_text_width(MOS_FONT_S, center) + 20;
        const int cx = (fb->width - cw) / 2;
        mos_fb_round(fb, cx, top + 6, cw, MOS_UI_FOOTER_H - 12, 9, p->accent, 56);
        mos_text_center(fb, fb->width / 2, y, center, p->sel_edge, MOS_FONT_S);
    }
}

/* First code point of a name as an upper-case letter, for a letter tile. */
static void tile_letter(const char *name, char *out)
{
    out[0] = '?';
    out[1] = '\0';
    if (name == MOS_NULL || name[0] == '\0') {
        return;
    }
    const char *p = name;
    const char *start = p;
    const u32 cp = mos_utf8_next(&p);
    int n = (int)(p - start);
    if (n > 4) {
        n = 4;
    }
    for (int i = 0; i < n; i++) {
        out[i] = start[i];
    }
    out[n] = '\0';
    if (cp >= 'a' && cp <= 'z') {
        out[0] = (char)(cp - 32);
    }
}

/* App tile: a soft drop shadow, a vertical gradient of the tint, a glassy
 * sheen over the top half, a 1px light rim along the top edge, and the white
 * icon (or letter) with its own faint shadow so it lifts off the tile. */
void mos_ui_tile(const mos_fb *fb, int x, int y, int size, int icon, const char *letter, u16 tint)
{
    const int r = size * 3 / 10;
    const u16 shade = mos_mix565(tint, MOS_COL_STATUS, 200);
    /* Shadow: two offset layers fake a small blur. */
    mos_fb_round(fb, x - 1, y + 1, size + 2, size + 3, r + 1, MOS_COL_STATUS, 46);
    mos_fb_round(fb, x, y + 2, size, size + 1, r, MOS_COL_STATUS, 70);

    const u16 top = mos_mix565(tint, MOS_COL_TITLE, 64);
    const u16 bottom = mos_mix565(tint, MOS_COL_STATUS, 72);
    mos_fb_round_grad(fb, x, y, size, size, r, top, bottom);
    /* Sheen: a faint white cap over the upper half. */
    mos_fb_round(fb, x + 1, y + 1, size - 2, size / 2, r - 1, MOS_COL_TITLE, 26);
    /* Rim light on the top edge, fading at the corners. */
    mos_fb_blend(fb, x + r, y, size - 2 * r, 1, MOS_COL_TITLE, 90);
    mos_fb_blend(fb, x + r / 2, y + 1, r / 2, 1, MOS_COL_TITLE, 36);
    mos_fb_blend(fb, x + size - r, y + 1, r / 2, 1, MOS_COL_TITLE, 36);

    if (icon >= 0 && icon < MOS_ICON_COUNT) {
        const int large = size >= 52;
        const int is = large ? MOS_ICON_SIZE_L : MOS_ICON_SIZE;
        const u8 *bits = large ? mos_icon_bits_l[icon] : mos_icon_bits[icon];
        const int ix = x + (size - is) / 2;
        const int iy = y + (size - is) / 2;
        mos_fb_mask4_alpha(fb, ix, iy + (large ? 2 : 1), is, is, bits, shade, 110);
        mos_fb_mask4(fb, ix, iy, is, is, bits, MOS_COL_TITLE);
        return;
    }
    char glyph[8];
    tile_letter(letter, glyph);
    const mos_font *f = size >= 40 ? MOS_FONT_L : MOS_FONT_M;
    const int ty = y + (size - f->height) / 2;
    mos_text_center(fb, x + size / 2, ty + 1, glyph, shade, f);
    mos_text_center(fb, x + size / 2, ty, glyph, MOS_COL_TITLE, f);
}

void mos_ui_row_focus(const mos_fb *fb, int x, int y, int w, int h)
{
    mos_fb_round(fb, x, y, w, h, 12, pal()->sel, 256);
}

void mos_ui_dim(const mos_fb *fb)
{
    mos_fb_blend(fb, 0, 0, fb->width, fb->height, MOS_COL_STATUS, 150);
}

void mos_ui_card(const mos_fb *fb, int x, int y, int w, int h)
{
    const mos_palette *p = pal();
    mos_fb_round(fb, x, y, w, h, 18, p->panel, 256);
    mos_fb_round_ring(fb, x, y, w, h, 18, 1, p->panel_edge);
}

void mos_ui_switch(const mos_fb *fb, int x, int y, int on)
{
    const mos_palette *p = pal();
    /* A light accent (MONO theme) gets a dark knob so the knob stays visible. */
    const int a = p->accent;
    const int luma = ((a >> 11) & 0x1F) * 2 + ((a >> 5) & 0x3F) * 2 + (a & 0x1F);
    const u16 knob_on = luma > 200 ? p->status : MOS_COL_TITLE;
    mos_fb_round(fb, x, y, 30, 16, 8, on ? p->accent : p->panel_edge, 256);
    mos_fb_disc(fb, on ? x + 22 : x + 7, y + 7, 6, on ? knob_on : p->text_dim, 256);
}

static void draw_cell(const mos_fb *fb, const mos_launcher *ui, int cell_x, int cell_y, int index)
{
    const int is_sel = index == ui->selected;
    const int cell_w = fb->width / MOS_LAUNCHER_COLS;
    const int tile_x = cell_x + (cell_w - TILE_SIZE) / 2;
    const int tile_y = cell_y + 6;

    if (is_sel) {
        /* S60 p.32, Figure 23b: a grid item in focus gets a frame, not a filled
         * bar - the bar is the list highlight. Here: a rounded accent ring. */
        mos_fb_round_ring(fb, tile_x - 4, tile_y - 4, TILE_SIZE + 8, TILE_SIZE + 8, 18, 2,
                          pal()->sel_edge);
    }
    mos_ui_tile(fb, tile_x, tile_y, TILE_SIZE, -1, ui->names[index], tint_for(index));

    char label[MOS_IMAGE_NAME_LEN + 4];
    mos_text_fit(MOS_FONT_S, ui->names[index], cell_w - 6, label, sizeof(label));
    mos_text_center(fb, cell_x + cell_w / 2, tile_y + TILE_SIZE + 5, label,
                    is_sel ? pal()->title : pal()->text_dim, MOS_FONT_S);
}

/* S60 scrolls a grid vertically instead of paging it (p.34) and shows a
 * scrollbar on the right edge while there is more than one screen of items. */
static void draw_scrollbar(const mos_fb *fb, const mos_launcher *ui)
{
    if (ui->count <= MOS_LAUNCHER_PAGE) {
        return;
    }
    const int track_x = fb->width - 5;
    const int track_y = GRID_TOP + 4;
    const int track_h = MOS_LAUNCHER_ROWS * CELL_H - 8;
    const int rows = rows_total(ui);
    int thumb_h = track_h * MOS_LAUNCHER_ROWS / rows;
    if (thumb_h < 16) {
        thumb_h = 16;
    }
    if (thumb_h > track_h) {
        thumb_h = track_h;
    }
    int thumb_y = track_y;
    const int max_row = rows - MOS_LAUNCHER_ROWS;
    if (max_row > 0) {
        thumb_y += (track_h - thumb_h) * (ui->top / MOS_LAUNCHER_COLS) / max_row;
    }
    mos_fb_round(fb, track_x, track_y, 3, track_h, 1, pal()->panel_edge, 256);
    mos_fb_round(fb, track_x, thumb_y, 3, thumb_h, 1, pal()->text_dim, 256);
}

static void draw_empty_state(const mos_fb *fb)
{
    const mos_palette *p = pal();
    const int cx = fb->width / 2;
    mos_ui_tile(fb, cx - 32, 104, 64, MOS_ICON_GAMES, MOS_NULL, MOS_COL_APP0);
    mos_text_center(fb, cx, 184, "Chưa có trò chơi", p->text, MOS_FONT_M);
    mos_text_center(fb, cx, 206, "Chép games.img vào máy qua USB", p->text_faint, MOS_FONT_S);
}

/* Options list as a bottom sheet over the dimmed grid. The focused row is a
 * filled bar, which is exactly the list highlight from S60 p.32, Figure 23a. */
static void draw_options_menu(const mos_fb *fb, const mos_launcher *ui)
{
    const mos_palette *p = pal();
    const int row_h = 34;
    const int h = MENU_ITEMS * row_h + 46;
    const int x = 8;
    const int w = fb->width - 16;
    const int y = fb->height - MOS_UI_FOOTER_H - h - 6;

    mos_ui_dim(fb);
    mos_ui_card(fb, x, y, w, h);
    mos_text_draw(fb, x + 16, y + 12, "Tuỳ chọn", p->text_faint, MOS_FONT_S);
    for (int i = 0; i < MENU_ITEMS; i++) {
        const int ry = y + 34 + i * row_h;
        if (i == ui->menu_index) {
            mos_ui_row_focus(fb, x + 6, ry, w - 12, row_h - 4);
        }
        mos_icon_draw(fb, x + 16, ry + (row_h - 4 - MOS_ICON_SIZE) / 2, k_menu_icons[i],
                      i == ui->menu_index ? p->sel_edge : p->text_dim);
        mos_text_draw(fb, x + 46, ry + (row_h - 4 - mos_font_m.height) / 2, k_menu_items[i],
                      i == ui->menu_index ? p->title : p->text, MOS_FONT_M);
    }
}

/* Modal card with the focused entry's name and blob size. */
static void draw_info_panel(const mos_fb *fb, const mos_launcher *ui)
{
    const mos_palette *p = pal();
    const int w = 200;
    const int h = 172;
    const int x = (fb->width - w) / 2;
    const int y = 74;
    const int cx = fb->width / 2;

    mos_ui_dim(fb);
    mos_ui_card(fb, x, y, w, h);
    mos_ui_tile(fb, cx - 26, y + 18, 52, -1, ui->names[ui->selected], tint_for(ui->selected));

    char name[MOS_IMAGE_NAME_LEN + 4];
    mos_text_fit(MOS_FONT_L, ui->names[ui->selected], w - 24, name, sizeof(name));
    mos_text_center(fb, cx, y + 80, name, p->title, MOS_FONT_L);

    char size[40];
    mos_snprintf(size, sizeof(size), "%u byte", (unsigned)ui->blob_size[ui->selected]);
    mos_text_center(fb, cx, y + 108, size, p->text_dim, MOS_FONT_S);
    mos_text_center(fb, cx, y + h - 28, "Nhấn phím bất kỳ", p->text_faint, MOS_FONT_S);
}

void mos_ui_draw(const mos_launcher *ui, const mos_fb *fb)
{
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);

    char note[24];
    note[0] = '\0';
    if (ui->count > 0) {
        mos_snprintf(note, sizeof(note), "%d / %d", ui->selected + 1, ui->count);
    }
    mos_ui_header(fb, "Trò chơi", note);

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
    /* S60 application shell: the left soft key opens Options, the right one
     * exits (p.82, Figure 91). */
    mos_ui_softkeys(fb, ui->soft_left != MOS_NULL ? ui->soft_left : "Tuỳ chọn",
                    ui->count > 0 ? "Chơi" : MOS_NULL,
                    ui->soft_right != MOS_NULL ? ui->soft_right : "Thoát");
    if (ui->menu_open) {
        draw_options_menu(fb, ui);
    }
    if (ui->info_open) {
        draw_info_panel(fb, ui);
    }
}

void mos_ui_draw_splash(const mos_fb *fb, int progress_percent)
{
    const mos_palette *p = pal();
    const int cx = fb->width / 2;
    mos_fb_gradient_dither(fb, 0, 0, fb->width, fb->height, p->bg, p->bg_bottom);
    mos_fb_glow(fb, cx, 130, 150, p->accent, 70);

    /* Logo: an accent tile with an "F". */
    mos_fb_round_grad(fb, cx - 34, 92, 68, 68, 22, mos_mix565(p->accent, MOS_COL_TITLE, 70),
                      mos_mix565(p->accent, MOS_COL_STATUS, 70));
    mos_text_center(fb, cx, 92 + (68 - mos_font_xl.height) / 2, "F", MOS_COL_TITLE, MOS_FONT_XL);

    mos_text_center(fb, cx, 176, "Francis's OS", p->title, MOS_FONT_L);
    mos_text_center(fb, cx, 202, "Phiên bản " MOS_OS_VERSION, p->text_dim, MOS_FONT_S);

    if (progress_percent < 0) {
        progress_percent = 0;
    }
    if (progress_percent > 100) {
        progress_percent = 100;
    }
    const int bar_w = 120;
    const int bar_x = cx - bar_w / 2;
    mos_fb_round(fb, bar_x, 262, bar_w, 4, 2, p->panel_edge, 256);
    const int filled = bar_w * progress_percent / 100;
    if (filled > 0) {
        mos_fb_round(fb, bar_x, 262, filled < 4 ? 4 : filled, 4, 2, p->accent, 256);
    }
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
