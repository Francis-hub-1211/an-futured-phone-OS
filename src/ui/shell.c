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

/* Apps by id. The menu shows them in this order, but APP_FILES (File
 * manager) only while a memory card is inserted; it then sits just before
 * Settings, so every other app keeps its place. */
enum {
    APP_GAMES,
    APP_CALC,
    APP_CALENDAR,
    APP_STOPWATCH,
    APP_UNITS,
    APP_CLOCK,
    APP_TORCH,
    APP_FILES,
    APP_SETTINGS,
    APP_IDS
};
static const char *const k_app_names[APP_IDS] = {"Trò chơi", "Máy tính",   "Lịch",
                                                 "Bấm giờ",  "Đổi đơn vị", "Đồng hồ",
                                                 "Đèn pin",  "Quản lý tệp", "Cài đặt"};
static const int k_app_icons[APP_IDS] = {MOS_ICON_GAMES, MOS_ICON_CALC,   MOS_ICON_CALENDAR,
                                         MOS_ICON_TIMER, MOS_ICON_UNITS,  MOS_ICON_CLOCK,
                                         MOS_ICON_TORCH, MOS_ICON_FOLDER, MOS_ICON_SETTINGS};
static const u16 k_app_tints[APP_IDS] = {MOS_COL_APP0, MOS_COL_APP6, MOS_COL_APP4,
                                         MOS_COL_APP5, MOS_COL_APP8, MOS_COL_APP2,
                                         MOS_COL_APP1, MOS_COL_APP9, MOS_COL_APP3};

int mos_shell_app_count(void)
{
    return mos_sd_present() ? MOS_SHELL_APPS_MAX : MOS_SHELL_APPS;
}

/* App id of menu button i (0..mos_shell_app_count()-1). */
static int app_id(int i)
{
    if (i >= APP_FILES && !mos_sd_present()) {
        return i + 1;   /* no card: Settings follows Clock */
    }
    return i;
}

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
    return next < mos_shell_app_count() ? next : app % MOS_SHELL_GRID_COLS;
}

static int grid_up(int app)
{
    const int prev = app - MOS_SHELL_GRID_COLS;
    if (prev >= 0) {
        return prev;
    }
    int bottom = app % MOS_SHELL_GRID_COLS;
    while (bottom + MOS_SHELL_GRID_COLS < mos_shell_app_count()) {
        bottom += MOS_SHELL_GRID_COLS;
    }
    return bottom;
}

/* Nothing but the buttons: the focused app's name is the screen title. */
/* Menu highlight in flight (GLIDE): set only while mos_shell_draw_anim draws
 * a GLIDE frame. The highlight sits between button g_glide_from and the
 * focused one, g_glide_t of the way (0..256). */
static int g_glide_on;
static int g_glide_from;
static int g_glide_t;

static void draw_apps(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int cell_w = fb->width / MOS_SHELL_GRID_COLS;
    const int cell_h = 76;
    const int top = MOS_UI_HEADER_H + 2;
    const int tile = 56;

    /* The grid of tiles never changes while navigating (only the selection
     * highlight and the title move), so cache the unselected tiles + wallpaper
     * + soft keys. Keyed by theme, style, the first visible row and whether
     * the card's File manager button is there. */
    const int napps = mos_shell_app_count();
    const u32 key = scene_key(MOS_SCREEN_APPS, sh) | ((u32)sh->app_top << 24) |
                    (napps > MOS_SHELL_APPS ? 1u << 30 : 0u);
    if (!scene_load(fb, key)) {
        mos_ui_wallpaper(fb);
        for (int k = 0; k < MOS_SHELL_GRID_COLS * MOS_SHELL_GRID_ROWS; k++) {
            const int i = sh->app_top + k;
            if (i >= napps) {
                break;
            }
            const int cx = (k % MOS_SHELL_GRID_COLS) * cell_w;
            const int cy = top + (k / MOS_SHELL_GRID_COLS) * cell_h;
            mos_ui_tile(fb, cx + (cell_w - tile) / 2, cy + (cell_h - tile) / 2, tile,
                        k_app_icons[app_id(i)], MOS_NULL, k_app_tints[app_id(i)]);
        }
        mos_ui_softkeys(fb, "Chọn", MOS_NULL, "Quay lại");
        scene_save(fb, key);
    }
    /* Dynamic over the cached grid: status bar, the focused app's name as the
     * title, and the selection highlight with the focused tile redrawn on top
     * (so the highlight sits behind it, exactly as a full redraw would). */
    mos_ui_status_bar(fb);
    const int id = app_id(sh->app < napps ? sh->app : napps - 1);
    mos_ui_header(fb, k_app_names[id], MOS_NULL);
    const int k = sh->app - sh->app_top;
    const int cells = MOS_SHELL_GRID_COLS * MOS_SHELL_GRID_ROWS;
    const int kf = g_glide_from - sh->app_top;
    if (g_glide_on && sh->app < napps && k >= 0 && k < cells && kf >= 0 && kf < cells &&
        g_glide_from < napps) {
        /* The highlight between two buttons; every button it overlaps is drawn
         * again on top of it, so it passes behind them. */
        const int fx = (kf % MOS_SHELL_GRID_COLS) * cell_w;
        const int fy = top + (kf / MOS_SHELL_GRID_COLS) * cell_h;
        const int tx = (k % MOS_SHELL_GRID_COLS) * cell_w;
        const int ty = top + (k / MOS_SHELL_GRID_COLS) * cell_h;
        const int hx = fx + (tx - fx) * g_glide_t / 256;
        const int hy = fy + (ty - fy) * g_glide_t / 256;
        mos_fb_round(fb, hx + 4, hy + 2, cell_w - 8, cell_h - 4, 20, pal->sel, 256);
        mos_fb_round_ring(fb, hx + 4, hy + 2, cell_w - 8, cell_h - 4, 20, 2, pal->sel_edge);
        for (int c = 0; c < cells; c++) {
            const int i = sh->app_top + c;
            if (i >= napps) {
                break;
            }
            const int cx = (c % MOS_SHELL_GRID_COLS) * cell_w;
            const int cy = top + (c / MOS_SHELL_GRID_COLS) * cell_h;
            if (cx + cell_w <= hx || cx >= hx + cell_w || cy + cell_h <= hy || cy >= hy + cell_h) {
                continue;
            }
            mos_ui_tile(fb, cx + (cell_w - tile) / 2, cy + (cell_h - tile) / 2, tile,
                        k_app_icons[app_id(i)], MOS_NULL, k_app_tints[app_id(i)]);
        }
        return;
    }
    if (sh->app < napps && k >= 0 && k < cells) {
        const int cx = (k % MOS_SHELL_GRID_COLS) * cell_w;
        const int cy = top + (k / MOS_SHELL_GRID_COLS) * cell_h;
        mos_fb_round(fb, cx + 4, cy + 2, cell_w - 8, cell_h - 4, 20, pal->sel, 256);
        mos_fb_round_ring(fb, cx + 4, cy + 2, cell_w - 8, cell_h - 4, 20, 2, pal->sel_edge);
        mos_ui_tile(fb, cx + (cell_w - tile) / 2, cy + (cell_h - tile) / 2, tile,
                    k_app_icons[id], MOS_NULL, k_app_tints[id]);
    }
}

static int can_set_time(void);
static void toast(mos_shell *sh, const char *text);
static void ring_stop(mos_shell *sh, int snooze);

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
    if (sh->alarm_on) {
        char al[32];
        mos_snprintf(al, sizeof(al), "Báo thức %02d:%02d", sh->alarm_hour, sh->alarm_minute);
        const int w = mos_text_width(&mos_font_s, al) + MOS_ICON_SIZE + 4;
        mos_icon_draw(fb, cx - w / 2, 274, MOS_ICON_ALARM, pal->accent);
        mos_text_draw(fb, cx - w / 2 + MOS_ICON_SIZE + 4, 277, al, pal->accent, MOS_FONT_S);
    }

    mos_ui_softkeys(fb, "Báo thức", can_set_time() ? "Đặt giờ" : MOS_NULL, "Quay lại");
}

/* ------------------------------------------------------------------ snake -- */

static void draw_snake(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const mos_snake *s = &sh->snake;
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    char note[32];
    mos_snprintf(note, sizeof(note), "Điểm %d · Kỷ lục %d", s->score, s->best);
    mos_ui_header(fb, MOS_SHELL_SNAKE_NAME, note);
    const int top = MOS_UI_HEADER_H + 2;
    const int h = fb->height - MOS_UI_FOOTER_H - top - 2;
    /* a Nokia-ish green screen */
    mos_snake_draw(s, fb, 0, top, fb->width, h, MOS_RGB565(170, 204, 120),
                   MOS_RGB565(52, 70, 40), MOS_RGB565(46, 66, 34), MOS_RGB565(20, 34, 14),
                   MOS_RGB565(196, 58, 40));
    const char *msg = MOS_NULL;
    const char *sub = MOS_NULL;
    char over[40];
    switch (s->state) {
    case MOS_SNAKE_READY:
        msg = "Bấm 5 để chơi";
        sub = "2 4 6 8 hoặc mũi tên để rẽ";
        break;
    case MOS_SNAKE_PAUSE:
        msg = "Tạm dừng";
        sub = "Bấm 5 để chơi tiếp";
        break;
    case MOS_SNAKE_OVER:
    case MOS_SNAKE_WON:
        mos_snprintf(over, sizeof(over), "%s Điểm %d",
                     s->state == MOS_SNAKE_WON ? "Thắng rồi!" : "Thua rồi!", s->score);
        msg = over;
        sub = "Bấm 5 để chơi lại";
        break;
    default:
        break;
    }
    if (msg != MOS_NULL) {
        const int cy = top + h / 2;
        mos_fb_round(fb, 24, cy - 30, fb->width - 48, 56, 10, MOS_RGB565(20, 30, 14), 220);
        mos_text_center(fb, fb->width / 2, cy - 24, msg, MOS_RGB565(230, 240, 210), MOS_FONT_M);
        mos_text_center(fb, fb->width / 2, cy + 2, sub, MOS_RGB565(170, 204, 120), MOS_FONT_S);
    }
    mos_ui_softkeys(fb, s->state == MOS_SNAKE_RUN ? "Dừng" : "Chơi", MOS_NULL, "Thoát");
    (void)pal;
}

/* ------------------------------------------------- clock editors, ringing -- */

static int can_set_time(void)
{
    return mos_plat != MOS_NULL && mos_plat->time_set != MOS_NULL;
}

/* One row of editable numbers: "07 : 30" or "19 / 12 / 2026". The focused
 * field sits on a highlight. */
static void draw_fields(const mos_shell *sh, const mos_fb *fb, int y, const int *values,
                        const int *widths, int n, int first_field, const char *sep,
                        const mos_font *font)
{
    const mos_palette *pal = pal_of(sh);
    char parts[5][8];
    int w_total = 0;
    const int gap = mos_text_width(font, sep) + 12;
    for (int i = 0; i < n; i++) {
        mos_snprintf(parts[i], sizeof(parts[i]), widths[i] == 4 ? "%04d" : "%02d", values[i]);
        w_total += mos_text_width(font, parts[i]) + (i ? gap : 0);
    }
    int x = (fb->width - w_total) / 2;
    for (int i = 0; i < n; i++) {
        if (i) {
            mos_text_draw(fb, x + 6, y, sep, pal->text_dim, font);
            x += gap;
        }
        const int w = mos_text_width(font, parts[i]);
        const int on = first_field + i == sh->edit_field;
        if (on) {
            mos_fb_round(fb, x - 6, y - 4, w + 12, font->height + 8, 8, pal->sel, 256);
            mos_fb_round_ring(fb, x - 6, y - 4, w + 12, font->height + 8, 8, 1, pal->sel_edge);
        }
        mos_text_draw(fb, x, y, parts[i], on ? pal->title : pal->text, font);
        x += w;
    }
}

static void draw_alarm_editor(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Báo thức", sh->alarm_on ? "Đang bật" : "Đang tắt");
    mos_icon_draw_l(fb, fb->width / 2 - MOS_ICON_SIZE_L / 2, 92, MOS_ICON_ALARM, pal->accent);
    const int v[2] = {sh->clock_edit.hour, sh->clock_edit.minute};
    const int w[2] = {2, 2};
    draw_fields(sh, fb, 140, v, w, 2, 0, ":", &mos_font_xl);
    mos_text_center(fb, fb->width / 2, 200, "◀ ▶ chọn · ▲ ▼ đổi · gõ số", pal->text_faint,
                    MOS_FONT_S);
    mos_text_center(fb, fb->width / 2, 218, "OK để lưu và bật báo thức", pal->text_faint,
                    MOS_FONT_S);
    mos_ui_softkeys(fb, sh->alarm_on ? "Tắt" : MOS_NULL, "Lưu", "Huỷ");
}

static void draw_time_editor(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Đặt giờ", MOS_NULL);
    mos_text_center(fb, fb->width / 2, 88, "Ngày", pal->text_faint, MOS_FONT_S);
    const int dv[3] = {sh->clock_edit.day, sh->clock_edit.month, sh->clock_edit.year};
    const int dw[3] = {2, 2, 4};
    draw_fields(sh, fb, 108, dv, dw, 3, 0, "/", &mos_font_m);
    mos_text_center(fb, fb->width / 2, 152, "Giờ", pal->text_faint, MOS_FONT_S);
    const int tv[2] = {sh->clock_edit.hour, sh->clock_edit.minute};
    const int tw[2] = {2, 2};
    draw_fields(sh, fb, 172, tv, tw, 2, 3, ":", &mos_font_xl);
    mos_text_center(fb, fb->width / 2, 232, "◀ ▶ chọn · ▲ ▼ đổi · gõ số", pal->text_faint,
                    MOS_FONT_S);
    mos_ui_softkeys(fb, MOS_NULL, "Lưu", "Huỷ");
}

