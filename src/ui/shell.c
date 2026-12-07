#include "mos_shell.h"

#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_theme.h"

/* Application shell for a 240x320 panel.
 *
 *   0    status bar (signal + battery), shared with the launcher
 *   46   header band: 24px icon, white title, accent rule
 *   ...  screen body
 *   296  soft keys
 *
 * Screens: HOME (big clock, date, installed-game count), MENU (list of the
 * three entry points), GAMES (the launcher's 3x3 grid), CLOCK (big clock) and
 * SETTINGS (three rows that change the shell immediately). Navigation is one
 * level at a time: Back always returns to the screen that opened the current
 * one, and only Home's Back leaves the OS.
 */
#define FOOTER_H 24
#define ROW_H 46

static const char *const k_app_names[MOS_SHELL_APPS] = {"Games", "Clock", "Settings"};
static const char *const k_app_glyphs[MOS_SHELL_APPS] = {"G", "C", "S"};
static const u16 k_app_tints[MOS_SHELL_APPS] = {MOS_COL_APP0, MOS_COL_APP2, MOS_COL_APP3};

static const char *const k_setting_names[MOS_SHELL_SETTINGS] = {"DATE", "CLOCK", "SECONDS"};

static const char *const k_weekdays[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const k_months[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

/* ------------------------------------------------------------------ time -- */

/* Sakamoto's method; 0 = Sunday. Returns -1 for an out-of-range month. */
static int weekday_of(int y, int m, int d)
{
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 1 || m > 12 || d < 1 || d > 31) {
        return -1;
    }
    if (m < 3) {
        y -= 1;
    }
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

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

    if (sh->clock24) {
        if (sh->show_seconds) {
            return mos_snprintf(out, (size_t)cap, "%02d:%02d:%02d", h, mi, s);
        }
        return mos_snprintf(out, (size_t)cap, "%02d:%02d", h, mi);
    }
    int h12 = h % 12;
    if (h12 == 0) {
        h12 = 12;
    }
    const char *suffix = h < 12 ? " AM" : " PM";
    if (sh->show_seconds) {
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
    const int wd = weekday_of(sh->year, sh->month, sh->day);
    const char *day = wd >= 0 ? k_weekdays[wd] : "---";
    const char *month = (sh->month >= 1 && sh->month <= 12) ? k_months[sh->month - 1] : "---";
    return mos_snprintf(out, (size_t)cap, "%s %d %s %d", day, sh->day, month, sh->year);
}

/* --------------------------------------------------------------- drawing -- */

static void text_shadow(const mos_fb *fb, int x, int y, const char *text, u16 color, int scale)
{
    mos_fb_text(fb, x + 1, y + 1, text, MOS_COL_TEXT_SHADOW, scale);
    mos_fb_text(fb, x, y, text, color, scale);
}

static void text_center(const mos_fb *fb, int y, const char *text, u16 color, int scale)
{
    text_shadow(fb, (fb->width - mos_fb_text_width(text, scale)) / 2, y, text, color, scale);
}

/* Footer soft keys, same geometry as the launcher (S60 app shell, p.82). */
static void draw_footer(const mos_fb *fb, const char *left, const char *right)
{
    const int y = fb->height - FOOTER_H + 7;
    const int half = fb->width / 2;
    if (left != MOS_NULL && left[0] != '\0') {
        text_shadow(fb, (half - mos_fb_text_width(left, 1)) / 2, y, left, MOS_COL_TEXT, 1);
    }
    if (right != MOS_NULL && right[0] != '\0') {
        text_shadow(fb, half + (half - mos_fb_text_width(right, 1)) / 2, y, right, MOS_COL_TEXT,
                    1);
    }
}

static void draw_shell_bg(const mos_fb *fb)
{
    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, MOS_COL_BG, MOS_COL_BG_BOTTOM);
    mos_ui_status_bar(fb);
}

static void draw_home(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);

    char clock[16];
    mos_shell_clock_text(sh, clock, sizeof(clock));
    text_center(fb, 84, clock, MOS_COL_TITLE, 4);

    if (sh->show_date) {
        char date[32];
        mos_shell_date_text(sh, date, sizeof(date));
        text_center(fb, 130, date, MOS_COL_TEXT_DIM, 1);
    }

    mos_fb_fill(fb, 40, 154, fb->width - 80, 1, MOS_COL_PANEL_EDGE);

    char line[32];
    if (sh->games.count > 0) {
        mos_snprintf(line, sizeof(line), "%d %s INSTALLED", sh->games.count,
                     sh->games.count == 1 ? "GAME" : "GAMES");
    } else {
        mos_snprintf(line, sizeof(line), "NO GAMES INSTALLED");
    }
    text_center(fb, 168, line, MOS_COL_TEXT, 1);
    text_center(fb, 196, "PRESS OK FOR THE MENU", MOS_COL_TEXT_FAINT, 1);

    draw_footer(fb, "Menu", "Exit");
}

