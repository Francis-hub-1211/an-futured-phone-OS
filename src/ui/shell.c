#include "mos_audio.h"
#include "mos_shell.h"

#include "mos_apps.h"
#include "mos_i18n.h"
#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_settings.h"
#include "mos_string.h"
#include "mos_text.h"
#include "mos_theme.h"

/* Application shell for a 240x320 panel.
 *
 *   0    status bar (clock, signal, battery) over the wallpaper
 *   22   screen title (Inter Bold) and an optional note on the right
 *   ...  screen body
 *   290  soft keys
 *
 * Screens: HOME (big clock, date, games card), MENU (3x3 grid of icon buttons,
 * the focused app named in the title), GAMES (the launcher grid), CLOCK (analog face), CALC, CALENDAR,
 * STOPWATCH, CONVERTER and SETTINGS. Navigation is one level at a time: Back
 * returns to the screen that opened the current one, and only the home
 * screen's Back leaves the OS.
 *
 * Everything visual reads the live mos_settings: the palette, the wallpaper,
 * the list label size and the clock options. Settings owns the values; this
 * file only honours them, so a change is visible on the very next frame.
 * Text on screen is Vietnamese; the *_text() helpers the tests call keep their
 * original English format.
 */

static const char *const k_app_names[MOS_SHELL_APPS] = {
    "Trò chơi", "Máy tính", "Lịch", "Bấm giờ", "Đổi đơn vị", "Đồng hồ", "Cài đặt"};
static const int k_app_icons[MOS_SHELL_APPS] = {MOS_ICON_GAMES,    MOS_ICON_CALC,  MOS_ICON_CALENDAR,
                                                MOS_ICON_TIMER,    MOS_ICON_UNITS, MOS_ICON_CLOCK,
                                                MOS_ICON_SETTINGS};
static const u16 k_app_tints[MOS_SHELL_APPS] = {MOS_COL_APP0, MOS_COL_APP6, MOS_COL_APP4,
                                                MOS_COL_APP5, MOS_COL_APP8, MOS_COL_APP2,
                                                MOS_COL_APP3};

/* sin(i * 6 degrees) * 1024, for the clock face and the stopwatch ring. */
static const s16 k_sin60[60] = {
    0,     107,   213,   316,   416,   512,   602,   685,   761,   828,   887,   935,
    974,   1002,  1018,  1024,  1018,  1002,  974,   935,   887,   828,   761,   685,
    602,   512,   416,   316,   213,   107,   0,     -107,  -213,  -316,  -416,  -512,
    -602,  -685,  -761,  -828,  -887,  -935,  -974,  -1002, -1018, -1024, -1018, -1002,
    -974,  -935,  -887,  -828,  -761,  -685,  -602,  -512,  -416,  -316,  -213,  -107};

static int sin60(int i)
{
    return k_sin60[((i % 60) + 60) % 60];
}

static int cos60(int i)
{
    return sin60(i + 15);
}