static void draw_ring(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    const int cx = fb->width / 2;
    const u16 hot = MOS_RGB565(255, 176, 48);
    if (sh->ring_phase) {
        mos_fb_glow(fb, cx, 130, 110, hot, 110);
    }
    mos_ui_status_bar(fb);
    mos_fb_disc(fb, cx, 130, 44, sh->ring_phase ? hot : pal->panel, 256);
    mos_icon_draw_l(fb, cx - MOS_ICON_SIZE_L / 2, 130 - MOS_ICON_SIZE_L / 2, MOS_ICON_ALARM,
                    sh->ring_phase ? MOS_RGB565(90, 50, 0) : pal->accent);
    char t[16];
    mos_snprintf(t, sizeof(t), "%02d:%02d", sh->time_valid ? sh->hour : sh->alarm_hour,
                 sh->time_valid ? sh->minute : sh->alarm_minute);
    mos_text_center(fb, cx, 190, t, pal->title, MOS_FONT_XL);
    mos_text_center(fb, cx, 232, "Báo thức", pal->text, MOS_FONT_M);
    mos_ui_softkeys(fb, "Dừng", "Dừng", "Báo lại");
}

/* Field limits for the editors: alarm fields 0 hour, 1 minute; time fields
 * 0 day, 1 month, 2 year, 3 hour, 4 minute. */
static int *edit_slot(mos_shell *sh, int *lo, int *hi)
{
    mos_datetime *e = &sh->clock_edit;
    const int f = sh->clock_mode == 1 ? sh->edit_field + 3 : sh->edit_field;
    switch (f) {
    case 0:
        *lo = 1;
        *hi = mos_app_days_in_month(e->year, e->month);
        return &e->day;
    case 1:
        *lo = 1;
        *hi = 12;
        return &e->month;
    case 2:
        *lo = 1980;
        *hi = 2099;
        return &e->year;
    case 3:
        *lo = 0;
        *hi = 23;
        return &e->hour;
    default:
        *lo = 0;
        *hi = 59;
        return &e->minute;
    }
}

/* Keeps the day inside the month, but only once month and year are real:
 * while "02" or "2028" is being typed, the half-typed 0 or 2 says nothing. */
static void edit_fix_day(mos_shell *sh)
{
    const mos_datetime *e = &sh->clock_edit;
    if (e->month < 1 || e->month > 12 || e->year < 1980 || e->year > 2099) {
        return;
    }
    const int last = mos_app_days_in_month(sh->clock_edit.year, sh->clock_edit.month);
    if (sh->clock_edit.day > last) {
        sh->clock_edit.day = last;
    }
}

/* Keys shared by both editors. Returns 1 when the key was an edit. */
static int clock_edit_key(mos_shell *sh, int key)
{
    const int fields = sh->clock_mode == 1 ? 2 : 5;
    int lo;
    int hi;
    int *v = edit_slot(sh, &lo, &hi);
    if (key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT) {
        sh->edit_field = wrap(sh->edit_field + (key == MOS_KEY_RIGHT ? 1 : -1), fields);
        sh->clock_typed = 0;
        return 1;
    }
    if (key == MOS_KEY_UP || key == MOS_KEY_DOWN) {
        int n = *v + (key == MOS_KEY_UP ? 1 : -1);
        *v = n > hi ? lo : (n < lo ? hi : n);
        sh->clock_typed = 0;
        edit_fix_day(sh);
        return 1;
    }
    if (key >= MOS_KEY_0 && key <= MOS_KEY_9) {
        const int d = key - MOS_KEY_0;
        const int digits = hi >= 1000 ? 4 : 2;
        int n = sh->clock_typed == 0 ? d : *v * 10 + d;
        if (digits == 4 && sh->clock_typed > 0 && sh->clock_typed < 4) {
            n = (*v % 1000) * 10 + d;
        }
        *v = n;
        sh->clock_typed++;
        if (sh->clock_typed >= digits) {
            *v = *v > hi ? hi : (*v < lo ? lo : *v);
            sh->clock_typed = 0;
            if (sh->edit_field + 1 < fields) {
                sh->edit_field++;
            }
        }
        edit_fix_day(sh);
        return 1;
    }
    return 0;
}

/* Values typed but not finished (a single digit, a short year) are brought
 * into range before saving. */
static void edit_settle(mos_shell *sh)
{
    mos_datetime *e = &sh->clock_edit;
    e->year = e->year < 1980 ? 1980 : (e->year > 2099 ? 2099 : e->year);
    e->month = e->month < 1 ? 1 : (e->month > 12 ? 12 : e->month);
    e->hour = e->hour > 23 ? 23 : (e->hour < 0 ? 0 : e->hour);
    e->minute = e->minute > 59 ? 59 : (e->minute < 0 ? 0 : e->minute);
    if (e->day < 1) {
        e->day = 1;
    }
    edit_fix_day(sh);
    sh->clock_typed = 0;
}

/* ------------------------------------------------------------- remembered -- */

/* Alarm and Snake record to the card, when they differ from what was offered
 * last (force: also when that was refused). */
static void state_commit(mos_shell *sh, int force)
{
    const mos_state now = {sh->alarm_on, sh->alarm_hour, sh->alarm_minute, sh->snake.best,
                           mos_audio_level()};
    if (!force && now.alarm_on == sh->stored.alarm_on &&
        now.alarm_hour == sh->stored.alarm_hour && now.alarm_minute == sh->stored.alarm_minute &&
        now.snake_best == sh->stored.snake_best && now.volume == sh->stored.volume) {
        return;
    }
    sh->stored = now;
    sh->state_unsaved = !mos_state_save(&now);
}

/* A card came or changed. An alarm set while no card could keep it wins over
 * the card's; the better Snake record always stays. */
static void state_sync(mos_shell *sh)
{
    mos_state card;
    card.volume = mos_audio_level();    /* kept when the card's file has none */
    if (!mos_sd_present()) {
        return;
    }
    if (!mos_state_load(&card)) {
        if (sh->state_unsaved) {
            state_commit(sh, 1);
        }
        return;
    }
    if (card.snake_best > sh->snake.best) {
        sh->snake.best = card.snake_best;
    }
    if (!sh->state_unsaved) {
        if (card.alarm_on != sh->alarm_on || card.alarm_hour != sh->alarm_hour ||
            card.alarm_minute != sh->alarm_minute) {
            sh->alarm_on = card.alarm_on;
            sh->alarm_hour = card.alarm_hour;
            sh->alarm_minute = card.alarm_minute;
            sh->alarm_last = -1;
            sh->snooze_at = -1;
        }
        mos_audio_set_level(card.volume);
        sh->stored = card;
    }
    state_commit(sh, sh->state_unsaved);
}

/* Settings to the platform's store, when they changed. */
static void cfg_commit(mos_shell *sh)
{
    u8 blob[MOS_SET_BLOB_LEN];
    mos_settings_encode(&sh->cfg, blob, (int)sizeof(blob));
    if (!sh->cfg_unsaved && mos_memcmp(blob, sh->cfg_stored, sizeof(blob)) == 0) {
        return;
    }
    mos_memcpy(sh->cfg_stored, blob, sizeof(blob));
    sh->cfg_unsaved = !mos_settings_save(&sh->cfg);
}

void mos_shell_store_changed(mos_shell *sh)
{
    mos_settings loaded;
    if (sh == MOS_NULL || !mos_settings_persistent()) {
        return;
    }
    if (sh->cfg_unsaved) {
        cfg_commit(sh);
    } else if (sh->screen != MOS_SCREEN_SETTINGS && mos_settings_load(&loaded)) {
        sh->cfg = loaded;
        mos_settings_encode(&sh->cfg, sh->cfg_stored, (int)sizeof(sh->cfg_stored));
    }
}

static void clock_key(mos_shell *sh, int key)
{
    if (sh->clock_mode == 0) {
        if (key == MOS_KEY_SOFT_LEFT) {
            sh->clock_mode = 1;
            sh->edit_field = 0;
            sh->clock_typed = 0;
            sh->clock_edit.hour = sh->alarm_hour;
            sh->clock_edit.minute = sh->alarm_minute;
        } else if (key == MOS_KEY_OK && can_set_time()) {
            sh->clock_mode = 2;
            sh->edit_field = 3;
            sh->clock_typed = 0;
            if (sh->time_valid) {
                const mos_datetime t = {sh->year, sh->month, sh->day, sh->hour, sh->minute, 0};
                sh->clock_edit = t;
            } else {
                const mos_datetime t = {2027, 1, 1, 12, 0, 0};
                sh->clock_edit = t;
            }
            if (!mos_datetime_valid(&sh->clock_edit)) {
                const mos_datetime t = {2027, 1, 1, 12, 0, 0};
                sh->clock_edit = t;
            }
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT || key == MOS_KEY_OK) {
            sh->screen = MOS_SCREEN_APPS;
        }
        return;
    }
    if (clock_edit_key(sh, key)) {
        return;
    }
    if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
        sh->clock_mode = 0;             /* cancel */
        return;
    }
    if (sh->clock_mode == 1) {
        if (key == MOS_KEY_OK) {
            edit_settle(sh);
            sh->alarm_hour = sh->clock_edit.hour;
            sh->alarm_minute = sh->clock_edit.minute;
            sh->alarm_on = 1;
            sh->alarm_last = -1;
            sh->snooze_at = -1;
            sh->clock_mode = 0;
            state_commit(sh, 0);
            toast(sh, sh->state_unsaved ? "Đã bật, tắt máy sẽ mất (không lưu được vào thẻ)"
                                        : "Đã bật báo thức");
        } else if (key == MOS_KEY_SOFT_LEFT && sh->alarm_on) {
            sh->alarm_on = 0;
            sh->snooze_at = -1;
            sh->clock_mode = 0;
            state_commit(sh, 0);
            toast(sh, "Đã tắt báo thức");
        }
        return;
    }
    if (key == MOS_KEY_OK) {
        edit_settle(sh);
        mos_datetime t = sh->clock_edit;
        t.second = 0;
        if (mos_plat->time_set(&t) == 0) {
            mos_shell_set_time(sh, t.year, t.month, t.day, t.hour, t.minute, 0);
            sh->alarm_last = mos_datetime_minutes(&t);  /* no ring for the minute just set */
            sh->clock_mode = 0;
            toast(sh, "Đã đặt giờ");
        } else {
            toast(sh, "Không đặt được giờ");
        }
    }
}

static void ring_key(mos_shell *sh, int key)
{
    if (key == MOS_KEY_SOFT_RIGHT) {
        ring_stop(sh, 1);
        toast(sh, "Báo lại sau 5 phút");
    } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT || key == MOS_KEY_BACK ||
               key == MOS_KEY_POWER || key == MOS_KEY_POWER_LONG) {
        ring_stop(sh, 0);
    }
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

/* ------------------------------------------------- memory card: files -- */

/* The File manager lists the card's files, without the OS's own hidden ones
 * (names starting with '.'). `k` counts visible files only. */
static int files_visible_count(void)
{
    const int n = mos_sd_count();
    char name[MOS_SD_NAME_LEN];
    int visible = 0;
    for (int i = 0; i < n; i++) {
        if (mos_sd_entry(i, name, sizeof(name), MOS_NULL) && name[0] != '.' && name[0] != '\0') {
            visible++;
        }
    }
    return visible;
}

static int files_visible(int k, char *name, int cap, u32 *size)
{
    const int n = mos_sd_count();
    for (int i = 0; i < n; i++) {
        if (mos_sd_entry(i, name, cap, size) && name[0] != '.' && name[0] != '\0') {
            if (k-- == 0) {
                return 1;
            }
        }
    }
    name[0] = '\0';
    return 0;
}

/* Rows of the file list: 40 px each between the title band and the soft keys. */
#define FILES_ROW_H 40
#define FILES_ROWS 5

static void size_text(u32 bytes, char *out, int cap)
{
    if (bytes < 1024u) {
        mos_snprintf(out, (size_t)cap, "%u B", (unsigned)bytes);
    } else if (bytes < 1024u * 1024u) {
        mos_snprintf(out, (size_t)cap, "%u KB", (unsigned)((bytes + 1023u) / 1024u));
    } else {
        const u32 tenths = (bytes / 1024u * 10u + 512u) / 1024u;
        mos_snprintf(out, (size_t)cap, "%u.%u MB", (unsigned)(tenths / 10u), (unsigned)(tenths % 10u));
    }
}

static void draw_files(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int total = files_visible_count();
    char note[24];
    mos_snprintf(note, sizeof(note), "%d tệp", total);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Quản lý tệp", note);

    const int y0 = MOS_UI_HEADER_H + 4;
    if (total == 0) {
        mos_icon_draw_l(fb, fb->width / 2 - MOS_ICON_SIZE_L / 2, 120, MOS_ICON_FOLDER, pal->text_faint);
        mos_text_center(fb, fb->width / 2, 176, "Thẻ nhớ trống", pal->text, MOS_FONT_M);
        mos_text_center(fb, fb->width / 2, 200, "Chép game .vxp hoặc nhạc vào thẻ", pal->text_faint,
                        MOS_FONT_S);
        mos_ui_softkeys(fb, MOS_NULL, MOS_NULL, "Quay lại");
        return;
    }
    for (int r = 0; r < FILES_ROWS; r++) {
        const int k = sh->files_top + r;
        char name[MOS_SD_NAME_LEN];
        u32 size = 0;
        if (k >= total || !files_visible(k, name, sizeof(name), &size)) {
            break;
        }
        const int y = y0 + r * FILES_ROW_H;
        const int vxp = mos_sd_is_vxp(name), music = mos_player_can_play(name);
        if (k == sh->files_sel) {
            mos_ui_row_focus(fb, 6, y, fb->width - 12, FILES_ROW_H - 4);
        }
        mos_ui_tile(fb, 12, y + 4, 28,
                    vxp ? MOS_ICON_GAMES : (music ? MOS_ICON_MUSIC : MOS_ICON_FILE), MOS_NULL,
                    vxp ? MOS_COL_APP0 : (music ? MOS_COL_APP7 : MOS_COL_APP9));
        char sz[16];
        size_text(size, sz, sizeof(sz));
        const int sz_w = mos_text_width(MOS_FONT_S, sz);
        char fitted[MOS_SD_NAME_LEN + 4];
        mos_text_fit(MOS_FONT_M, name, fb->width - 50 - sz_w - 16, fitted, sizeof(fitted));
        mos_text_draw(fb, 48, y + (FILES_ROW_H - 4 - mos_font_m.height) / 2, fitted, pal->text,
                      MOS_FONT_M);
        mos_text_right(fb, fb->width - 14, y + (FILES_ROW_H - 4 - mos_font_s.height) / 2, sz,
                       pal->text_faint, MOS_FONT_S);
    }
    if (sh->files_mode == MOS_FILES_LIST) {   /* a layer draws its own keys */
        mos_ui_softkeys(fb, "Tuỳ chọn", "Mở", "Quay lại");
    }
}