static void draw_apps(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "MENU", "M", MOS_COL_APP0);

    for (int i = 0; i < MOS_SHELL_APPS; i++) {
        const int y = MOS_UI_HEADER_H + 10 + i * ROW_H;
        const int selected = i == sh->app;
        /* S60 p.32, Figure 23a: the focused list row is a filled bar. */
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, ROW_H - 6, MOS_COL_SEL);
        }
        mos_ui_icon(fb, 14, y + 5, 28, k_app_glyphs[i], k_app_tints[i]);

        const u16 fg = selected ? MOS_COL_STATUS : MOS_COL_TEXT;
        mos_fb_text(fb, 52, y + 7, k_app_names[i], fg, 2);
        if (i == 0) {
            char sub[16];
            mos_snprintf(sub, sizeof(sub), "%d ITEMS", sh->games.count);
            mos_fb_text(fb, 52, y + 25, sub, selected ? MOS_COL_STATUS : MOS_COL_TEXT_FAINT, 1);
        }
    }

    draw_footer(fb, "Open", "Back");
}

static void draw_clock(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "CLOCK", "C", MOS_COL_APP2);

    char clock[16];
    mos_shell_clock_text(sh, clock, sizeof(clock));
    text_center(fb, 92, clock, MOS_COL_TITLE, 4);

    char date[32];
    mos_shell_date_text(sh, date, sizeof(date));
    text_center(fb, 142, date, MOS_COL_TEXT_DIM, 1);

    if (sh->show_seconds) {
        char tick[16];
        mos_snprintf(tick, sizeof(tick), "TICK %02d", wrap(sh->second, 60));
        text_center(fb, 164, tick, MOS_COL_TEXT_FAINT, 1);
    }

    draw_footer(fb, MOS_NULL, "Back");
}

static void setting_value(const mos_shell *sh, int row, char *out, int cap)
{
    switch (row) {
    case 0:
        mos_snprintf(out, (size_t)cap, "%s", sh->show_date ? "ON" : "OFF");
        break;
    case 1:
        mos_snprintf(out, (size_t)cap, "%s", sh->clock24 ? "24 HOUR" : "12 HOUR");
        break;
    default:
        mos_snprintf(out, (size_t)cap, "%s", sh->show_seconds ? "ON" : "OFF");
        break;
    }
}

static void draw_settings(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "SETTINGS", "S", MOS_COL_APP3);

    for (int i = 0; i < MOS_SHELL_SETTINGS; i++) {
        const int y = MOS_UI_HEADER_H + 10 + i * ROW_H;
        const int selected = i == sh->setting;
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, ROW_H - 6, MOS_COL_SEL);
        }
        const u16 fg = selected ? MOS_COL_STATUS : MOS_COL_TEXT;
        mos_fb_text(fb, 16, y + 8, k_setting_names[i], fg, 2);

        char value[16];
        setting_value(sh, i, value, sizeof(value));
        const int vx = fb->width - 16 - mos_fb_text_width(value, 2);
        mos_fb_text(fb, vx, y + 8, value, fg, 2);
    }

    draw_footer(fb, "Change", "Back");
}

/* ---------------------------------------------------------------- input -- */

void mos_shell_init(mos_shell *sh)
{
    mos_memset(sh, 0, sizeof(*sh));
    mos_ui_init(&sh->games);
    /* Inside the shell the grid is a sub-screen, so its right soft key goes
     * back to the menu instead of leaving the OS. */
    sh->games.soft_left = "Options";
    sh->games.soft_right = "Back";

    sh->screen = MOS_SCREEN_HOME;
    sh->show_date = 1;
    sh->clock24 = 1;
    sh->show_seconds = 1;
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
}

int mos_shell_selected_index(const mos_shell *sh)
{
    return mos_ui_selected_index(&sh->games);
}

void mos_shell_draw(const mos_shell *sh, const mos_fb *fb)
{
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
        draw_settings(sh, fb);
        break;
    default:
        draw_home(sh, fb);
        break;
    }
}

static void open_app(mos_shell *sh)
{
    if (sh->app == 0) {
        sh->screen = MOS_SCREEN_GAMES;
    } else if (sh->app == 1) {
        sh->screen = MOS_SCREEN_CLOCK;
    } else {
        sh->setting = 0;
        sh->screen = MOS_SCREEN_SETTINGS;
    }
}

static void flip_setting(mos_shell *sh, int delta)
{
    (void)delta;
    switch (sh->setting) {
    case 0:
        sh->show_date = !sh->show_date;
        break;
    case 1:
        sh->clock24 = !sh->clock24;
        break;
    default:
        sh->show_seconds = !sh->show_seconds;
        break;
    }
}

int mos_shell_handle(mos_shell *sh, int key)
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
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_APPS:
        if (key == MOS_KEY_UP) {
            sh->app = wrap(sh->app - 1, MOS_SHELL_APPS);
        } else if (key == MOS_KEY_DOWN) {
            sh->app = wrap(sh->app + 1, MOS_SHELL_APPS);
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

    case MOS_SCREEN_SETTINGS:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
        } else if (key == MOS_KEY_UP) {
            sh->setting = wrap(sh->setting - 1, MOS_SHELL_SETTINGS);
        } else if (key == MOS_KEY_DOWN) {
            sh->setting = wrap(sh->setting + 1, MOS_SHELL_SETTINGS);
        } else if (key == MOS_KEY_OK || key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT ||
                   key == MOS_KEY_SOFT_LEFT) {
            flip_setting(sh, 1);
        }
        return MOS_UI_NONE;

    default:
        return MOS_UI_NONE;
    }
}