static const char *const k_weekdays[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const k_months[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

/* ------------------------------------------------------------------ time -- */

static int wrap(int value, int limit)
{
    const int r = value % limit;
    return r < 0 ? r + limit : r;
}

int mos_shell_clock_text(const mos_shell *sh, char *out, int cap)
{
    if (out == MOS_NULL || cap <= 0) {
        return 0;
    }
    if (!sh->time_valid) {
        return mos_snprintf(out, (size_t)cap, "--:--");
    }
    const int h = wrap(sh->hour, 24);
    const int mi = wrap(sh->minute, 60);
    const int s = wrap(sh->second, 60);

    if (sh->cfg.clock24) {
        if (sh->cfg.show_seconds) {
            return mos_snprintf(out, (size_t)cap, "%02d:%02d:%02d", h, mi, s);
        }
        return mos_snprintf(out, (size_t)cap, "%02d:%02d", h, mi);
    }
    int h12 = h % 12;
    if (h12 == 0) {
        h12 = 12;
    }
    const char *suffix = h < 12 ? " AM" : " PM";
    if (sh->cfg.show_seconds) {
        return mos_snprintf(out, (size_t)cap, "%d:%02d:%02d%s", h12, mi, s, suffix);
    }
    return mos_snprintf(out, (size_t)cap, "%d:%02d%s", h12, mi, suffix);
}

int mos_shell_date_text(const mos_shell *sh, char *out, int cap)
{
    if (out == MOS_NULL || cap <= 0) {
        return 0;
    }
    if (!sh->time_valid) {
        return mos_snprintf(out, (size_t)cap, "--");
    }
    const int wd = mos_app_weekday(sh->year, sh->month, sh->day);
    const char *day = wd >= 0 ? k_weekdays[wd] : "---";
    const char *month = (sh->month >= 1 && sh->month <= 12) ? k_months[sh->month - 1] : "---";
    return mos_snprintf(out, (size_t)cap, "%s %d %s %d", day, sh->day, month, sh->year);
}

static u32 now_ms(void)
{
    if (mos_plat == MOS_NULL || mos_plat->millis == MOS_NULL) {
        return 0u;
    }
    return mos_plat->millis();
}

/* --------------------------------------------------------------- drawing -- */

static const mos_palette *pal_of(const mos_shell *sh)
{
    return mos_settings_palette(sh->cfg.theme);
}

/* Scene cache: the static layer of a screen that redraws continuously (the
 * clock face and the stopwatch ring are drawn ~every frame, but their dial,
 * ticks and labels never change). It is rendered once, keyed by what affects
 * it, then memcpy'd on later frames; the caller draws only the moving parts
 * (hands, elapsed arc, time text) over it. Separate from the wallpaper cache,
 * which this layer already contains. 150 KB in .bss. */
#define SCENE_CAP (240 * 320)
static u16 g_scene[SCENE_CAP];
static u32 g_scene_key;
static u32 g_scene_extra;
static int g_scene_w;
static int g_scene_h;
static int g_scene_valid;

/* Try to serve fb from the cache. Returns 1 on a hit (fb filled), 0 on a miss
 * (the caller renders the static layer, then calls scene_save with the same
 * key). key must be nonzero and encode everything the static layer depends on. */
static int scene_load_x(const mos_fb *fb, u32 key, u32 extra)
{
    const int n = fb->width * fb->height;
    if (!g_scene_valid || g_scene_key != key || g_scene_extra != extra ||
        g_scene_w != fb->width || g_scene_h != fb->height || n > SCENE_CAP) {
        return 0;
    }
    mos_memcpy(fb->pixels, g_scene, (u32)n * 2u);
    return 1;
}

static void scene_save_x(const mos_fb *fb, u32 key, u32 extra)
{
    const int n = fb->width * fb->height;
    if (n > SCENE_CAP) {
        return;
    }
    mos_memcpy(g_scene, fb->pixels, (u32)n * 2u);
    g_scene_key = key;
    g_scene_extra = extra;
    g_scene_w = fb->width;
    g_scene_h = fb->height;
    g_scene_valid = 1;
}

/* Most layers depend only on the key; extra carries a value that does not fit
 * in its bits (the game count on HOME). */
static int scene_load(const mos_fb *fb, u32 key)
{
    return scene_load_x(fb, key, 0);
}

static void scene_save(const mos_fb *fb, u32 key)
{
    scene_save_x(fb, key, 0);
}

/* Key for a screen's static layer: screen id, theme and wallpaper style, which
 * are the only things that change the dial/ticks/labels. */
static u32 scene_key(int screen, const mos_shell *sh)
{
    return (u32)(screen + 1) | ((u32)sh->cfg.theme << 8) | ((u32)sh->cfg.wallpaper << 16);
}

/* Clock split for display: the big "18:57" and a small tail (":20", "SA"). */
static void clock_parts(const mos_shell *sh, char *big, int big_cap, char *tail, int tail_cap)
{
    tail[0] = '\0';
    if (!sh->time_valid) {
        mos_snprintf(big, (size_t)big_cap, "--:--");
        return;
    }
    const int h = wrap(sh->hour, 24);
    const int mi = wrap(sh->minute, 60);
    const int s = wrap(sh->second, 60);
    char sec[8];
    sec[0] = '\0';
    if (sh->cfg.show_seconds) {
        mos_snprintf(sec, sizeof(sec), ":%02d", s);
    }
    if (sh->cfg.clock24) {
        mos_snprintf(big, (size_t)big_cap, "%02d:%02d", h, mi);
        mos_snprintf(tail, (size_t)tail_cap, "%s", sec);
        return;
    }
    int h12 = h % 12;
    if (h12 == 0) {
        h12 = 12;
    }
    mos_snprintf(big, (size_t)big_cap, "%d:%02d", h12, mi);
    /* SA = sáng (a.m.), CH = chiều (p.m.). */
    mos_snprintf(tail, (size_t)tail_cap, "%s%s%s", sec, sec[0] ? " " : "", h < 12 ? "SA" : "CH");
}

/* "Thứ Năm, 17 tháng 12" */
static void date_vi(const mos_shell *sh, char *out, int cap)
{
    if (!sh->time_valid) {
        mos_snprintf(out, (size_t)cap, "Chưa có giờ hệ thống");
        return;
    }
    const int wd = mos_app_weekday(sh->year, sh->month, sh->day);
    mos_snprintf(out, (size_t)cap, "%s, %d tháng %d", mos_tr_weekday(wd), sh->day, sh->month);
}

/* Card used on the home screen and in apps: translucent panel + hairline. */
static void soft_card(const mos_fb *fb, const mos_palette *pal, int x, int y, int w, int h)
{
    mos_fb_round(fb, x, y, w, h, 18, pal->panel, 210);
    mos_fb_round_ring(fb, x, y, w, h, 18, 1, pal->panel_edge);
}

/* HOME is the idle screen and is redrawn every second. Its wallpaper, games
 * card and softkeys only change with theme, wallpaper or game count, so they
 * are cached; the status bar, clock and date are drawn over the cached layer.
 * The two groups do not overlap (status y<20, clock/date y 61..150, card from
 * y 212), so drawing order between them does not change any pixel. */
static void draw_home(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int cx = fb->width / 2;
    const u32 key = scene_key(MOS_SCREEN_HOME, sh);
    const u32 extra = (u32)sh->games.count + 1u;
    if (!scene_load_x(fb, key, extra)) {
        mos_ui_wallpaper(fb);
        /* Games card. */
        const int card_y = 212;
        soft_card(fb, pal, 14, card_y, fb->width - 28, 62);
        mos_ui_tile(fb, 26, card_y + 12, 38, MOS_ICON_GAMES, MOS_NULL, MOS_COL_APP0);
        char line[40];
        if (sh->games.count > 0) {
            mos_snprintf(line, sizeof(line), "%d trò chơi", sh->games.count);
        } else {
            mos_snprintf(line, sizeof(line), "Chưa có trò chơi");
        }
        mos_text_draw(fb, 76, card_y + 13, line, pal->text, MOS_FONT_M);
        mos_text_draw(fb, 76, card_y + 33, "Nhấn OK để mở menu", pal->text_faint, MOS_FONT_S);
        mos_icon_draw(fb, fb->width - 46, card_y + 21, MOS_ICON_CHEVRON, pal->text_faint);
        mos_ui_softkeys(fb, "Menu", "Mở", "Thoát");
        scene_save_x(fb, key, extra);
    }
    mos_ui_status_bar(fb);

    if (sh->cfg.show_clock) {
        char big[16];
        char tail[16];
        clock_parts(sh, big, sizeof(big), tail, sizeof(tail));
        const int bw = mos_text_width(MOS_FONT_XXL, big);
        const int tw = tail[0] ? mos_text_width(MOS_FONT_M, tail) + 4 : 0;
        const int x = cx - (bw + tw) / 2;
        /* Digit ink runs from y+15 to y+57: the clock sits at 76..118. */
        const int y = 61;
        mos_text_draw(fb, x, y, big, pal->title, MOS_FONT_XXL);
        if (tail[0]) {
            const int ty = y + mos_font_xxl.ascent - mos_font_m.ascent - 3;
            mos_text_draw(fb, x + bw + 4, ty, tail, pal->text_dim, MOS_FONT_M);
        }
    }
    if (sh->cfg.show_date) {
        char date[48];
        date_vi(sh, date, sizeof(date));
        mos_text_center(fb, cx, 130, date, pal->text_dim, MOS_FONT_M);
    }
}

/* The menu grid scrolls by whole rows; app_top is the first app of the top
 * visible row, so it is always a multiple of MOS_SHELL_GRID_COLS. */
static void ensure_app_visible(mos_shell *sh)
{
    const int row = sh->app / MOS_SHELL_GRID_COLS;
    int top_row = sh->app_top / MOS_SHELL_GRID_COLS;
    if (row < top_row) {
        top_row = row;
    } else if (row >= top_row + MOS_SHELL_GRID_ROWS) {
        top_row = row - MOS_SHELL_GRID_ROWS + 1;
    }
    if (top_row < 0) {
        top_row = 0;
    }
    sh->app_top = top_row * MOS_SHELL_GRID_COLS;
}

/* Grid moves: Left/Right step through the apps in reading order (wrapping),
 * Up/Down move a row and wrap within the column, like a Nokia S30+ menu. */
static int grid_down(int app)
{
    const int next = app + MOS_SHELL_GRID_COLS;
    return next < MOS_SHELL_APPS ? next : app % MOS_SHELL_GRID_COLS;
}

static int grid_up(int app)
{
    const int prev = app - MOS_SHELL_GRID_COLS;
    if (prev >= 0) {
        return prev;
    }
    int bottom = app % MOS_SHELL_GRID_COLS;
    while (bottom + MOS_SHELL_GRID_COLS < MOS_SHELL_APPS) {
        bottom += MOS_SHELL_GRID_COLS;
    }
    return bottom;
}

/* Nothing but the buttons: the focused app's name is the screen title. */
static void draw_apps(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int cell_w = fb->width / MOS_SHELL_GRID_COLS;
    const int cell_h = 76;
    const int top = MOS_UI_HEADER_H + 2;
    const int tile = 56;

    /* The grid of tiles never changes while navigating (only the selection
     * highlight and the title move), so cache the unselected tiles + wallpaper
     * + soft keys. Keyed by theme, style and the first visible row. */
    const u32 key = scene_key(MOS_SCREEN_APPS, sh) | ((u32)sh->app_top << 24);
    if (!scene_load(fb, key)) {
        mos_ui_wallpaper(fb);
        for (int k = 0; k < MOS_SHELL_GRID_COLS * MOS_SHELL_GRID_ROWS; k++) {
            const int i = sh->app_top + k;
            if (i >= MOS_SHELL_APPS) {
                break;
            }
            const int cx = (k % MOS_SHELL_GRID_COLS) * cell_w;
            const int cy = top + (k / MOS_SHELL_GRID_COLS) * cell_h;
            mos_ui_tile(fb, cx + (cell_w - tile) / 2, cy + (cell_h - tile) / 2, tile,
                        k_app_icons[i], MOS_NULL, k_app_tints[i]);
        }
        mos_ui_softkeys(fb, "Chọn", MOS_NULL, "Quay lại");
        scene_save(fb, key);
    }
    /* Dynamic over the cached grid: status bar, the focused app's name as the
     * title, and the selection highlight with the focused tile redrawn on top
     * (so the highlight sits behind it, exactly as a full redraw would). */
    mos_ui_status_bar(fb);
    mos_ui_header(fb, k_app_names[sh->app], MOS_NULL);
    const int k = sh->app - sh->app_top;
    if (sh->app < MOS_SHELL_APPS && k >= 0 && k < MOS_SHELL_GRID_COLS * MOS_SHELL_GRID_ROWS) {
        const int cx = (k % MOS_SHELL_GRID_COLS) * cell_w;
        const int cy = top + (k / MOS_SHELL_GRID_COLS) * cell_h;
        mos_fb_round(fb, cx + 4, cy + 2, cell_w - 8, cell_h - 4, 20, pal->sel, 256);
        mos_fb_round_ring(fb, cx + 4, cy + 2, cell_w - 8, cell_h - 4, 20, 2, pal->sel_edge);
        mos_ui_tile(fb, cx + (cell_w - tile) / 2, cy + (cell_h - tile) / 2, tile,
                    k_app_icons[sh->app], MOS_NULL, k_app_tints[sh->app]);
    }
}

static void draw_clock(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int cx = fb->width / 2;
    const int cy = 150;
    const int r = 80;

    /* The dial, ticks, numbers, header and soft keys never move: cache them. */
    if (!scene_load(fb, scene_key(MOS_SCREEN_CLOCK, sh))) {
        mos_ui_wallpaper(fb);
        mos_ui_header(fb, "Đồng hồ", MOS_NULL);
        mos_fb_disc(fb, cx, cy, r, pal->panel, 200);
        mos_fb_round_ring(fb, cx - r, cy - r, 2 * r + 1, 2 * r + 1, r, 1, pal->panel_edge);
        for (int i = 0; i < 60; i++) {
            const int sx = sin60(i), cs = cos60(i);
            if (i % 5 == 0) {
                mos_fb_line(fb, cx + sx * (r - 8) / 1024, cy - cs * (r - 8) / 1024,
                            cx + sx * (r - 15) / 1024, cy - cs * (r - 15) / 1024, 2, pal->text_dim);
            } else {
                mos_fb_blend(fb, cx + sx * (r - 9) / 1024, cy - cs * (r - 9) / 1024, 1, 1,
                             pal->text_faint, 256);
            }
        }
        static const char *const numbers[4] = {"12", "3", "6", "9"};
        for (int q = 0; q < 4; q++) {
            const int i = q * 15;
            const int nx = cx + sin60(i) * (r - 28) / 1024;
            const int ny = cy - cos60(i) * (r - 28) / 1024;
            mos_text_center(fb, nx, ny - mos_font_s.height / 2, numbers[q], pal->text_dim,
                            MOS_FONT_S);
        }
        mos_ui_softkeys(fb, MOS_NULL, MOS_NULL, "Quay lại");
        scene_save(fb, scene_key(MOS_SCREEN_CLOCK, sh));
    }
    /* Moving parts, over the cached dial. The status bar clock updates each
     * minute, so it is drawn fresh too. */
    mos_ui_status_bar(fb);

    const int h = sh->time_valid ? wrap(sh->hour, 24) : 10;
    const int m = sh->time_valid ? wrap(sh->minute, 60) : 10;
    const int s = sh->time_valid ? wrap(sh->second, 60) : 0;
    const int hi = (h % 12) * 5 + m / 12;
    mos_fb_line(fb, cx, cy, cx + sin60(hi) * 40 / 1024, cy - cos60(hi) * 40 / 1024, 5, pal->text);
    mos_fb_line(fb, cx, cy, cx + sin60(m) * 60 / 1024, cy - cos60(m) * 60 / 1024, 3, pal->text);
    if (sh->cfg.show_seconds) {
        mos_fb_line(fb, cx - sin60(s) * 14 / 1024, cy + cos60(s) * 14 / 1024,
                    cx + sin60(s) * 66 / 1024, cy - cos60(s) * 66 / 1024, 1, pal->accent);
    }
    mos_fb_disc(fb, cx, cy, 5, pal->accent, 256);
    mos_fb_disc(fb, cx, cy, 2, pal->panel, 256);

    char clock[16];
    mos_shell_clock_text(sh, clock, sizeof(clock));
    char date[48];
    date_vi(sh, date, sizeof(date));
    mos_text_center(fb, cx, 240, clock, pal->text, MOS_FONT_M);
    mos_text_center(fb, cx, 260, date, pal->text_faint, MOS_FONT_S);

    mos_ui_softkeys(fb, MOS_NULL, MOS_NULL, "Quay lại");
}

static char op_glyph_buf[4];

static const char *op_glyph(char op)
{
    switch (op) {
    case '-':
        return "−";
    case '*':
        return "×";
    case '/':
        return "÷";
    default:
        op_glyph_buf[0] = op;
        op_glyph_buf[1] = '\0';
        return op_glyph_buf;
    }
}

/* Big number that shrinks to a smaller font when it would not fit. */
static void draw_number_right(const mos_fb *fb, int right, int bottom, int max_w,
                              const char *text, u16 color)
{
    const mos_font *f = MOS_FONT_XL;
    if (mos_text_width(f, text) > max_w) {
        f = MOS_FONT_L;
    }
    mos_text_right(fb, right, bottom - f->height, text, color, f);
}

static void draw_calc(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Máy tính", MOS_NULL);

    const int dx = 12, dy = 62, dw = fb->width - 24, dh = 88;
    soft_card(fb, pal, dx, dy, dw, dh);

    char text[24];
    mos_calc_text(&sh->calc, text, sizeof(text));
    draw_number_right(fb, dx + dw - 16, dy + dh - 6, dw - 32, mos_tr(text), pal->title);

    if (sh->calc.op != 0) {
        char pending[32];
        mos_snprintf(pending, sizeof(pending), "%ld %s", sh->calc.acc, op_glyph(sh->calc.op));
        mos_text_right(fb, dx + dw - 16, dy + 10, pending, pal->text_dim, MOS_FONT_M);
    }

    /* Which arrow does what: four chips. */
    static const char *const arrows[4] = {"▲", "▼", "◀", "▶"};
    static const char *const ops[4] = {"+", "−", "×", "÷"};
    for (int i = 0; i < 4; i++) {
        const int x = 12 + (i % 2) * 112;
        const int y = 162 + (i / 2) * 44;
        const int on = sh->calc.op != 0 && mos_strcmp(op_glyph(sh->calc.op), ops[i]) == 0;
        mos_fb_round(fb, x, y, 104, 38, 14, on ? pal->sel : pal->panel, on ? 256 : 180);
        mos_text_draw(fb, x + 14, y + (38 - mos_font_s.height) / 2, arrows[i], pal->text_faint,
                      MOS_FONT_S);
        mos_text_center(fb, x + 62, y + (38 - mos_font_l.height) / 2, ops[i],
                        on ? pal->sel_edge : pal->text, MOS_FONT_L);
    }
    mos_text_center(fb, fb->width / 2, 258, "OK hoặc # = bằng   ·   * xoá", pal->text_faint,
                    MOS_FONT_S);

    mos_ui_softkeys(fb, "Xoá", "=", "Quay lại");
}

static void draw_calendar(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Lịch", sh->cal_today ? "Hôm nay" : MOS_NULL);

    char month[32];
    mos_snprintf(month, sizeof(month), "Tháng %d, %d", sh->cal.month, sh->cal.year);
    mos_text_draw(fb, 16, 60, month, pal->text, MOS_FONT_M);

    const int cell_w = 32;
    const int left = (fb->width - cell_w * 7) / 2;
    for (int i = 0; i < 7; i++) {
        mos_text_center(fb, left + i * cell_w + cell_w / 2, 84, mos_tr_weekday_short(i),
                        i == 0 ? mos_mix565(pal->text_faint, MOS_COL_WARN, 140) : pal->text_faint,
                        MOS_FONT_S);
    }

    const int first = mos_app_weekday(sh->cal.year, sh->cal.month, 1);
    const int days = mos_app_days_in_month(sh->cal.year, sh->cal.month);
    if (first >= 0 && days > 0) {
        const int is_this_month =
            sh->time_valid && sh->year == sh->cal.year && sh->month == sh->cal.month;
        for (int d = 1; d <= days; d++) {
            const int index = first + d - 1;
            const int col = index % 7;
            const int cx = left + col * cell_w + cell_w / 2;
            const int cy = 113 + (index / 7) * 29;
            char label[4];
            mos_snprintf(label, sizeof(label), "%d", d);
            u16 fg = col == 0 ? mos_mix565(pal->text, MOS_COL_WARN, 150) : pal->text;
            if (d == sh->cal.day) {
                mos_fb_disc(fb, cx, cy, 13, pal->accent, 256);
                fg = pal->status;
            } else if (is_this_month && d == sh->day) {
                mos_fb_round_ring(fb, cx - 13, cy - 13, 27, 27, 13, 1, pal->accent);
            }
            mos_text_center(fb, cx + 1, cy - mos_font_m.height / 2, label, fg, MOS_FONT_M);
        }
    }

    mos_ui_softkeys(fb, "Hôm nay", MOS_NULL, "Quay lại");
}

/* Redrawn every frame while running. Wallpaper, header, dial panel, state
 * pill and softkeys depend only on theme, wallpaper and running, so they are
 * cached; status bar, the 60 ring dots and the time are drawn over them. The
 * dots (y 69..227) stay outside the panel disc and above the pill (y 240), so
 * the order change keeps every pixel the same. */
static void draw_stopwatch(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const u32 ms = mos_stopwatch_elapsed(&sh->stopwatch, now_ms());
    const int cx = fb->width / 2;
    const int cy = 148;
    const int r = 76;
    const int lit = (int)((ms / 1000u) % 60u);
    const u32 key = scene_key(MOS_SCREEN_STOPWATCH, sh) | (sh->stopwatch.running ? 1u << 24 : 0u);
    if (!scene_load(fb, key)) {
        mos_ui_wallpaper(fb);
        mos_ui_header(fb, "Bấm giờ", MOS_NULL);
        mos_fb_disc(fb, cx, cy, r - 12, pal->panel, 150);
        const char *state = sh->stopwatch.running ? "Đang chạy" : "Đã dừng";
        const int pw = mos_text_width(MOS_FONT_S, state) + 26;
        const u16 dot = sh->stopwatch.running ? MOS_COL_OK : pal->text_faint;
        mos_fb_round(fb, cx - pw / 2, 240, pw, 22, 11, pal->panel, 220);
        mos_fb_disc(fb, cx - pw / 2 + 11, 250, 3, dot, 256);
        mos_text_draw(fb, cx - pw / 2 + 19, 240 + (22 - mos_font_s.height) / 2, state, pal->text,
                      MOS_FONT_S);
        mos_ui_softkeys(fb, "Đặt lại", sh->stopwatch.running ? "Dừng" : "Bắt đầu", "Quay lại");
        scene_save(fb, key);
    }
    mos_ui_status_bar(fb);
    for (int i = 0; i < 60; i++) {
        const int x = cx + sin60(i) * r / 1024;
        const int y = cy - cos60(i) * r / 1024;
        if (ms > 0 && i <= lit) {
            mos_fb_disc(fb, x, y, i == lit ? 3 : 2, pal->accent, 256);
        } else {
            mos_fb_disc(fb, x, y, 1, pal->text_faint, 200);
        }
    }

    char text[16];
    mos_stopwatch_text(ms, text, sizeof(text));
    const mos_font *f = mos_text_width(MOS_FONT_XL, text) <= 2 * (r - 18) ? MOS_FONT_XL : MOS_FONT_L;
    mos_text_center(fb, cx, cy - f->height / 2, text, pal->title, f);
}

/* "25 CM" -> number "25" and unit "cm". */
static void split_value(const char *text, char *num, int num_cap, const char **unit)
{
    int last_space = -1;
    for (int i = 0; text[i] != '\0'; i++) {
        if (text[i] == ' ') {
            last_space = i;
        }
    }
    *unit = "";
    if (last_space < 0) {
        mos_snprintf(num, (size_t)num_cap, "%s", text);
        return;
    }
    int n = last_space < num_cap - 1 ? last_space : num_cap - 1;
    for (int i = 0; i < n; i++) {
        num[i] = text[i];
    }
    num[n] = '\0';
    *unit = mos_tr(text + last_space + 1);
}

static void draw_value_card(const mos_fb *fb, const mos_palette *pal, int y, const char *label,
                            const char *value, u16 color)
{
    soft_card(fb, pal, 12, y, fb->width - 24, 70);
    mos_text_draw(fb, 28, y + 9, label, pal->text_faint, MOS_FONT_S);
    char num[24];
    const char *unit;
    split_value(value, num, sizeof(num), &unit);
    const mos_font *f = mos_text_width(MOS_FONT_XL, num) > 150 ? MOS_FONT_L : MOS_FONT_XL;
    const int base = y + 62;
    const int w = mos_text_draw(fb, 28, base - f->ascent, num, color, f);
    mos_text_draw(fb, 28 + w + 6, base - mos_font_m.ascent, unit, pal->text_dim, MOS_FONT_M);
}

static void draw_converter(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Đổi đơn vị", MOS_NULL);

    static const char *const modes[MOS_CONV_MODES] = {"cm → in", "kg → lb", "°C → °F"};
    const int mode = sh->conv.mode % MOS_CONV_MODES;
    for (int i = 0; i < MOS_CONV_MODES; i++) {
        const int x = 12 + i * 74;
        const int on = i == mode;
        mos_fb_round(fb, x, 60, 68, 24, 12, on ? pal->accent : pal->panel, on ? 256 : 200);
        mos_text_center(fb, x + 34, 60 + (24 - mos_font_s.height) / 2, modes[i],
                        on ? pal->status : pal->text_dim, MOS_FONT_S);
    }

    char from[24];
    char to[24];
    mos_conv_text(&sh->conv, from, sizeof(from), to, sizeof(to));
    draw_value_card(fb, pal, 96, "Nhập", from, pal->title);
    draw_value_card(fb, pal, 176, "Kết quả", to, pal->accent);

    /* Arrow badge between the cards. */
    mos_fb_disc(fb, fb->width / 2, 171, 11, pal->panel_edge, 256);
    mos_text_center(fb, fb->width / 2, 171 - mos_font_s.height / 2, "↓", pal->text, MOS_FONT_S);

    mos_text_center(fb, fb->width / 2, 256, "◀ ▶ đổi loại   ·   phím số để nhập", pal->text_faint,
                    MOS_FONT_S);

    mos_ui_softkeys(fb, "Xoá", MOS_NULL, "Quay lại");
}

/* ---------------------------------------------------------------- input -- */

void mos_shell_init(mos_shell *sh)
{
    mos_memset(sh, 0, sizeof(*sh));
    mos_ui_init(&sh->games);
    /* Inside the shell the grid is a sub-screen, so its right soft key goes
     * back to the menu instead of leaving the OS. */
    sh->games.soft_left = "Tuỳ chọn";
    sh->games.soft_right = "Quay lại";

    sh->screen = MOS_SCREEN_HOME;
    /* The platform's saved values (or the defaults when it has no store). */
    mos_settings_load(&sh->cfg);
    mos_settings_app_init(&sh->setapp);

    mos_calc_init(&sh->calc);
    mos_cal_set(&sh->cal, 2000, 1, 1);
    sh->cal_today = 1;
    mos_stopwatch_init(&sh->stopwatch, now_ms());
    mos_conv_init(&sh->conv);
}

void mos_shell_set_games(mos_shell *sh, const mos_image *img)
{
    mos_ui_set_games(&sh->games, img);
}

int mos_shell_add_name(mos_shell *sh, const char *name)
{
    return mos_ui_add_name(&sh->games, name);
}

void mos_shell_set_time(mos_shell *sh, int year, int month, int day, int hour, int minute,
                        int second)
{
    sh->year = year;
    sh->month = month;
    sh->day = day;
    sh->hour = hour;
    sh->minute = minute;
    sh->second = second;
    sh->time_valid = 1;
    /* The calendar follows the clock until the user browses to another day. */
    if (sh->cal_today) {
        mos_cal_set(&sh->cal, year, month, day);
    }
}

int mos_shell_selected_index(const mos_shell *sh)
{
    return mos_ui_selected_index(&sh->games);
}

void mos_shell_draw(const mos_shell *sh, const mos_fb *fb)
{
    /* One palette and wallpaper for the whole frame, the launcher grid
     * included. The status bar shows the time everywhere but home, where the
     * big clock already does. */
    mos_ui_set_palette(mos_settings_palette(sh->cfg.theme));
    mos_ui_set_wallpaper(sh->cfg.wallpaper);
    if (sh->screen == MOS_SCREEN_HOME || !sh->time_valid) {
        mos_ui_set_status_time(MOS_NULL);
    } else {
        char big[16];
        char tail[16];
        clock_parts(sh, big, sizeof(big), tail, sizeof(tail));
        mos_ui_set_status_time(big);
    }

    switch (sh->screen) {
    case MOS_SCREEN_APPS:
        draw_apps(sh, fb);
        break;
    case MOS_SCREEN_GAMES:
        mos_ui_draw(&sh->games, fb);
        break;
    case MOS_SCREEN_CLOCK:
        draw_clock(sh, fb);
        break;
    case MOS_SCREEN_SETTINGS:
        mos_settings_app_draw(&sh->setapp, &sh->cfg, fb);
        break;
    case MOS_SCREEN_CALC:
        draw_calc(sh, fb);
        break;
    case MOS_SCREEN_CALENDAR:
        draw_calendar(sh, fb);
        break;
    case MOS_SCREEN_STOPWATCH:
        draw_stopwatch(sh, fb);
        break;
    case MOS_SCREEN_CONVERTER:
        draw_converter(sh, fb);
        break;
    default:
        draw_home(sh, fb);
        break;
    }
}

static void open_app(mos_shell *sh)
{
    switch (sh->app) {
    case 0:
        sh->screen = MOS_SCREEN_GAMES;
        break;
    case 1:
        sh->screen = MOS_SCREEN_CALC;
        break;
    case 2:
        if (sh->cal_today && sh->time_valid) {
            mos_cal_set(&sh->cal, sh->year, sh->month, sh->day);
        }
        sh->screen = MOS_SCREEN_CALENDAR;
        break;
    case 3:
        mos_stopwatch_reset(&sh->stopwatch, now_ms());
        sh->screen = MOS_SCREEN_STOPWATCH;
        break;
    case 4:
        sh->screen = MOS_SCREEN_CONVERTER;
        break;
    case 5:
        sh->screen = MOS_SCREEN_CLOCK;
        break;
    default:
        mos_settings_app_open(&sh->setapp);
        sh->screen = MOS_SCREEN_SETTINGS;
        break;
    }
}

/* ------------------------------------------------------- open/close anim -- */

/* Two scratch frames: the menu and the app, each rendered once when a
 * transition starts, then composited cheaply every frame. 240x320 RGB565.
 * The "from" frame shares its 150 KB with the scene cache: a transition draws
 * nothing else until it ends, and the scene cache is marked empty once the
 * frame is taken, so the next clock/stopwatch frame re-renders its static
 * layer once. */
#define ANIM_CAP SCENE_CAP
#define g_anim_from g_scene
static u16 g_anim_to[ANIM_CAP];

/* An app screen (not HOME, not the menu). */
static int is_app_screen(int screen)
{
    return screen >= MOS_SCREEN_GAMES;
}

/* smoothstep(t/dur) scaled to 0..256. */
static int anim_ease(u32 elapsed, u32 dur)
{
    if (elapsed >= dur) {
        return 256;
    }
    const s64 t = (s64)elapsed * 256 / dur; /* 0..256 linear */
    return (int)((t * t * (3 * 256 - 2 * t)) / (256 * 256));
}

static int lerp_i(int a, int b, int t256)
{
    return a + (b - a) * t256 / 256;
}

/* Centre of the focused menu tile, matching draw_apps's grid layout. */
static void menu_icon_center(const mos_shell *sh, const mos_fb *fb, int *cx, int *cy)
{
    const int cell_w = fb->width / MOS_SHELL_GRID_COLS;
    const int cell_h = 76;
    const int top = MOS_UI_HEADER_H + 2;
    const int k = sh->app - sh->app_top;
    *cx = (k % MOS_SHELL_GRID_COLS) * cell_w + cell_w / 2;
    *cy = top + (k / MOS_SHELL_GRID_COLS) * cell_h + cell_h / 2;
}

static int shell_handle_key(mos_shell *sh, int key);

int mos_shell_handle(mos_shell *sh, int key)
{
    /* While a transition is on screen, swallow input so a second press cannot
     * start another one mid-flight. The animation is short (MOS_SHELL_ANIM_MS). */
    if (sh->anim_phase == 2) {
        return MOS_UI_NONE;
    }
    /* Short key tone, like a Nokia keypad, only where a speaker exists. */
    if (mos_audio_output()) {
        mos_audio_tone(1400, 18, 90, MOS_WAVE_SQUARE);
    }
    const int from = sh->screen;
    const int action = shell_handle_key(sh, key);
    const int to = sh->screen;
    /* Arm an open (menu -> app) or close (app -> menu) transition. */
    if (from == MOS_SCREEN_APPS && is_app_screen(to)) {
        sh->anim_phase = 1;
        sh->anim_dir = 1;
    } else if (is_app_screen(from) && to == MOS_SCREEN_APPS) {
        sh->anim_phase = 1;
        sh->anim_dir = 2;
    } else {
        return action;
    }
    sh->anim_from_screen = from;
    sh->anim_to_screen = to;
    return action;
}

int mos_shell_draw_anim(mos_shell *sh, const mos_fb *fb, u32 now_ms)
{
    if (sh == MOS_NULL || fb == MOS_NULL || fb->pixels == MOS_NULL) {
        return 0;
    }
    const int n = fb->width * fb->height;
    /* Too big for the scratch frames, or no transition: just draw. */
    if (sh->anim_phase == 0 || n > ANIM_CAP) {
        if (sh->anim_phase != 0) {
            sh->anim_phase = 0;
        }
        mos_shell_draw(sh, fb);
        return 0;
    }

    if (sh->anim_phase == 1) {
        /* Render both endpoints once. The shell is at anim_to_screen now. */
        menu_icon_center(sh, fb, &sh->anim_icon_cx, &sh->anim_icon_cy);
        mos_shell_draw(sh, fb);
        mos_memcpy(g_anim_to, fb->pixels, (u32)n * 2u);
        sh->screen = sh->anim_from_screen;
        mos_shell_draw(sh, fb);
        mos_memcpy(g_anim_from, fb->pixels, (u32)n * 2u);
        g_scene_valid = 0;                  /* g_anim_from is g_scene */
        sh->screen = sh->anim_to_screen;
        sh->anim_start_ms = now_ms;
        sh->anim_phase = 2;
    }

    const int e = anim_ease(now_ms - sh->anim_start_ms, MOS_SHELL_ANIM_MS);
    if (e >= 256) {
        sh->anim_phase = 0;
        mos_shell_draw(sh, fb);
        return 0;
    }

    const int W = fb->width;
    const int H = fb->height;
    const int open = sh->anim_dir == 1;
    /* prog = how fully the app covers the screen: 256 = full, 0 = icon size. */
    const int prog = open ? e : 256 - e;
    const u16 *app = open ? g_anim_to : g_anim_from;
    const u16 *menu = open ? g_anim_from : g_anim_to;

    /* Background: the menu, dimmed as the app grows over it. */
    mos_fb_copy_blend(fb, menu, MOS_COL_STATUS, prog / 2);

    /* Foreground: the app, scaling between icon size and full screen, fading. */
    const int rw = lerp_i(66, W, prog);
    const int rh = lerp_i(88, H, prog);
    const int cx = lerp_i(sh->anim_icon_cx, W / 2, prog);
    const int cy = lerp_i(sh->anim_icon_cy, H / 2, prog);
    mos_fb_blit_scaled_alpha(fb, app, W, H, cx - rw / 2, cy - rh / 2, rw, rh, prog);
    return 1;
}

static int shell_handle_key(mos_shell *sh, int key)
{
    switch (sh->screen) {
    case MOS_SCREEN_HOME:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            return MOS_UI_EXIT;
        }
        if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT || key == MOS_KEY_DOWN ||
            key == MOS_KEY_UP) {
            sh->screen = MOS_SCREEN_APPS;
            sh->app = 0;
            sh->app_top = 0;
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_APPS:
        if (key == MOS_KEY_UP) {
            sh->app = grid_up(sh->app);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_DOWN) {
            sh->app = grid_down(sh->app);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_LEFT) {
            sh->app = wrap(sh->app - 1, MOS_SHELL_APPS);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_RIGHT) {
            sh->app = wrap(sh->app + 1, MOS_SHELL_APPS);
            ensure_app_visible(sh);
        } else if (key >= MOS_KEY_1 && key <= MOS_KEY_9) {
            /* Number keys pick the button at that place on screen. */
            const int index = sh->app_top + (key - MOS_KEY_1);
            if (index < MOS_SHELL_APPS) {
                sh->app = index;
            }
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_HOME;
        } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT) {
            open_app(sh);
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_GAMES: {
        /* Back leaves the grid for the menu, but only when no pop-up owns the
         * key: the Options list and the info panel handle Back themselves. */
        if ((key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) && !sh->games.menu_open &&
            !sh->games.info_open) {
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        const int action = mos_ui_handle(&sh->games, key);
        return action == MOS_UI_EXIT ? MOS_UI_NONE : action;
    }

    case MOS_SCREEN_CLOCK:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT || key == MOS_KEY_OK) {
            sh->screen = MOS_SCREEN_APPS;
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_CALC:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        if (key == MOS_KEY_SOFT_LEFT) {
            mos_calc_key(&sh->calc, MOS_KEY_STAR);
            return MOS_UI_NONE;
        }
        mos_calc_key(&sh->calc, key);
        return MOS_UI_NONE;

    case MOS_SCREEN_CALENDAR:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        if (key == MOS_KEY_SOFT_LEFT || key == MOS_KEY_OK) {
            sh->cal_today = 1;
            if (sh->time_valid) {
                mos_cal_set(&sh->cal, sh->year, sh->month, sh->day);
            }
            return MOS_UI_NONE;
        }
        sh->cal_today = 0;
        if (key == MOS_KEY_LEFT) {
            mos_cal_step_days(&sh->cal, -1);
        } else if (key == MOS_KEY_RIGHT) {
            mos_cal_step_days(&sh->cal, 1);
        } else if (key == MOS_KEY_UP) {
            mos_cal_step_days(&sh->cal, -7);
        } else if (key == MOS_KEY_DOWN) {
            mos_cal_step_days(&sh->cal, 7);
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_STOPWATCH:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
        } else if (key == MOS_KEY_OK) {
            mos_stopwatch_toggle(&sh->stopwatch, now_ms());
        } else if (key == MOS_KEY_SOFT_LEFT) {
            mos_stopwatch_reset(&sh->stopwatch, now_ms());
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_CONVERTER:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        if (key == MOS_KEY_SOFT_LEFT) {
            mos_conv_key(&sh->conv, MOS_KEY_STAR);
            return MOS_UI_NONE;
        }
        mos_conv_key(&sh->conv, key);
        return MOS_UI_NONE;

    case MOS_SCREEN_SETTINGS: {
        const int action = mos_settings_app_key(&sh->setapp, &sh->cfg, key);
        if (action == MOS_SET_BACK) {
            /* Values change live; the store is written once on the way out so a
             * held arrow key does not hammer the flash. */
            mos_settings_save(&sh->cfg);
            sh->screen = MOS_SCREEN_APPS;
        }
        return MOS_UI_NONE;
    }

    default:
        return MOS_UI_NONE;
    }
}