/* ------------------------------------------------- game shortcuts (card) -- */

void mos_shell_game_label(const char *file, char *out, int cap)
{
    if (out == MOS_NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (file == MOS_NULL) {
        return;
    }
    int end = (int)mos_strlen(file);
    for (int i = end - 1; i >= 0; i--) {   /* drop the extension */
        if (file[i] == '.') {
            if (i > 0) {
                end = i;
            }
            break;
        }
    }
    int len = 0;
    int i = 0;
    while (i < end) {
        while (i < end && (file[i] == '_' || file[i] == '-' || file[i] == ' ')) {
            i++;
        }
        const int start = i;
        while (i < end && file[i] != '_' && file[i] != '-' && file[i] != ' ') {
            i++;
        }
        if (i == start) {
            break;
        }
        /* A screen-size word ("240x320") says nothing about the game. */
        int digits_a = 0, digits_b = 0, x = 0, other = 0;
        for (int j = start; j < i; j++) {
            const char c = file[j];
            if (c >= '0' && c <= '9') {
                if (x) {
                    digits_b++;
                } else {
                    digits_a++;
                }
            } else if ((c == 'x' || c == 'X') && !x) {
                x = 1;
            } else {
                other = 1;
            }
        }
        if (!other && x && digits_a > 0 && digits_b > 0) {
            continue;
        }
        if (len > 0 && len < cap - 1) {
            out[len++] = ' ';
        }
        for (int j = start; j < i && len < cap - 1; j++) {
            out[len++] = file[j];
        }
        out[len] = '\0';
    }
    if (len == 0) {
        mos_strlcpy(out, file, (size_t)cap);
    }
}

/* Games = the image's entries, then one per shortcut. The selection is kept
 * when it is still in range, so adding a shortcut does not move the focus. */
static void rebuild_games(mos_shell *sh)
{
    const int sel = sh->games.selected;
    const int top = sh->games.top;
    mos_ui_set_games(&sh->games, sh->img);
    sh->image_games = sh->games.count;
    sh->snake_index = mos_ui_add_name(&sh->games, MOS_SHELL_SNAKE_NAME);
    sh->games_base = sh->games.count;
    for (int i = 0; i < sh->shortcuts; i++) {
        if (mos_ui_add_name(&sh->games, sh->shortcut_label[i]) < 0) {
            break;
        }
    }
    if (sel < sh->games.count) {
        sh->games.selected = sel;
        sh->games.top = top;
    }
}

/* MOS_SD_SHORTCUTS holds one "file<TAB>label" line per shortcut. */
static u8 g_shortcut_text[MOS_SHELL_SHORTCUTS * (MOS_SD_NAME_LEN + MOS_IMAGE_NAME_LEN + 2)];

static void shortcuts_load(mos_shell *sh)
{
    sh->shortcuts = 0;
    u32 size = 0;
    if (!mos_sd_present() || !mos_sd_find(MOS_SD_SHORTCUTS, &size)) {
        return;
    }
    if (size > sizeof(g_shortcut_text) - 1) {
        size = sizeof(g_shortcut_text) - 1;
    }
    const int got = mos_sd_read(MOS_SD_SHORTCUTS, 0, g_shortcut_text, size);
    if (got <= 0) {
        return;
    }
    g_shortcut_text[got] = 0;
    const char *p = (const char *)g_shortcut_text;
    while (*p != '\0' && sh->shortcuts < MOS_SHELL_SHORTCUTS) {
        char file[MOS_SD_NAME_LEN];
        char label[MOS_IMAGE_NAME_LEN];
        int n = 0;
        while (*p != '\0' && *p != '\t' && *p != '\n' && *p != '\r') {
            if (n < (int)sizeof(file) - 1) {
                file[n++] = *p;
            }
            p++;
        }
        file[n] = '\0';
        n = 0;
        if (*p == '\t') {
            p++;
            while (*p != '\0' && *p != '\n' && *p != '\r') {
                if (n < (int)sizeof(label) - 1) {
                    label[n++] = *p;
                }
                p++;
            }
        }
        label[n] = '\0';
        while (*p == '\n' || *p == '\r') {
            p++;
        }
        /* Only games still on the card: a deleted file loses its shortcut. */
        if (file[0] == '\0' || !mos_sd_is_vxp(file) || !mos_sd_find(file, MOS_NULL)) {
            continue;
        }
        if (label[0] == '\0') {
            mos_shell_game_label(file, label, sizeof(label));
        }
        mos_strlcpy(sh->shortcut_file[sh->shortcuts], file, MOS_SD_NAME_LEN);
        mos_strlcpy(sh->shortcut_label[sh->shortcuts], label, MOS_IMAGE_NAME_LEN);
        sh->shortcuts++;
    }
}

static void shortcuts_save(const mos_shell *sh)
{
    u32 len = 0;
    for (int i = 0; i < sh->shortcuts; i++) {
        const char *parts[3] = {sh->shortcut_file[i], "\t", sh->shortcut_label[i]};
        for (int k = 0; k < 3; k++) {
            for (const char *c = parts[k]; *c != '\0' && len < sizeof(g_shortcut_text) - 1; c++) {
                g_shortcut_text[len++] = (u8)*c;
            }
        }
        if (len < sizeof(g_shortcut_text)) {
            g_shortcut_text[len++] = '\n';
        }
    }
    (void)mos_sd_write(MOS_SD_SHORTCUTS, g_shortcut_text, len); /* read-only card: kept in RAM */
}

/* Adds (or renames) the shortcut for a card file. */
static void shortcut_add(mos_shell *sh, const char *file, const char *label)
{
    int i = 0;
    while (i < sh->shortcuts && mos_strcmp(sh->shortcut_file[i], file) != 0) {
        i++;
    }
    if (i == sh->shortcuts) {
        if (sh->shortcuts >= MOS_SHELL_SHORTCUTS) {
            return;
        }
        sh->shortcuts++;
        mos_strlcpy(sh->shortcut_file[i], file, MOS_SD_NAME_LEN);
    }
    mos_strlcpy(sh->shortcut_label[i], label, MOS_IMAGE_NAME_LEN);
    shortcuts_save(sh);
    rebuild_games(sh);
}

void mos_shell_sd_changed(mos_shell *sh)
{
    if (sh == MOS_NULL) {
        return;
    }
    state_sync(sh);
    shortcuts_load(sh);
    rebuild_games(sh);
    const int napps = mos_shell_app_count();
    if (sh->app >= napps) {
        sh->app = napps - 1;
    }
    if (!mos_sd_present()) {
        if (sh->screen == MOS_SCREEN_FILES || sh->screen == MOS_SCREEN_PLAYER) {
            sh->screen = MOS_SCREEN_APPS;
        }
        sh->files_mode = MOS_FILES_LIST;
        /* With no File manager the menu shows Settings where it stood. */
        if (sh->screen == MOS_SCREEN_APPS) {
            ensure_app_visible(sh);
        }
    }
    const int total = files_visible_count();
    if (sh->files_sel >= total) {
        sh->files_sel = total > 0 ? total - 1 : 0;
    }
    if (sh->files_top > sh->files_sel) {
        sh->files_top = sh->files_sel;
    }
}

/* ------------------------------------------------------- game launching -- */

static void toast(mos_shell *sh, const char *text)
{
    sh->toast = text;
    sh->toast_until = now_ms() + 2000u;
}

void mos_shell_toast(mos_shell *sh, const char *text)
{
    if (sh != MOS_NULL) {
        toast(sh, text);
    }
}

int mos_shell_toast_active(const mos_shell *sh)
{
    return sh != MOS_NULL && sh->toast != MOS_NULL && (s32)(now_ms() - sh->toast_until) < 0;
}

int mos_shell_open_vxp(mos_shell *sh, const char *file)
{
    if (sh == MOS_NULL || file == MOS_NULL || !mos_sd_present() || !mos_sd_find(file, MOS_NULL)) {
        return 0;
    }
    sh->launch_from = sh->screen == MOS_SCREEN_GAMES ? MOS_SCREEN_GAMES : MOS_SCREEN_FILES;
    sh->launch_state = 1;
    sh->launch_percent = 0;
    sh->launch_start_ms = now_ms();
    sh->launch_error[0] = '\0';
    mos_strlcpy(sh->launch_file, file, sizeof(sh->launch_file));
    sh->launch_label[0] = '\0';
    for (int i = 0; i < sh->shortcuts; i++) {
        if (mos_strcmp(sh->shortcut_file[i], file) == 0) {
            mos_strlcpy(sh->launch_label, sh->shortcut_label[i], sizeof(sh->launch_label));
        }
    }
    if (sh->launch_label[0] == '\0') {
        mos_shell_game_label(file, sh->launch_label, sizeof(sh->launch_label));
    }
    sh->screen = MOS_SCREEN_LOADING;
    return 1;
}

int mos_shell_launch_pending(const mos_shell *sh, char *name, int cap)
{
    if (sh == MOS_NULL || sh->launch_state != 1) {
        return 0;
    }
    if (name != MOS_NULL && cap > 0) {
        mos_strlcpy(name, sh->launch_file, (size_t)cap);
    }
    return 1;
}

void mos_shell_launch_progress(mos_shell *sh, int percent)
{
    if (sh == MOS_NULL || sh->launch_state != 1) {
        return;
    }
    sh->launch_percent = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
}

int mos_shell_launch_ready(const mos_shell *sh)
{
    return sh != MOS_NULL && sh->launch_state == 1 && sh->launch_percent >= 100 &&
           now_ms() - sh->launch_start_ms >= MOS_SHELL_LOADING_MIN_MS;
}

void mos_shell_launch_result(mos_shell *sh, int ok, const char *label_or_reason)
{
    if (sh == MOS_NULL || sh->launch_state != 1) {
        return;
    }
    if (ok) {
        if (label_or_reason != MOS_NULL && label_or_reason[0] != '\0') {
            mos_strlcpy(sh->launch_label, label_or_reason, sizeof(sh->launch_label));
        }
        sh->launch_state = 2;
        shortcut_add(sh, sh->launch_file, sh->launch_label);
    } else {
        sh->launch_state = 3;
        mos_strlcpy(sh->launch_error,
                    label_or_reason != MOS_NULL && label_or_reason[0] != '\0' ? label_or_reason
                                                                              : "Lỗi không rõ",
                    sizeof(sh->launch_error));
    }
}

void mos_shell_game_ended(mos_shell *sh)
{
    if (sh == MOS_NULL || sh->launch_state == 0) {
        return;
    }
    sh->launch_state = 0;
    sh->screen = sh->launch_from;
    if (sh->screen == MOS_SCREEN_GAMES) {
        /* Focus the game that just ran. */
        for (int i = 0; i < sh->shortcuts; i++) {
            if (mos_strcmp(sh->shortcut_file[i], sh->launch_file) == 0 &&
                sh->games_base + i < sh->games.count) {
                sh->games.selected = sh->games_base + i;
            }
        }
    }
    if (sh->ringing) {
        /* An alarm began during the game and could only vibrate: now it gets
         * its screen, so that a key can stop it. */
        sh->ring_from = sh->screen;
        sh->screen = MOS_SCREEN_RING;
        sh->anim_phase = 0;
    }
}

static void draw_loading(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int cx = fb->width / 2;
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    char label[MOS_IMAGE_NAME_LEN + 4];
    mos_text_fit(MOS_FONT_L, sh->launch_label, fb->width - 24, label, sizeof(label));

    if (sh->launch_state == 3) {
        mos_ui_header(fb, "Không mở được", MOS_NULL);
        mos_ui_tile(fb, cx - 34, 92, 68, -1, sh->launch_label, MOS_COL_APP4);
        mos_text_center(fb, cx, 176, label, pal->title, MOS_FONT_L);
        char why[72];
        mos_text_fit(MOS_FONT_S, sh->launch_error, fb->width - 24, why, sizeof(why));
        mos_text_center(fb, cx, 208, why, pal->text_dim, MOS_FONT_S);
        mos_ui_softkeys(fb, MOS_NULL, "OK", "Quay lại");
        return;
    }

    mos_ui_header(fb, "Đang tải", MOS_NULL);
    mos_ui_tile(fb, cx - 34, 92, 68, -1, sh->launch_label, MOS_COL_APP0);
    mos_text_center(fb, cx, 176, label, pal->title, MOS_FONT_L);

    /* The bar follows the bytes read; the dots move on their own so a slow
     * card still looks alive. */
    const int bar_w = 160;
    const int bar_x = cx - bar_w / 2;
    mos_fb_round(fb, bar_x, 220, bar_w, 6, 3, pal->panel_edge, 256);
    const int filled = bar_w * sh->launch_percent / 100;
    if (filled > 0) {
        mos_fb_round(fb, bar_x, 220, filled < 6 ? 6 : filled, 6, 3, pal->accent, 256);
    }
    char pct[16];
    mos_snprintf(pct, sizeof(pct), "%d%%", sh->launch_percent);
    mos_text_center(fb, cx, 234, pct, pal->text_dim, MOS_FONT_S);
    const int phase = (int)((now_ms() - sh->launch_start_ms) / 250u) % 4;
    for (int i = 0; i < 3; i++) {
        mos_fb_disc(fb, cx - 12 + i * 12, 206, 3, i < phase ? pal->accent : pal->panel_edge, 256);
    }
    mos_ui_softkeys(fb, MOS_NULL, MOS_NULL, "Huỷ");
}

static void draw_toast(const mos_shell *sh, const mos_fb *fb)
{
    if (sh->toast == MOS_NULL || (s32)(now_ms() - sh->toast_until) >= 0) {
        return;
    }
    const mos_palette *pal = pal_of(sh);
    const int w = mos_text_width(MOS_FONT_S, sh->toast) + 24;
    const int x = (fb->width - w) / 2;
    const int y = fb->height - MOS_UI_FOOTER_H - 34;
    mos_fb_round(fb, x, y, w, 26, 13, pal->panel_edge, 240);
    mos_text_center(fb, fb->width / 2, y + (26 - mos_font_s.height) / 2, sh->toast, pal->title,
                    MOS_FONT_S);
}

/* --------------------------------------------- File manager: options -- */

static const char *const k_file_actions[MOS_SHELL_FILE_ACTIONS] = {"Mở", "Đổi tên",
                                                                   "Đổi định dạng", "Xoá"};
static const int k_file_action_icons[MOS_SHELL_FILE_ACTIONS] = {MOS_ICON_PLAY, MOS_ICON_EDIT,
                                                                MOS_ICON_FORMAT, MOS_ICON_TRASH};
/* Extensions "Đổi định dạng" offers; the row after them is "Khác..." (type one). */
static const char *const k_file_types[MOS_SHELL_FILE_TYPES] = {"vxp", "txt", "jar", "mid",
                                                               "mp3", "png", "jpg"};

/* Multi-tap letters per number key; the digit comes last, as on Nokia phones. */
static const char *const k_tap_letters[10] = {" 0",   ".-_1", "abc2", "def3", "ghi4",
                                              "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"};

/* Index of the extension dot ("game.vxp" -> 4), or the length when there is
 * none. A leading dot is not an extension. */
static int ext_dot(const char *name)
{
    const int n = (int)mos_strlen(name);
    for (int i = n - 1; i > 0; i--) {
        if (name[i] == '.') {
            return i;
        }
    }
    return n;
}

static int files_find_visible(const char *name)
{
    const int total = files_visible_count();
    char got[MOS_SD_NAME_LEN];
    for (int k = 0; k < total; k++) {
        if (files_visible(k, got, sizeof(got), MOS_NULL) && mos_strcmp(got, name) == 0) {
            return k;
        }
    }
    return -1;
}

static void files_focus(mos_shell *sh, int k)
{
    const int total = files_visible_count();
    if (k < 0) {
        k = 0;
    }
    if (k >= total) {
        k = total > 0 ? total - 1 : 0;
    }
    sh->files_sel = k;
    if (sh->files_top > k) {
        sh->files_top = k;
    } else if (k >= sh->files_top + FILES_ROWS) {
        sh->files_top = k - FILES_ROWS + 1;
    }
    if (sh->files_top < 0) {
        sh->files_top = 0;
    }
}

/* A card file was renamed (to != NULL) or deleted: its shortcut follows it,
 * and is dropped when it is no longer a .vxp. */
static void shortcut_file_changed(mos_shell *sh, const char *from, const char *to)
{
    for (int i = 0; i < sh->shortcuts; i++) {
        if (mos_strcmp(sh->shortcut_file[i], from) != 0) {
            continue;
        }
        if (to != MOS_NULL && mos_sd_is_vxp(to)) {
            mos_strlcpy(sh->shortcut_file[i], to, MOS_SD_NAME_LEN);
        } else {
            for (int j = i; j + 1 < sh->shortcuts; j++) {
                mos_strlcpy(sh->shortcut_file[j], sh->shortcut_file[j + 1], MOS_SD_NAME_LEN);
                mos_strlcpy(sh->shortcut_label[j], sh->shortcut_label[j + 1], MOS_IMAGE_NAME_LEN);
            }
            sh->shortcuts--;
        }
        shortcuts_save(sh);
        rebuild_games(sh);
        return;
    }
}

static void edit_start(mos_shell *sh, const char *text, int ext)
{
    mos_strlcpy(sh->edit, text, sizeof(sh->edit));
    sh->edit_len = (int)mos_strlen(sh->edit);
    sh->edit_key = -1;
    sh->edit_case = 0;
    sh->edit_ext = ext;
    sh->files_mode = MOS_FILES_EDIT;
}

/* Renames files_target to `to`, with the notes the user sees. */
static void files_rename_to(mos_shell *sh, const char *to)
{
    if (!mos_sd_name_ok(to)) {
        toast(sh, "Tên không hợp lệ");
        return;
    }
    if (mos_strcmp(to, sh->files_target) == 0) {
        sh->files_mode = MOS_FILES_LIST;    /* nothing changed */
        return;
    }
    if (mos_sd_find(to, MOS_NULL)) {
        toast(sh, "Tên này đã có trên thẻ");
        return;
    }
    if (mos_sd_rename(sh->files_target, to) != 0) {
        toast(sh, "Không đổi được tên");
        return;
    }
    shortcut_file_changed(sh, sh->files_target, to);
    mos_strlcpy(sh->files_target, to, sizeof(sh->files_target));
    sh->files_mode = MOS_FILES_LIST;
    files_focus(sh, files_find_visible(to));
    toast(sh, "Đã đổi tên");
}

/* The name the editor would save: base + the kept extension, or the kept
 * base + "." + the typed extension. */
static void edit_result(const mos_shell *sh, char *out, int cap)
{
    const int dot = ext_dot(sh->files_target);
    out[0] = '\0';
    if (sh->edit_ext) {
        if (dot >= cap) {
            return;
        }
        mos_memcpy(out, sh->files_target, (size_t)dot);
        out[dot] = '\0';
        if (sh->edit_len > 0) {
            mos_strlcat(out, ".", (size_t)cap);
            mos_strlcat(out, sh->edit, (size_t)cap);
        }
    } else {
        mos_strlcpy(out, sh->edit, (size_t)cap);
        mos_strlcat(out, sh->files_target + dot, (size_t)cap);
    }
}

static void edit_key(mos_shell *sh, int key)
{
    const u32 now = now_ms();
    if (key == MOS_KEY_OK) {
        char to[MOS_SD_NAME_LEN + 8];
        if (sh->edit_len == 0 && !sh->edit_ext) {
            toast(sh, "Tên không được để trống");
            return;
        }
        edit_result(sh, to, sizeof(to));
        if (mos_strlen(to) >= MOS_SD_NAME_LEN) {
            toast(sh, "Tên quá dài");
            return;
        }
        files_rename_to(sh, to);
        return;
    }
    if (key == MOS_KEY_SOFT_RIGHT || (key == MOS_KEY_BACK && sh->edit_len == 0)) {
        sh->files_mode = sh->edit_ext ? MOS_FILES_TYPES : MOS_FILES_LIST;
        return;
    }
    if (key == MOS_KEY_STAR || key == MOS_KEY_SOFT_LEFT || key == MOS_KEY_BACK ||
        key == MOS_KEY_LEFT) {
        if (sh->edit_len > 0) {
            /* Remove one whole UTF-8 character (a kept name may have some). */
            do {
                sh->edit_len--;
            } while (sh->edit_len > 0 && ((u8)sh->edit[sh->edit_len] & 0xC0u) == 0x80u);
            sh->edit[sh->edit_len] = '\0';
        }
        sh->edit_key = -1;
        return;
    }
    if (key == MOS_KEY_HASH) {
        sh->edit_case = (sh->edit_case + 1) % 3;
        sh->edit_key = -1;
        return;
    }
    if (key == MOS_KEY_RIGHT) {
        sh->edit_key = -1;                  /* close the letter: next tap adds one */
        return;
    }
    if (key < MOS_KEY_0 || key > MOS_KEY_9) {
        return;
    }
    const int digit = key - MOS_KEY_0;
    const char *group = k_tap_letters[digit];
    const int n = (int)mos_strlen(group);
    const int limit = (int)sizeof(sh->edit) - 1 - (sh->edit_ext ? 0 : (int)mos_strlen(sh->files_target + ext_dot(sh->files_target)));
    if (sh->edit_case == 2) {
        if (sh->edit_len < limit) {
            sh->edit[sh->edit_len++] = (char)('0' + digit);
            sh->edit[sh->edit_len] = '\0';
        }
        sh->edit_key = -1;
        return;
    }
    char c;
    if (sh->edit_key == digit && sh->edit_len > 0 && now - sh->edit_ms < MOS_SHELL_TAP_MS) {
        /* Same key again in time: next letter of the group, in place. */
        char last = sh->edit[sh->edit_len - 1];
        if (last >= 'A' && last <= 'Z') {
            last = (char)(last - 'A' + 'a');
        }
        int i = 0;
        while (i < n && group[i] != last) {
            i++;
        }
        c = group[(i + 1) % n];
        sh->edit_len--;
    } else {
        if (sh->edit_len >= limit) {
            return;
        }
        c = group[0];
    }
    if (sh->edit_case == 1 && c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    sh->edit[sh->edit_len++] = c;
    sh->edit[sh->edit_len] = '\0';
    sh->edit_key = digit;
    sh->edit_ms = now;
}

/* Mở: a game starts, music plays. */
static void open_file(mos_shell *sh, const char *name)
{
    if (mos_player_can_play(name)) {
        if (!mos_audio_output()) {
            toast(sh, "Chưa phát được âm thanh ở đây");
        } else if (!mos_player_open(&sh->player, name, now_ms())) {
            toast(sh, "Tệp này không phát được");
        } else {
            sh->player_vol_ms = 0;
            sh->screen = MOS_SCREEN_PLAYER;
        }
    } else if (!mos_sd_is_vxp(name)) {
        toast(sh, "Chỉ mở được game .vxp và nhạc");
    } else if (!mos_shell_open_vxp(sh, name)) {
        toast(sh, "Không đọc được thẻ nhớ");
    }
}

static void files_action(mos_shell *sh, int action)
{
    switch (action) {
    case 0:
        sh->files_mode = MOS_FILES_LIST;
        open_file(sh, sh->files_target);
        return;
    case 1: {
        if (!mos_sd_can_rename()) {
            sh->files_mode = MOS_FILES_LIST;
            toast(sh, "Thẻ nhớ chỉ đọc");
            return;
        }
        char base[MOS_SD_NAME_LEN];
        mos_strlcpy(base, sh->files_target, sizeof(base));
        base[ext_dot(base)] = '\0';
        edit_start(sh, base, 0);
        return;
    }
    case 2: {
        if (!mos_sd_can_rename()) {
            sh->files_mode = MOS_FILES_LIST;
            toast(sh, "Thẻ nhớ chỉ đọc");
            return;
        }
        /* Focus the file's current type, or "Khác..." for any other. */
        const char *ext = sh->files_target + ext_dot(sh->files_target);
        sh->files_menu = MOS_SHELL_FILE_TYPES;
        for (int i = 0; i < MOS_SHELL_FILE_TYPES; i++) {
            if (ext[0] == '.') {
                const char *a = ext + 1;
                const char *b = k_file_types[i];
                while (*a != '\0' && *b != '\0' && (*a | 0x20) == *b) {
                    a++;
                    b++;
                }
                if (*a == '\0' && *b == '\0') {
                    sh->files_menu = i;
                }
            }
        }
        sh->files_mode = MOS_FILES_TYPES;
        return;
    }
    default:
        if (!mos_sd_can_remove()) {
            sh->files_mode = MOS_FILES_LIST;
            toast(sh, "Thẻ nhớ chỉ đọc");
            return;
        }
        sh->files_yes = 0;                  /* "Không" focused: Delete needs a move */
        sh->files_mode = MOS_FILES_CONFIRM;
        return;
    }
}

/* Keys while a layer is over the file list. */
static void files_layer_key(mos_shell *sh, int key)
{
    switch (sh->files_mode) {
    case MOS_FILES_MENU:
        if (key == MOS_KEY_UP) {
            sh->files_menu = wrap(sh->files_menu - 1, MOS_SHELL_FILE_ACTIONS);
        } else if (key == MOS_KEY_DOWN) {
            sh->files_menu = wrap(sh->files_menu + 1, MOS_SHELL_FILE_ACTIONS);
        } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT) {
            files_action(sh, sh->files_menu);
        } else if (key >= MOS_KEY_1 && key < MOS_KEY_1 + MOS_SHELL_FILE_ACTIONS) {
            files_action(sh, key - MOS_KEY_1);
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->files_mode = MOS_FILES_LIST;
        }
        return;
    case MOS_FILES_CONFIRM:
        if (key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT || key == MOS_KEY_UP ||
            key == MOS_KEY_DOWN) {
            sh->files_yes = !sh->files_yes;
        } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT) {
            sh->files_mode = MOS_FILES_LIST;
            if (sh->files_yes) {
                if (mos_sd_remove(sh->files_target) == 0) {
                    shortcut_file_changed(sh, sh->files_target, MOS_NULL);
                    files_focus(sh, sh->files_sel);
                    toast(sh, "Đã xoá");
                } else {
                    toast(sh, "Không xoá được");
                }
            }
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->files_mode = MOS_FILES_LIST;
        }
        return;
    case MOS_FILES_TYPES:
        if (key == MOS_KEY_UP) {
            sh->files_menu = wrap(sh->files_menu - 1, MOS_SHELL_FILE_TYPES + 1);
        } else if (key == MOS_KEY_DOWN) {
            sh->files_menu = wrap(sh->files_menu + 1, MOS_SHELL_FILE_TYPES + 1);
        } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT) {
            if (sh->files_menu == MOS_SHELL_FILE_TYPES) {
                const int dot = ext_dot(sh->files_target);
                edit_start(sh, sh->files_target[dot] == '.' ? sh->files_target + dot + 1 : "", 1);
                return;
            }
            char to[MOS_SD_NAME_LEN + 8];
            const int dot = ext_dot(sh->files_target);
            mos_memcpy(to, sh->files_target, (size_t)dot);
            to[dot] = '\0';
            mos_strlcat(to, ".", sizeof(to));
            mos_strlcat(to, k_file_types[sh->files_menu], sizeof(to));
            if (mos_strlen(to) >= MOS_SD_NAME_LEN) {
                toast(sh, "Tên quá dài");
                return;
            }
            files_rename_to(sh, to);
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->files_mode = MOS_FILES_LIST;
        }
        return;
    case MOS_FILES_EDIT:
        edit_key(sh, key);
        return;
    default:
        sh->files_mode = MOS_FILES_LIST;
        return;
    }
}

static void draw_files_menu(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int row_h = 34;
    const int h = MOS_SHELL_FILE_ACTIONS * row_h + 46;
    const int x = 8;
    const int w = fb->width - 16;
    const int y = fb->height - MOS_UI_FOOTER_H - h - 6;
    mos_ui_dim(fb);
    mos_ui_card(fb, x, y, w, h);
    char title[MOS_SD_NAME_LEN + 4];
    mos_text_fit(MOS_FONT_S, sh->files_target, w - 32, title, sizeof(title));
    mos_text_draw(fb, x + 16, y + 12, title, pal->text_faint, MOS_FONT_S);
    for (int i = 0; i < MOS_SHELL_FILE_ACTIONS; i++) {
        const int ry = y + 34 + i * row_h;
        const int on = i == sh->files_menu;
        if (on) {
            mos_ui_row_focus(fb, x + 6, ry, w - 12, row_h - 4);
        }
        mos_icon_draw(fb, x + 16, ry + (row_h - 4 - MOS_ICON_SIZE) / 2, k_file_action_icons[i],
                      on ? pal->sel_edge : pal->text_dim);
        mos_text_draw(fb, x + 46, ry + (row_h - 4 - mos_font_m.height) / 2, k_file_actions[i],
                      on ? pal->title : pal->text, MOS_FONT_M);
    }
    mos_ui_softkeys(fb, "Chọn", MOS_NULL, "Đóng");
}

static void draw_files_confirm(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const int w = 212;
    const int h = 150;
    const int x = (fb->width - w) / 2;
    const int y = 84;
    const int cx = fb->width / 2;
    mos_ui_dim(fb);
    mos_ui_card(fb, x, y, w, h);
    mos_icon_draw_l(fb, cx - MOS_ICON_SIZE_L / 2, y + 14, MOS_ICON_TRASH, MOS_COL_APP4);
    mos_text_center(fb, cx, y + 54, "Xoá tệp này?", pal->title, MOS_FONT_M);
    char name[MOS_SD_NAME_LEN + 4];
    mos_text_fit(MOS_FONT_S, sh->files_target, w - 24, name, sizeof(name));
    mos_text_center(fb, cx, y + 78, name, pal->text_dim, MOS_FONT_S);
    const int bw = 84;
    for (int i = 0; i < 2; i++) {
        const int bx = x + 16 + i * (w - 32 - bw);
        const int on = (i == 1) == (sh->files_yes != 0);
        mos_fb_round(fb, bx, y + h - 42, bw, 30, 15, on ? (i == 1 ? MOS_COL_APP4 : pal->accent)
                                                      : pal->panel, on ? 256 : 220);
        mos_text_center(fb, bx + bw / 2, y + h - 42 + (30 - mos_font_m.height) / 2,
                        i == 1 ? "Có" : "Không", on ? MOS_COL_TITLE : pal->text, MOS_FONT_M);
    }
    mos_ui_softkeys(fb, "Chọn", MOS_NULL, "Huỷ");
}

static void draw_files_types(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Đổi định dạng", MOS_NULL);
    const char *ext = sh->files_target + ext_dot(sh->files_target);
    const int row_h = 28;
    const int y0 = MOS_UI_HEADER_H + 2;
    for (int i = 0; i <= MOS_SHELL_FILE_TYPES; i++) {
        const int y = y0 + i * row_h;
        const int on = i == sh->files_menu;
        if (on) {
            mos_ui_row_focus(fb, 6, y, fb->width - 12, row_h - 2);
        }
        char line[24];
        int current = 0;
        if (i < MOS_SHELL_FILE_TYPES) {
            mos_snprintf(line, sizeof(line), ".%s", k_file_types[i]);
            const char *a = ext;
            const char *b = line;
            while (*a != '\0' && *b != '\0' && (*a | 0x20) == *b) {
                a++;
                b++;
            }
            current = *a == '\0' && *b == '\0';
        } else {
            mos_strlcpy(line, "Khác…", sizeof(line));
        }
        mos_text_draw(fb, 20, y + (row_h - 2 - mos_font_m.height) / 2, line,
                      on ? pal->title : pal->text, MOS_FONT_M);
        if (current) {
            mos_icon_draw(fb, fb->width - 40, y + (row_h - 2 - MOS_ICON_SIZE) / 2, MOS_ICON_CHECK,
                          pal->accent);
        }
    }
    mos_ui_softkeys(fb, "Chọn", MOS_NULL, "Quay lại");
}

static void draw_files_edit(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    static const char *const k_case[3] = {"abc", "ABC", "123"};
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, sh->edit_ext ? "Định dạng khác" : "Đổi tên", k_case[sh->edit_case]);

    /* The box: what is typed, the kept part greyed after it, a caret. */
    const int bx = 12;
    const int bw = fb->width - 24;
    const int by = 84;
    const int bh = 40;
    mos_fb_round(fb, bx, by, bw, bh, 10, pal->panel, 230);
    mos_fb_round_ring(fb, bx, by, bw, bh, 10, 2, pal->accent);
    const int dot = ext_dot(sh->files_target);
    char kept[MOS_SD_NAME_LEN + 1];
    if (sh->edit_ext) {
        mos_strlcpy(kept, ".", sizeof(kept));
    } else {
        mos_strlcpy(kept, sh->files_target + dot, sizeof(kept));
    }
    const int kept_w = mos_text_width(MOS_FONT_M, kept);
    const int room = bw - 24 - kept_w - 4;
    /* Show the end of the text when it is wider than the box. */
    const char *shown = sh->edit;
    while (*shown != '\0' && mos_text_width(MOS_FONT_M, shown) > room) {
        shown++;
        while (((u8)*shown & 0xC0u) == 0x80u) {
            shown++;
        }
    }
    const int ty = by + (bh - mos_font_m.height) / 2;
    int tx = bx + 12;
    if (sh->edit_ext) {
        tx += mos_text_draw(fb, tx, ty, kept, pal->text_faint, MOS_FONT_M);
    }
    const int open = sh->edit_key >= 0 && now_ms() - sh->edit_ms < MOS_SHELL_TAP_MS &&
                     sh->edit_len > 0;
    const int text_w = mos_text_width(MOS_FONT_M, shown);
    if (open) {
        /* The letter still changing with more taps is underlined. */
        const char last[2] = {sh->edit[sh->edit_len - 1], '\0'};
        const int lw = mos_text_width(MOS_FONT_M, last);
        mos_fb_round(fb, tx + text_w - lw, ty + mos_font_m.height + 1, lw, 2, 1, pal->accent, 256);
    }
    mos_text_draw(fb, tx, ty, shown, pal->title, MOS_FONT_M);
    tx += text_w;
    if ((now_ms() / 500u) % 2u == 0u || open) {
        mos_fb_round(fb, tx + 1, ty - 1, 2, mos_font_m.height + 2, 1, pal->accent, 256);
    }
    if (!sh->edit_ext) {
        mos_text_draw(fb, tx + 4, ty, kept, pal->text_faint, MOS_FONT_M);
    }

    /* The letters of the key being tapped, the current one highlighted. */
    if (open) {
        const char *group = k_tap_letters[sh->edit_key];
        const int n = (int)mos_strlen(group);
        const int cell = 26;
        int gx = (fb->width - n * cell) / 2;
        char last = sh->edit[sh->edit_len - 1];
        if (last >= 'A' && last <= 'Z') {
            last = (char)(last - 'A' + 'a');
        }
        for (int i = 0; i < n; i++, gx += cell) {
            char one[2] = {group[i], '\0'};
            if (sh->edit_case == 1 && one[0] >= 'a' && one[0] <= 'z') {
                one[0] = (char)(one[0] - 'a' + 'A');
            }
            const int on = group[i] == last;
            if (on) {
                mos_fb_round(fb, gx + 2, 140, cell - 4, 26, 8, pal->accent, 256);
            }
            mos_text_center(fb, gx + cell / 2, 140 + (26 - mos_font_m.height) / 2,
                            one[0] == ' ' ? "␣" : one, on ? MOS_COL_TITLE : pal->text_dim,
                            MOS_FONT_M);
        }
    }

    mos_text_center(fb, fb->width / 2, 206, "Phím số: gõ chữ (bấm nhiều lần)", pal->text_faint,
                    MOS_FONT_S);
    mos_text_center(fb, fb->width / 2, 226, "#: abc / ABC / 123   ·   *: xoá", pal->text_faint,
                    MOS_FONT_S);
    mos_ui_softkeys(fb, "Xoá", "Lưu", "Huỷ");
}

static void draw_files_layer(const mos_shell *sh, const mos_fb *fb)
{
    switch (sh->files_mode) {
    case MOS_FILES_MENU:
        draw_files_menu(sh, fb);
        break;
    case MOS_FILES_CONFIRM:
        draw_files_confirm(sh, fb);
        break;
    case MOS_FILES_TYPES:
        draw_files_types(sh, fb);
        break;
    case MOS_FILES_EDIT:
        draw_files_edit(sh, fb);
        break;
    default:
        break;
    }
}

int mos_shell_needs_frames(const mos_shell *sh)
{
    return sh != MOS_NULL &&
           (sh->screen == MOS_SCREEN_LOADING || sh->screen == MOS_SCREEN_DIAG ||
            sh->screen == MOS_SCREEN_RING ||
            mos_shell_toast_active(sh) ||
            (sh->screen == MOS_SCREEN_FILES && sh->files_mode == MOS_FILES_EDIT));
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
    sh->torch_level = MOS_SHELL_TORCH_LEVEL;
    sh->alarm_hour = 7;
    mos_snake_reset(&sh->snake, 0x51a4e5u);
    rebuild_games(sh);  /* Snake is listed even before (or without) an image */
    sh->alarm_last = -1;
    sh->snooze_at = -1;
    /* The platform's saved values (or the defaults when it has no store). */
    mos_settings_load(&sh->cfg);
    mos_settings_encode(&sh->cfg, sh->cfg_stored, (int)sizeof(sh->cfg_stored));
    sh->stored.alarm_hour = sh->alarm_hour;     /* the defaults: nothing to save yet */
    sh->stored.volume = mos_audio_level();
    mos_settings_app_init(&sh->setapp);

    mos_calc_init(&sh->calc);
    mos_cal_set(&sh->cal, 2000, 1, 1);
    sh->cal_today = 1;
    mos_stopwatch_init(&sh->stopwatch, now_ms());
    mos_conv_init(&sh->conv);
}

void mos_shell_set_games(mos_shell *sh, const mos_image *img)
{
    sh->img = img;
    rebuild_games(sh);
}

int mos_shell_add_name(mos_shell *sh, const char *name)
{
    return mos_ui_add_name(&sh->games, name);
}

/* ------------------------------------------------------------------ alarm -- */

static void vibrate(int on)
{
    if (mos_plat != MOS_NULL && mos_plat->vibrate_set != MOS_NULL) {
        mos_plat->vibrate_set(on);
    }
}

static s32 now_minute(const mos_shell *sh)
{
    if (!sh->time_valid) {
        return -1;
    }
    const mos_datetime t = {sh->year, sh->month, sh->day, sh->hour, sh->minute, sh->second};
    return mos_datetime_minutes(&t);
}

static void ring_start(mos_shell *sh)
{
    sh->ringing = 1;
    sh->ring_start = now_ms();
    sh->ring_vibe = 0;
    sh->ring_phase = 0;
    sh->ring_note = -1;
    if (sh->screen == MOS_SCREEN_LOADING && sh->launch_state == 2) {
        sh->ring_from = sh->screen;     /* a game owns the screen: vibrate only */
        return;
    }
    sh->ring_from = sh->screen;
    sh->screen = MOS_SCREEN_RING;
    sh->anim_phase = 0;
}

static void ring_stop(mos_shell *sh, int snooze)
{
    if (!sh->ringing) {
        return;
    }
    sh->ringing = 0;
    if (sh->ring_vibe) {
        vibrate(0);
        sh->ring_vibe = 0;
    }
    const s32 m = now_minute(sh);
    sh->snooze_at = snooze && m >= 0 ? m + MOS_SHELL_SNOOZE_MIN : -1;
    if (sh->screen == MOS_SCREEN_RING) {
        sh->screen = sh->ring_from == MOS_SCREEN_RING ? MOS_SCREEN_HOME : sh->ring_from;
    }
}

static void alarm_check(mos_shell *sh)
{
    const s32 m = now_minute(sh);
    if (m < 0 || sh->ringing) {
        return;
    }
    if (sh->alarm_on && sh->hour == sh->alarm_hour && sh->minute == sh->alarm_minute &&
        m != sh->alarm_last) {
        sh->alarm_last = m;
        sh->snooze_at = -1;
        ring_start(sh);
    } else if (sh->snooze_at >= 0 && m >= sh->snooze_at) {
        sh->snooze_at = -1;
        ring_start(sh);
    }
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
    alarm_check(sh);
}

int mos_shell_selected_index(const mos_shell *sh)
{
    /* Only the image's games are platform-playable; Snake and the card
     * shortcuts are handled inside the shell. */
    const int index = mos_ui_selected_index(&sh->games);
    return index >= 0 && index < sh->image_games ? index : -1;
}

/* ------------------------------------------------------------------ torch -- */

/* Puts the LED in state lit (at the current level) through the platform. */
static void torch_apply(mos_shell *sh, int lit)
{
    sh->torch_lit = lit;
    if (mos_plat == MOS_NULL || mos_plat->torch_set == MOS_NULL) {
        sh->torch_err = 1;
        return;
    }
    sh->torch_err = mos_plat->torch_set(lit, sh->torch_level) != 0;
}

/* SOS in dot units: on, off pairs for ... --- ..., then a word gap. */
static const u8 k_sos[9][2] = {{1, 1}, {1, 1}, {1, 3}, {3, 1}, {3, 1},
                               {3, 3}, {1, 1}, {1, 1}, {1, 7}};

static int sos_lit_at(u32 elapsed_ms)
{
    u32 total = 0;
    for (int i = 0; i < 9; i++) {
        total += k_sos[i][0] + k_sos[i][1];
    }
    u32 u = (elapsed_ms / MOS_SHELL_SOS_UNIT_MS) % total;
    for (int i = 0; i < 9; i++) {
        if (u < k_sos[i][0]) {
            return 1;
        }
        u -= k_sos[i][0];
        if (u < k_sos[i][1]) {
            return 0;
        }
        u -= k_sos[i][1];
    }
    return 0;
}

static int player_go(mos_shell *sh, int step);

/* A note, where there is something to play it. */
static void sound(int hz, int ms, int vol)
{
    if (mos_audio_output()) {
        mos_audio_tone(hz, ms, vol, MOS_WAVE_SQUARE);
    }
}

int mos_shell_tick(mos_shell *sh, u32 now_ms)
{
    if (sh == MOS_NULL) {
        return 0;
    }
    int changed = 0;
    if (sh->screen == MOS_SCREEN_SNAKE) {
        const int score = sh->snake.score, state = sh->snake.state;
        changed |= mos_snake_tick(&sh->snake, now_ms);
        if (sh->snake.score > score) {
            sound(1319, 70, 150);
        }
        if (sh->snake.state != state && sh->snake.state == MOS_SNAKE_OVER) {
            sound(165, 350, 200);
        }
    } else if (sh->snake.state == MOS_SNAKE_RUN) {
        sh->snake.state = MOS_SNAKE_PAUSE;  /* left by the power key or an alarm */
    }
    if (sh->screen == MOS_SCREEN_PLAYER) {
        changed |= mos_player_tick(&sh->player, now_ms);
        if (sh->player.state != MOS_PLAYER_DONE) {
            sh->player_ended = 0;
        } else if (!sh->player_ended) {
            sh->player_ended = !player_go(sh, 1);
            changed = 1;
        }
        if (sh->player_vol_ms != 0 && now_ms - sh->player_vol_ms > 1500u) {
            sh->player_vol_ms = 0;
            changed = 1;
        }
    } else if (sh->player.state != MOS_PLAYER_CLOSED) {
        if (sh->screen == MOS_SCREEN_RING) {
            mos_player_pause(&sh->player);  /* the alarm is heard alone */
        } else {
            mos_player_close(&sh->player);  /* left by the power key */
        }
    }
    if (sh->snake.state != MOS_SNAKE_RUN && sh->screen != MOS_SCREEN_SETTINGS &&
        sh->screen != MOS_SCREEN_PLAYER) {
        state_commit(sh, 0);    /* a new record once the round stops, a new volume */
    }
    if (sh->ringing) {
        const u32 t = now_ms - sh->ring_start;
        if (t >= MOS_SHELL_RING_MS) {
            ring_stop(sh, 0);           /* nobody came: stop */
            return 1;
        }
        const u32 period = MOS_SHELL_VIBE_ON_MS + MOS_SHELL_VIBE_OFF_MS;
        const int on = t % period < MOS_SHELL_VIBE_ON_MS;
        /* four rising notes with each vibration; loud enough to wake */
        static const u16 k_notes[4] = {784, 988, 1175, 1568};
        const int note = (int)(t / period * 4u + t % period / (MOS_SHELL_VIBE_ON_MS / 4u));
        if (on && note != sh->ring_note) {
            sh->ring_note = note;
            sound(k_notes[t % period / (MOS_SHELL_VIBE_ON_MS / 4u) & 3u], 150, 255);
        }
        if (on != sh->ring_vibe) {
            sh->ring_vibe = on;
            vibrate(on);
        }
        const int phase = (int)(t / 500u) & 1;
        if (phase != sh->ring_phase) {
            sh->ring_phase = phase;
            changed = 1;                /* the ringing screen pulses */
        }
    }
    if (!sh->torch_on || !sh->torch_sos) {
        return changed;
    }
    const int lit = sos_lit_at(now_ms - sh->torch_sos_start);
    if (lit == sh->torch_lit) {
        return changed;
    }
    torch_apply(sh, lit);
    return 1;       /* the status bar and the torch screen follow the blink */
}

static void torch_key(mos_shell *sh, int key)
{
    switch (key) {
    case MOS_KEY_OK:
        sh->torch_on = !sh->torch_on;
        if (!sh->torch_on) {
            sh->torch_sos = 0;
        } else if (sh->torch_sos) {
            sh->torch_sos_start = now_ms();
        }
        torch_apply(sh, sh->torch_on);
        break;
    case MOS_KEY_LEFT:
    case MOS_KEY_DOWN:
    case MOS_KEY_RIGHT:
    case MOS_KEY_UP: {
        const int up = key == MOS_KEY_RIGHT || key == MOS_KEY_UP;
        int lv = sh->torch_level + (up ? 1 : -1);
        lv = lv < 1 ? 1 : (lv > 15 ? 15 : lv);
        sh->torch_level = lv;
        if (sh->torch_lit) {
            torch_apply(sh, 1);         /* new level at once */
        }
        break;
    }
    case MOS_KEY_SOFT_LEFT:
    case MOS_KEY_0:
        sh->torch_sos = !sh->torch_sos;
        if (sh->torch_sos) {
            sh->torch_on = 1;
            sh->torch_sos_start = now_ms();
            torch_apply(sh, 1);         /* the pattern starts with a dot */
        } else {
            torch_apply(sh, sh->torch_on);
        }
        break;
    case MOS_KEY_BACK:
    case MOS_KEY_SOFT_RIGHT:
        sh->screen = MOS_SCREEN_APPS;   /* the torch stays as set */
        break;
    default:
        break;
    }
}

static void draw_torch(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);
    mos_ui_header(fb, "Đèn pin", sh->torch_sos ? "SOS" : MOS_NULL);
    const int cx = fb->width / 2;
    const int cy = 150;
    const int lit = sh->torch_lit;
    const u16 warm = MOS_RGB565(255, 214, 92);
    if (lit) {
        mos_fb_glow(fb, cx, cy, 86, warm, 70 + sh->torch_level * 8);
    }
    mos_fb_disc(fb, cx, cy, 52, lit ? warm : pal->panel_edge, 256);
    mos_fb_disc(fb, cx, cy, 46, lit ? MOS_RGB565(255, 236, 160) : pal->status, 256);
    mos_icon_draw_l(fb, cx - MOS_ICON_SIZE_L / 2, cy - MOS_ICON_SIZE_L / 2 - 4, MOS_ICON_TORCH,
                    lit ? MOS_RGB565(120, 80, 0) : pal->text_dim);
    mos_text_center(fb, cx, cy + 16, sh->torch_on ? "BẬT" : "TẮT",
                    lit ? MOS_RGB565(120, 80, 0) : pal->text, MOS_FONT_S);

    /* Level: 15 steps. */
    const int bx = 30;
    const int bw = fb->width - 60;
    const int by = 236;
    char lv[24];
    mos_snprintf(lv, sizeof(lv), "Độ sáng %d/15", sh->torch_level);
    mos_text_center(fb, cx, by - 22, lv, pal->text, MOS_FONT_S);
    for (int i = 0; i < 15; i++) {
        const int x0 = bx + i * bw / 15;
        const int x1 = bx + (i + 1) * bw / 15 - 2;
        mos_fb_round(fb, x0, by, x1 - x0, 8, 2, i < sh->torch_level ? warm : pal->panel_edge, 256);
    }
    if (sh->torch_err) {
        mos_text_center(fb, cx, by + 18, "Chưa điều khiển được đèn ở đây", pal->text_faint,
                        MOS_FONT_S);
    } else {
        mos_text_center(fb, cx, by + 18, "◀ ▶ độ sáng · 0 SOS", pal->text_faint, MOS_FONT_S);
    }
    mos_ui_softkeys(fb, sh->torch_sos ? "Dừng SOS" : "SOS", sh->torch_on ? "Tắt" : "Bật",
                    "Quay lại");
}

/* ------------------------------------------------------------------ music -- */

/* The music file `step` places after (or before) the one playing, in the order
 * of the file list. 1 when there is one and it plays. */
static int player_go(mos_shell *sh, int step)
{
    const int total = files_visible_count();
    char name[MOS_SD_NAME_LEN];
    int at = -1;
    for (int k = 0; k < total && at < 0; k++) {
        if (files_visible(k, name, sizeof(name), MOS_NULL) &&
            mos_strcmp(name, sh->player.file) == 0) {
            at = k;
        }
    }
    for (int k = at + step; k >= 0 && k < total; k += step) {
        if (files_visible(k, name, sizeof(name), MOS_NULL) && mos_player_can_play(name) &&
            mos_player_open(&sh->player, name, now_ms())) {
            files_focus(sh, k);         /* the list opens on it again */
            return 1;
        }
    }
    return 0;
}

static void player_key(mos_shell *sh, int key)
{
    mos_player *p = &sh->player;
    switch (key) {
    case MOS_KEY_OK:
    case MOS_KEY_5:
        mos_player_toggle(p, now_ms());
        break;
    case MOS_KEY_LEFT:
    case MOS_KEY_4:
        mos_player_seek(p, -10000);
        break;
    case MOS_KEY_RIGHT:
    case MOS_KEY_6:
        mos_player_seek(p, 10000);
        break;
    case MOS_KEY_UP:
    case MOS_KEY_2:
    case MOS_KEY_DOWN:
    case MOS_KEY_8:
        mos_audio_set_level(mos_audio_level() + (key == MOS_KEY_UP || key == MOS_KEY_2 ? 1 : -1));
        sh->player_vol_ms = now_ms() | 1u;
        break;
    case MOS_KEY_SOFT_LEFT:
    case MOS_KEY_HASH:
        if (!player_go(sh, 1)) {
            toast(sh, "Hết danh sách");
        }
        break;
    case MOS_KEY_STAR:
        if (mos_player_time_ms(p) > 3000u || !player_go(sh, -1)) {
            mos_player_seek(p, -0x7fffffff);
        }
        break;
    case MOS_KEY_BACK:
    case MOS_KEY_SOFT_RIGHT:
        mos_player_close(p);
        sh->screen = MOS_SCREEN_FILES;
        break;
    default:
        break;
    }
}

static void time_text(u32 ms, char *out, int cap)
{
    const u32 s = ms / 1000u;
    mos_snprintf(out, (size_t)cap, "%u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
}

static void draw_player(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    const mos_player *p = &sh->player;
    const int cx = fb->width / 2;
    const int playing = p->state == MOS_PLAYER_PLAYING;
    /* the still part: everything that changes only with the file or a key */
    const u32 key = scene_key(MOS_SCREEN_PLAYER, sh) | ((u32)p->state << 24);
    u32 extra = p->size;
    for (const char *c = p->file; *c != '\0'; c++) {
        extra = extra * 31u + (u8)*c;
    }
    if (!scene_load_x(fb, key, extra)) {
        char title[MOS_IMAGE_NAME_LEN], fitted[MOS_IMAGE_NAME_LEN + 4], sub[40], sz[16];
        mos_ui_wallpaper(fb);
        mos_ui_header(fb, "Nghe nhạc", MOS_NULL);
        mos_fb_glow(fb, cx, 112, 74, MOS_COL_APP7, playing ? 70 : 30);
        mos_ui_tile(fb, cx - 32, 80, 64, MOS_ICON_MUSIC, MOS_NULL, MOS_COL_APP7);
        mos_shell_game_label(p->file, title, sizeof(title));
        mos_text_fit(MOS_FONT_M, title, fb->width - 24, fitted, sizeof(fitted));
        mos_text_center(fb, cx, 160, fitted, pal->title, MOS_FONT_M);
        size_text(p->size, sz, sizeof(sz));
        mos_snprintf(sub, sizeof(sub), "%s · %s", p->midi ? "MIDI" : (p->wav ? "WAV" : "MP3"), sz);
        mos_text_center(fb, cx, 182, sub, pal->text_faint, MOS_FONT_S);
        mos_ui_softkeys(fb, "Bài sau",
                        playing ? "Tạm dừng" : (p->state == MOS_PLAYER_DONE ? "Phát lại" : "Phát"),
                        "Quay lại");
        scene_save_x(fb, key, extra);
    }
    mos_ui_status_bar(fb);

    /* level bars, the newest on the right */
    const int bw = 6, gap = 2, base = 238;
    const int x0 = cx - (MOS_PLAYER_BARS * (bw + gap) - gap) / 2;
    for (int i = 0; i < MOS_PLAYER_BARS; i++) {
        const int h = 3 + p->bar[(p->bar_at + i) % MOS_PLAYER_BARS] * 2;
        mos_fb_round(fb, x0 + i * (bw + gap), base - h, bw, h, 2,
                     playing ? MOS_COL_APP7 : pal->panel_edge, 256);
    }

    /* progress */
    const u32 t = mos_player_time_ms(p);
    const int px = 16, pw = fb->width - 32, py = 250;
    char text[24];
    mos_fb_round(fb, px, py, pw, 6, 3, pal->panel_edge, 256);
    if (p->length_ms != 0) {
        const int w = (int)(t / 16u * (u32)pw / (p->length_ms / 16u + 1u));
        mos_fb_round(fb, px, py, w < 6 ? 6 : w, 6, 3, pal->accent, 256);
        mos_fb_disc(fb, px + (w < 6 ? 6 : w), py + 3, 5, pal->title, 256);
        time_text(p->length_ms, text, sizeof(text));
        mos_text_right(fb, px + pw, py + 12, text, pal->text_dim, MOS_FONT_S);
    }
    time_text(t, text, sizeof(text));
    mos_text_draw(fb, px, py + 12, text, pal->text, MOS_FONT_S);
    if (sh->player_vol_ms != 0) {
        if (mos_audio_level() == 0) {
            mos_strlcpy(text, "Tắt tiếng", sizeof(text));
        } else {
            mos_snprintf(text, sizeof(text), "Âm lượng %d/9", mos_audio_level());
        }
        mos_text_center(fb, cx, py + 12, text, pal->title, MOS_FONT_S);
    }
}

/* ------------------------------------------------------------ diagnostics -- */

static mos_diag_fn g_diag_fn;
static mos_diag_key_fn g_diag_key_fn;

void mos_shell_set_diag(mos_diag_fn fn)
{
    g_diag_fn = fn;
}

void mos_shell_set_diag_key(mos_diag_key_fn fn)
{
    g_diag_key_fn = fn;
}

#define DIAG_TOP (MOS_UI_HEADER_H + 2)
#define DIAG_ROW_H 15
#define DIAG_PAD 10

static int diag_rows_visible(const mos_fb *fb)
{
    return (fb->height - MOS_UI_FOOTER_H - DIAG_TOP - 4) / DIAG_ROW_H;
}

/* Bytes of utf8 that fit in max_w, broken at a space when one is near, never
 * inside a UTF-8 sequence. At least one character. Widths are added up one
 * glyph at a time (as mos_text_width does), not measured again per prefix. */
static int diag_fit(const char *t, int max_w)
{
    int w = 0;
    int best = 0;
    int space = 0;
    const char *p = t;
    while (*p != '\0') {
        const char *q = p;
        const u32 cp = mos_utf8_next(&q);
        const mos_glyph *g = mos_font_glyph(&mos_font_s, cp);
        if (g == MOS_NULL) {
            g = mos_font_glyph(&mos_font_s, '?');
        }
        const int adv = g != MOS_NULL ? g->adv : 6;
        if (w + adv > max_w) {
            break;
        }
        w += adv;
        if (cp == ' ') {
            space = (int)(q - t);
        }
        best = (int)(q - t);
        p = q;
    }
    if (t[best] == '\0') {
        return best;
    }
    if (space > best / 2) {
        return space;
    }
    if (best == 0) {
        const char *q = t;
        (void)mos_utf8_next(&q);
        return q > t ? (int)(q - t) : 1;
    }
    return best;
}

/* One pass over the platform's lines, wrapped to max_w. Rows [from, to) are
 * drawn when fb is not NULL. Returns the total number of rows. */
static int diag_walk(int max_w, int from, int to, const mos_fb *fb, const mos_palette *pal)
{
    static const char *const k_none[] = {"Nền tảng này không có", "thông tin chẩn đoán."};
    char line[MOS_SHELL_DIAG_LINE];
    char row[MOS_SHELL_DIAG_LINE];
    int rows = 0;
    for (int i = 0; i < 4096; i++) {
        line[0] = '\0';
        if (g_diag_fn == MOS_NULL) {
            if (i >= 2) {
                break;
            }
            mos_strlcpy(line, k_none[i], sizeof(line));
        } else if (!g_diag_fn(i, line, (int)sizeof(line))) {
            break;
        }
        line[sizeof(line) - 1] = '\0';
        const int log_head = line[0] == '-' && line[1] == '-';
        const char *p = line;
        do {
            const int n = p[0] == '\0' ? 0 : diag_fit(p, max_w);
            if (fb != MOS_NULL && rows >= from && rows < to) {
                mos_memcpy(row, p, (u32)n);
                row[n] = '\0';
                mos_text_draw(fb, DIAG_PAD, DIAG_TOP + (rows - from) * DIAG_ROW_H, row,
                              log_head ? pal->sel_edge : pal->text, MOS_FONT_S);
            }
            rows++;
            p += n;
            while (*p == ' ') {
                p++;
            }
        } while (*p != '\0');
    }
    return rows;
}

static void draw_diag(const mos_shell *sh, const mos_fb *fb)
{
    const mos_palette *pal = pal_of(sh);
    mos_ui_wallpaper(fb);
    mos_fb_blend(fb, 0, MOS_UI_STATUS_H, fb->width, fb->height - MOS_UI_STATUS_H, MOS_RGB565(0, 0, 0),
                 140);
    mos_ui_status_bar(fb);
    const int vis = diag_rows_visible(fb);
    const int total = diag_walk(fb->width - 2 * DIAG_PAD, sh->diag_top, sh->diag_top + vis, fb, pal);
    char note[24];
    mos_snprintf(note, sizeof(note), "%d/%d", total == 0 ? 0 : sh->diag_top + 1, total);
    mos_ui_header(fb, "Chẩn đoán", note);
    mos_ui_softkeys(fb, "Cuối", MOS_NULL, "Quay lại");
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

    mos_ui_set_torch(sh->torch_lit || (sh->torch_on && !sh->torch_sos));
    mos_ui_set_alarm(sh->alarm_on || sh->snooze_at >= 0);
    switch (sh->screen) {
    case MOS_SCREEN_APPS:
        draw_apps(sh, fb);
        break;
    case MOS_SCREEN_GAMES:
        mos_ui_draw(&sh->games, fb);
        break;
    case MOS_SCREEN_CLOCK:
        if (sh->clock_mode == 1) {
            draw_alarm_editor(sh, fb);
        } else if (sh->clock_mode == 2) {
            draw_time_editor(sh, fb);
        } else {
            draw_clock(sh, fb);
        }
        break;
    case MOS_SCREEN_RING:
        draw_ring(sh, fb);
        break;
    case MOS_SCREEN_SNAKE:
        draw_snake(sh, fb);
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
    case MOS_SCREEN_FILES:
        draw_files(sh, fb);
        draw_files_layer(sh, fb);
        break;
    case MOS_SCREEN_PLAYER:
        draw_player(sh, fb);
        break;
    case MOS_SCREEN_LOADING:
        draw_loading(sh, fb);
        break;
    case MOS_SCREEN_DIAG:
        draw_diag(sh, fb);
        break;
    case MOS_SCREEN_TORCH:
        draw_torch(sh, fb);
        break;
    default:
        draw_home(sh, fb);
        break;
    }
    draw_toast(sh, fb);
}

static void open_app(mos_shell *sh)
{
    switch (app_id(sh->app)) {
    case APP_GAMES:
        sh->screen = MOS_SCREEN_GAMES;
        break;
    case APP_CALC:
        sh->screen = MOS_SCREEN_CALC;
        break;
    case APP_CALENDAR:
        if (sh->cal_today && sh->time_valid) {
            mos_cal_set(&sh->cal, sh->year, sh->month, sh->day);
        }
        sh->screen = MOS_SCREEN_CALENDAR;
        break;
    case APP_STOPWATCH:
        mos_stopwatch_reset(&sh->stopwatch, now_ms());
        sh->screen = MOS_SCREEN_STOPWATCH;
        break;
    case APP_UNITS:
        sh->screen = MOS_SCREEN_CONVERTER;
        break;
    case APP_CLOCK:
        sh->screen = MOS_SCREEN_CLOCK;
        break;
    case APP_TORCH:
        sh->screen = MOS_SCREEN_TORCH;
        break;
    case APP_FILES:
        sh->files_sel = 0;
        sh->files_top = 0;
        sh->files_mode = MOS_FILES_LIST;
        sh->screen = MOS_SCREEN_FILES;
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

/* --------------------------------------------- frame-pair transitions -- */

/* a..b by t (0..256), per RGB565 channel, two channels at a time. */
static inline u16 mix565(u16 a, u16 b, int t)
{
    const u32 sa = ((u32)a | (u32)a << 16) & 0x07E0F81Fu;
    const u32 sb = ((u32)b | (u32)b << 16) & 0x07E0F81Fu;
    const u32 t5 = (u32)(t * 32 / 256);
    const u32 m = ((sa * (32u - t5) + sb * t5) >> 5) & 0x07E0F81Fu;
    return (u16)(m | m >> 16);
}

/* Bounding box of the pixels that differ; 0 when the frames are equal. */
static int frame_diff(const u16 *a, const u16 *b, int w, int h, int *rx, int *ry, int *rw,
                      int *rh)
{
    int top = -1;
    int bottom = -1;
    for (int y = 0; y < h; y++) {
        if (mos_memcmp(a + y * w, b + y * w, (u32)w * 2u) != 0) {
            if (top < 0) {
                top = y;
            }
            bottom = y;
        }
    }
    if (top < 0) {
        return 0;
    }
    int left = w;
    int right = -1;
    for (int y = top; y <= bottom; y++) {
        const u16 *pa = a + y * w;
        const u16 *pb = b + y * w;
        for (int x = 0; x < left; x++) {
            if (pa[x] != pb[x]) {
                left = x;
                break;
            }
        }
        for (int x = w - 1; x > right; x--) {
            if (pa[x] != pb[x]) {
                right = x;
                break;
            }
        }
    }
    *rx = left;
    *ry = top;
    *rw = right - left + 1;
    *rh = bottom - top + 1;
    return 1;
}

static u32 anim_kind_ms(int kind)
{
    switch (kind) {
    case MOS_ANIM_PUSH_L:
    case MOS_ANIM_PUSH_R:
        return MOS_SHELL_PUSH_MS;
    case MOS_ANIM_FADE:
        return MOS_SHELL_FADE_MS;
    case MOS_ANIM_GLIDE:
        return MOS_SHELL_GLIDE_MS;
    default:
        return MOS_SHELL_RISE_MS;
    }
}

static int anim_glide(mos_shell *sh, const mos_fb *fb, u32 now_ms)
{
    if (sh->anim_phase == 1) {
        sh->anim_start_ms = now_ms;
        sh->anim_phase = 2;
    }
    const int e = anim_ease(now_ms - sh->anim_start_ms, MOS_SHELL_GLIDE_MS);
    if (e >= 256 || sh->screen != MOS_SCREEN_APPS) {
        sh->anim_phase = 0;
        mos_shell_draw(sh, fb);
        return 0;
    }
    g_glide_on = 1;
    g_glide_from = sh->anim_glide_from;
    g_glide_t = e;
    mos_shell_draw(sh, fb);
    g_glide_on = 0;
    return 1;
}

/* RISE, SINK, PUSH_L/R, FADE: the old picture is what fb holds when the run
 * starts; the new one is drawn once. Both are then mixed inside the
 * rectangle where they differ. "from" lives in the scene cache (g_anim_from),
 * which is marked empty, as the ZOOM does. */
static int anim_frames(mos_shell *sh, const mos_fb *fb, u32 now_ms)
{
    const int W = fb->width;
    const int H = fb->height;
    const u32 bytes = (u32)W * (u32)H * 2u;
    if (sh->anim_phase == 1) {
        mos_memcpy(g_anim_to, fb->pixels, bytes);       /* old picture, for now */
        mos_shell_draw(sh, fb);                         /* may use the scene cache */
        mos_memcpy(g_anim_from, g_anim_to, bytes);
        g_scene_valid = 0;
        mos_memcpy(g_anim_to, fb->pixels, bytes);
        if (!frame_diff(g_anim_from, g_anim_to, W, H, &sh->anim_rx, &sh->anim_ry, &sh->anim_rw,
                        &sh->anim_rh)) {
            sh->anim_phase = 0;                         /* nothing to move */
            return 0;
        }
        sh->anim_start_ms = now_ms;
        sh->anim_phase = 2;
    }
    const int e = anim_ease(now_ms - sh->anim_start_ms, anim_kind_ms(sh->anim_kind));
    if (e >= 256) {
        sh->anim_phase = 0;
        mos_shell_draw(sh, fb);
        return 0;
    }

    const u16 *from = g_anim_from;
    const u16 *to = g_anim_to;
    u16 *px = fb->pixels;
    const int rx = sh->anim_rx;
    const int ry = sh->anim_ry;
    const int rw = sh->anim_rw;
    const int rh = sh->anim_rh;
    mos_memcpy(px, to, bytes);                          /* outside the box: equal */

    const int home = sh->anim_from_screen == MOS_SCREEN_HOME ||
                     sh->anim_to_screen == MOS_SCREEN_HOME;
    const int dist = home ? MOS_SHELL_RISE_HOME_PX : MOS_SHELL_RISE_PX;
    switch (sh->anim_kind) {
    case MOS_ANIM_RISE: {
        /* The new picture starts dist pixels low and fades in as it rises. */
        const int off = (256 - e) * dist / 256;
        for (int y = ry; y < ry + rh; y++) {
            const int sy = y + off;
            u16 *d = px + y * W;
            const u16 *f = from + y * W;
            if (sy >= ry + rh) {
                mos_memcpy(d + rx, f + rx, (u32)rw * 2u);
                continue;
            }
            const u16 *t = to + sy * W;
            for (int x = rx; x < rx + rw; x++) {
                d[x] = mix565(f[x], t[x], e);
            }
        }
        break;
    }
    case MOS_ANIM_SINK: {
        /* The old picture drops dist pixels and fades out over the new one. */
        const int off = e * dist / 256;
        for (int y = ry; y < ry + rh; y++) {
            const int sy = y - off;
            if (sy < ry) {
                continue;                               /* already uncovered */
            }
            u16 *d = px + y * W;
            const u16 *f = from + sy * W;
            const u16 *t = to + y * W;
            for (int x = rx; x < rx + rw; x++) {
                d[x] = mix565(f[x], t[x], e);
            }
        }
        break;
    }
    case MOS_ANIM_PUSH_L:
    case MOS_ANIM_PUSH_R: {
        const int dx = e * rw / 256;
        const int left = sh->anim_kind == MOS_ANIM_PUSH_L;
        for (int y = ry; y < ry + rh; y++) {
            u16 *d = px + y * W + rx;
            const u16 *f = from + y * W + rx;
            const u16 *t = to + y * W + rx;
            if (left) {
                /* old moves left by dx, new follows from the right */
                mos_memcpy(d, f + dx, (u32)(rw - dx) * 2u);
                mos_memcpy(d + (rw - dx), t, (u32)dx * 2u);
            } else {
                mos_memcpy(d, t + (rw - dx), (u32)dx * 2u);
                mos_memcpy(d + dx, f, (u32)(rw - dx) * 2u);
            }
        }
        break;
    }
    default: /* FADE */
        for (int y = ry; y < ry + rh; y++) {
            u16 *d = px + y * W;
            const u16 *f = from + y * W;
            const u16 *t = to + y * W;
            for (int x = rx; x < rx + rw; x++) {
                d[x] = mix565(f[x], t[x], e);
            }
        }
        break;
    }
    return 1;
}

/* What decides the transition, taken before a key is handled. */
typedef struct {
    int screen;
    int app, app_top;
    int files_mode;
    int games_popup;
    int set_level, set_notice;
    int cal_month;      /* year * 12 + month */
} anim_state;

static anim_state anim_snap(const mos_shell *sh)
{
    anim_state a;
    a.screen = sh->screen;
    a.app = sh->app;
    a.app_top = sh->app_top;
    a.files_mode = sh->files_mode;
    a.games_popup = sh->games.menu_open || sh->games.info_open;
    a.set_level = sh->setapp.level;
    a.set_notice = sh->setapp.notice;
    a.cal_month = sh->cal.year * 12 + sh->cal.month;
    return a;
}

/* The transition for a change from b to the shell's state now, or -1. Sets
 * anim_dir (ZOOM) and anim_glide_from (GLIDE). */
static int anim_pick(mos_shell *sh, const anim_state *b)
{
    const int from = b->screen;
    const int to = sh->screen;
    if (from == MOS_SCREEN_APPS && is_app_screen(to)) {
        sh->anim_dir = 1;
        return MOS_ANIM_ZOOM;
    }
    if (is_app_screen(from) && to == MOS_SCREEN_APPS) {
        sh->anim_dir = 2;
        return MOS_ANIM_ZOOM;
    }
    if (from == MOS_SCREEN_HOME && to == MOS_SCREEN_APPS) {
        return MOS_ANIM_RISE;
    }
    if (from == MOS_SCREEN_APPS && to == MOS_SCREEN_HOME) {
        return MOS_ANIM_SINK;
    }
    if (from != to) {
        /* App to app: the loading screen and back. */
        return MOS_ANIM_FADE;
    }
    switch (to) {
    case MOS_SCREEN_APPS:
        if (sh->app_top != b->app_top) {
            return MOS_ANIM_FADE;
        }
        if (sh->app != b->app) {
            sh->anim_glide_from = b->app;
            return MOS_ANIM_GLIDE;
        }
        break;
    case MOS_SCREEN_FILES:
        if (b->files_mode == MOS_FILES_LIST && sh->files_mode != MOS_FILES_LIST) {
            return MOS_ANIM_RISE;
        }
        if (b->files_mode != MOS_FILES_LIST && sh->files_mode == MOS_FILES_LIST) {
            return MOS_ANIM_SINK;
        }
        if (b->files_mode != sh->files_mode) {
            return MOS_ANIM_FADE;
        }
        break;
    case MOS_SCREEN_GAMES: {
        const int popup = sh->games.menu_open || sh->games.info_open;
        if (!b->games_popup && popup) {
            return MOS_ANIM_RISE;
        }
        if (b->games_popup && !popup) {
            return MOS_ANIM_SINK;
        }
        break;
    }
    case MOS_SCREEN_SETTINGS:
        if (!b->set_notice && sh->setapp.notice) {
            return MOS_ANIM_RISE;
        }
        if (b->set_notice && !sh->setapp.notice) {
            return MOS_ANIM_SINK;
        }
        if (sh->setapp.level > b->set_level) {
            return MOS_ANIM_PUSH_L;
        }
        if (sh->setapp.level < b->set_level) {
            return MOS_ANIM_PUSH_R;
        }
        break;
    case MOS_SCREEN_CALENDAR: {
        const int m = sh->cal.year * 12 + sh->cal.month;
        if (m > b->cal_month) {
            return MOS_ANIM_PUSH_L;
        }
        if (m < b->cal_month) {
            return MOS_ANIM_PUSH_R;
        }
        break;
    }
    default:
        break;
    }
    return -1;
}

int mos_shell_handle(mos_shell *sh, int key)
{
    /* The app open/close zoom swallows input while it runs, so a second press
     * cannot start another one mid-flight (it is short, MOS_SHELL_ANIM_MS).
     * Any other transition just ends: the key is handled and may start the
     * next one from the picture on screen now. */
    if (sh->anim_phase == 2) {
        if (sh->anim_kind == MOS_ANIM_ZOOM) {
            return MOS_UI_NONE;
        }
        sh->anim_phase = 0;
    }
    /* Short key tone, like a Nokia keypad, only where a speaker exists. */
    if (mos_audio_output()) {
        mos_audio_tone(1400, 18, 90, MOS_WAVE_SQUARE);
    }
    const anim_state before = anim_snap(sh);
    const int action = shell_handle_key(sh, key);
    const int kind = anim_pick(sh, &before);
    if (kind < 0) {
        return action;
    }
    sh->anim_kind = kind;
    sh->anim_phase = 1;
    sh->anim_from_screen = before.screen;
    sh->anim_to_screen = sh->screen;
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

    if (sh->anim_kind == MOS_ANIM_GLIDE) {
        return anim_glide(sh, fb, now_ms);
    }
    if (sh->anim_kind != MOS_ANIM_ZOOM) {
        return anim_frames(sh, fb, now_ms);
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

/* Red key: home from anywhere, the way out of every screen kept tidy. */
static void shell_go_home(mos_shell *sh)
{
    if (sh->screen == MOS_SCREEN_LOADING && sh->launch_state == 2) {
        return;                     /* a game is running: the platform ends it */
    }
    if (sh->screen == MOS_SCREEN_SETTINGS) {
        cfg_commit(sh);
    }
    if (sh->screen == MOS_SCREEN_LOADING || sh->launch_state == 1 || sh->launch_state == 3) {
        sh->launch_state = 0;       /* cancel: the platform drops the read */
    }
    sh->files_mode = MOS_FILES_LIST;
    sh->games.menu_open = 0;
    sh->games.info_open = 0;
    sh->screen = MOS_SCREEN_HOME;
}

/* Diagnostics geometry for key handling (the shell draws 240x320). */
#define DIAG_SCREEN_W 240
#define DIAG_SCREEN_H 320

static void diag_key(mos_shell *sh, int key)
{
    const int vis = (DIAG_SCREEN_H - MOS_UI_FOOTER_H - DIAG_TOP - 4) / DIAG_ROW_H;
    const int total = diag_walk(DIAG_SCREEN_W - 2 * DIAG_PAD, 0, 0, MOS_NULL, MOS_NULL);
    const int max_top = total > vis ? total - vis : 0;
    int top = sh->diag_top;
    switch (key) {
    case MOS_KEY_UP:
        top--;
        break;
    case MOS_KEY_DOWN:
        top++;
        break;
    case MOS_KEY_LEFT:
        top -= vis;
        break;
    case MOS_KEY_RIGHT:
        top += vis;
        break;
    case MOS_KEY_SOFT_LEFT:
        top = max_top;
        break;
    case MOS_KEY_BACK:
    case MOS_KEY_SOFT_RIGHT:
        sh->screen = (sh->diag_from == MOS_SCREEN_DIAG || sh->diag_from < MOS_SCREEN_HOME ||
                      sh->diag_from > MOS_SCREEN_DIAG)
                         ? MOS_SCREEN_HOME
                         : sh->diag_from;
        return;
    default:
        break;
    }
    sh->diag_top = top < 0 ? 0 : (top > max_top ? max_top : top);
}

static int shell_handle_key(mos_shell *sh, int key)
{
    if (sh->screen == MOS_SCREEN_RING) {
        ring_key(sh, key);              /* the ringing screen takes every key */
        return MOS_UI_NONE;
    }
    if (key == MOS_KEY_POWER) {
        shell_go_home(sh);
        return MOS_UI_NONE;
    }
    if (key == MOS_KEY_POWER_LONG) {
        if (sh->screen == MOS_SCREEN_LOADING && sh->launch_state == 2) {
            return MOS_UI_NONE;
        }
        if (sh->screen != MOS_SCREEN_DIAG) {
            if (sh->screen == MOS_SCREEN_LOADING) {
                sh->launch_state = 0;
                sh->diag_from = sh->launch_from;
            } else {
                /* music stops with its screen: back to the list, not to it */
                sh->diag_from = sh->screen == MOS_SCREEN_PLAYER ? MOS_SCREEN_FILES : sh->screen;
            }
        }
        sh->screen = MOS_SCREEN_DIAG;
        sh->diag_top = 0;
        return MOS_UI_NONE;
    }
    switch (sh->screen) {
    case MOS_SCREEN_DIAG:
        if (g_diag_key_fn == MOS_NULL || !g_diag_key_fn(key)) {
            diag_key(sh, key);
        }
        return MOS_UI_NONE;
    case MOS_SCREEN_TORCH:
        torch_key(sh, key);
        return MOS_UI_NONE;
    case MOS_SCREEN_PLAYER:
        player_key(sh, key);
        return MOS_UI_NONE;
    case MOS_SCREEN_SNAKE:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            if (sh->snake.state == MOS_SNAKE_RUN) {
                sh->snake.state = MOS_SNAKE_PAUSE;
            }
            sh->screen = MOS_SCREEN_GAMES;
        } else {
            mos_snake_key(&sh->snake, key == MOS_KEY_SOFT_LEFT ? MOS_KEY_OK : key, now_ms());
        }
        return MOS_UI_NONE;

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
        if (sh->app >= mos_shell_app_count()) {   /* the card left with its button */
            sh->app = mos_shell_app_count() - 1;
        }
        if (key == MOS_KEY_UP) {
            sh->app = grid_up(sh->app);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_DOWN) {
            sh->app = grid_down(sh->app);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_LEFT) {
            sh->app = wrap(sh->app - 1, mos_shell_app_count());
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_RIGHT) {
            sh->app = wrap(sh->app + 1, mos_shell_app_count());
            ensure_app_visible(sh);
        } else if (key >= MOS_KEY_1 && key <= MOS_KEY_9) {
            /* Number keys pick the button at that place on screen. */
            const int index = sh->app_top + (key - MOS_KEY_1);
            if (index < mos_shell_app_count()) {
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
        if (action == MOS_UI_PLAY && sh->snake_index >= 0 &&
            sh->games.selected == sh->snake_index) {
            sh->screen = MOS_SCREEN_SNAKE;  /* paused or new, as it was left */
            return MOS_UI_NONE;
        }
        if (action == MOS_UI_PLAY && sh->games.selected >= sh->games_base &&
            sh->games.selected < sh->games_base + sh->shortcuts) {
            /* A shortcut: the game is a .vxp on the card, opened like the File
             * manager opens it. */
            if (!mos_shell_open_vxp(sh, sh->shortcut_file[sh->games.selected - sh->games_base])) {
                toast(sh, "Không thấy tệp trên thẻ nhớ");
            }
            return MOS_UI_NONE;
        }
        return action == MOS_UI_EXIT ? MOS_UI_NONE : action;
    }

    case MOS_SCREEN_FILES: {
        if (!mos_sd_present()) {
            sh->files_mode = MOS_FILES_LIST;
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        if (sh->files_mode != MOS_FILES_LIST) {
            files_layer_key(sh, key);
            return MOS_UI_NONE;
        }
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
            return MOS_UI_NONE;
        }
        const int total = files_visible_count();
        if (total == 0) {
            return MOS_UI_NONE;
        }
        if (key == MOS_KEY_UP) {
            sh->files_sel = sh->files_sel > 0 ? sh->files_sel - 1 : total - 1;
        } else if (key == MOS_KEY_DOWN) {
            sh->files_sel = sh->files_sel + 1 < total ? sh->files_sel + 1 : 0;
        } else if (key == MOS_KEY_SOFT_LEFT) {
            if (files_visible(sh->files_sel, sh->files_target, sizeof(sh->files_target), MOS_NULL)) {
                sh->files_menu = 0;
                sh->files_mode = MOS_FILES_MENU;
            }
            return MOS_UI_NONE;
        } else if (key == MOS_KEY_OK) {
            char name[MOS_SD_NAME_LEN];
            if (files_visible(sh->files_sel, name, sizeof(name), MOS_NULL)) {
                open_file(sh, name);
            }
            return MOS_UI_NONE;
        }
        if (sh->files_sel >= total) {
            sh->files_sel = total - 1;
        }
        if (sh->files_sel < sh->files_top) {
            sh->files_top = sh->files_sel;
        } else if (sh->files_sel >= sh->files_top + FILES_ROWS) {
            sh->files_top = sh->files_sel - FILES_ROWS + 1;
        }
        return MOS_UI_NONE;
    }

    case MOS_SCREEN_LOADING:
        if (sh->launch_state == 1 && (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT)) {
            sh->launch_state = 0;               /* cancel: the platform drops the read */
            sh->screen = sh->launch_from;
        } else if (sh->launch_state == 3 &&
                   (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT || key == MOS_KEY_OK)) {
            sh->launch_state = 0;
            sh->screen = sh->launch_from;
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_CLOCK:
        clock_key(sh, key);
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
            cfg_commit(sh);
            sh->screen = MOS_SCREEN_APPS;
        }
        return MOS_UI_NONE;
    }

    default:
        return MOS_UI_NONE;
    }
}
