#include "mos_shell.h"

#include "mos_apps.h"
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
 * built-in apps, scrolling), GAMES (the launcher's 3x3 grid), CLOCK, CALC,
 * CALENDAR, STOPWATCH, CONVERTER and SETTINGS. Navigation is one level at a
 * time: Back returns to the screen that opened the current one, and only the
 * home screen's Back leaves the OS.
 */
#define FOOTER_H 24
#define ROW_H 40
#define LIST_TOP (MOS_UI_HEADER_H + 8)

static const char *const k_app_names[MOS_SHELL_APPS] = {"Games",  "Calculator", "Calendar",
                                                        "Timer",  "Units",      "Clock",
                                                        "Settings"};
static const char *const k_app_glyphs[MOS_SHELL_APPS] = {"G", "M", "D", "T", "U", "C", "S"};
static const u16 k_app_tints[MOS_SHELL_APPS] = {MOS_COL_APP0, MOS_COL_APP6, MOS_COL_APP4,
                                                MOS_COL_APP5, MOS_COL_APP8, MOS_COL_APP2,
                                                MOS_COL_APP3};

static const char *const k_setting_names[MOS_SHELL_SETTINGS] = {"DATE", "CLOCK", "SECONDS"};

static const char *const k_weekdays[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const k_day_initials[7] = {"S", "M", "T", "W", "T", "F", "S"};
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

static void text_shadow(const mos_fb *fb, int x, int y, const char *text, u16 color, int scale)
{
    mos_fb_text(fb, x + 1, y + 1, text, MOS_COL_TEXT_SHADOW, scale);
    mos_fb_text(fb, x, y, text, color, scale);
}

static void text_center(const mos_fb *fb, int y, const char *text, u16 color, int scale)
{
    text_shadow(fb, (fb->width - mos_fb_text_width(text, scale)) / 2, y, text, color, scale);
}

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

/* The menu scrolls instead of paging, like the launcher grid. */
static void ensure_app_visible(mos_shell *sh)
{
    if (sh->app < sh->app_top) {
        sh->app_top = sh->app;
    } else if (sh->app >= sh->app_top + MOS_SHELL_APPS_ROWS) {
        sh->app_top = sh->app - MOS_SHELL_APPS_ROWS + 1;
    }
    if (sh->app_top > MOS_SHELL_APPS - MOS_SHELL_APPS_ROWS) {
        sh->app_top = MOS_SHELL_APPS - MOS_SHELL_APPS_ROWS;
    }
    if (sh->app_top < 0) {
        sh->app_top = 0;
    }
}

static void draw_apps(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "MENU", "M", MOS_COL_APP0);

    const int last = sh->app_top + MOS_SHELL_APPS_ROWS;
    for (int i = sh->app_top; i < last && i < MOS_SHELL_APPS; i++) {
        const int y = LIST_TOP + (i - sh->app_top) * ROW_H;
        const int selected = i == sh->app;
        /* S60 p.32, Figure 23a: the focused list row is a filled bar. */
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, ROW_H - 6, MOS_COL_SEL);
        }
        mos_ui_icon(fb, 14, y + 4, 28, k_app_glyphs[i], k_app_tints[i]);
        const u16 fg = selected ? MOS_COL_STATUS : MOS_COL_TEXT;
        mos_fb_text(fb, 52, y + 6, k_app_names[i], fg, 2);
        if (i == 0) {
            char sub[16];
            mos_snprintf(sub, sizeof(sub), "%d ITEMS", sh->games.count);
            mos_fb_text(fb, 52, y + 24, sub, selected ? MOS_COL_STATUS : MOS_COL_TEXT_FAINT, 1);
        }
    }

    /* Scroll indicators: an arrow on the side that still has rows. */
    if (sh->app_top > 0) {
        mos_fb_fill(fb, fb->width - 10, LIST_TOP - 4, 6, 2, MOS_COL_TEXT_FAINT);
    }
    if (last < MOS_SHELL_APPS) {
        mos_fb_fill(fb, fb->width - 10, LIST_TOP + MOS_SHELL_APPS_ROWS * ROW_H - 6, 6, 2,
                    MOS_COL_TEXT_FAINT);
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

static void draw_calc(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "CALC", "M", MOS_COL_APP6);

    mos_fb_fill(fb, 12, 62, fb->width - 24, 44, MOS_COL_PANEL);
    mos_fb_frame(fb, 12, 62, fb->width - 24, 44, MOS_COL_PANEL_EDGE);

    char text[16];
    mos_calc_text(&sh->calc, text, sizeof(text));
    const int width = mos_fb_text_width(text, 3);
    mos_fb_text(fb, fb->width - 24 - width, 62 + 12, text, MOS_COL_TEXT, 3);

    text_center(fb, 128, "UP +  DOWN -  LEFT *  RIGHT /", MOS_COL_TEXT_DIM, 1);
    text_center(fb, 146, "OK OR # =   *  CLEARS", MOS_COL_TEXT_FAINT, 1);

    if (sh->calc.op != 0) {
        char pending[24];
        mos_snprintf(pending, sizeof(pending), "%ld %c", sh->calc.acc, sh->calc.op);
        text_center(fb, 176, pending, MOS_COL_TEXT_DIM, 1);
    }

    draw_footer(fb, "Clear", "Back");
}

static void draw_calendar(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "CALENDAR", "D", MOS_COL_APP4);

    char month[24];
    mos_cal_month_text(&sh->cal, month, sizeof(month));
    text_center(fb, 54, month, MOS_COL_TEXT, 2);

    const int cell_w = 32;
    const int left = (fb->width - cell_w * 7) / 2;
    for (int i = 0; i < 7; i++) {
        mos_fb_text(fb, left + i * cell_w + cell_w / 2 - mos_fb_text_width(k_day_initials[i], 1) / 2,
                    78, k_day_initials[i], MOS_COL_TEXT_FAINT, 1);
    }

    const int first = mos_app_weekday(sh->cal.year, sh->cal.month, 1);
    const int days = mos_app_days_in_month(sh->cal.year, sh->cal.month);
    if (first < 0 || days <= 0) {
        draw_footer(fb, "Today", "Back");
        return;
    }
    for (int d = 1; d <= days; d++) {
        const int index = first + d - 1;
        const int row = index / 7;
        const int col = index % 7;
        const int x = left + col * cell_w;
        const int y = 90 + row * 28;
        char label[4];
        mos_snprintf(label, sizeof(label), "%d", d);
        const int scale = 2;
        const int w = mos_fb_text_width(label, scale);
        if (d == sh->cal.day) {
            mos_fb_fill(fb, x + 2, y - 2, cell_w - 4, 24, MOS_COL_SEL);
            mos_fb_text(fb, x + (cell_w - w) / 2, y + 2, label, MOS_COL_STATUS, scale);
        } else {
            mos_fb_text(fb, x + (cell_w - w) / 2, y + 2, label, MOS_COL_TEXT, scale);
        }
    }

    draw_footer(fb, "Today", "Back");
}

static void draw_stopwatch(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "TIMER", "T", MOS_COL_APP5);

    char text[16];
    mos_stopwatch_text(mos_stopwatch_elapsed(&sh->stopwatch, now_ms()), text, sizeof(text));
    text_center(fb, 96, text, MOS_COL_TITLE, 4);

    text_center(fb, 140, sh->stopwatch.running ? "RUNNING" : "STOPPED",
                sh->stopwatch.running ? MOS_COL_OK : MOS_COL_TEXT_DIM, 1);
    text_center(fb, 176, "OK = START / STOP", MOS_COL_TEXT_FAINT, 1);

    draw_footer(fb, "Reset", "Back");
}

static void draw_converter(const mos_shell *sh, const mos_fb *fb)
{
    draw_shell_bg(fb);
    mos_ui_header(fb, "UNITS", "U", MOS_COL_APP8);

    static const char *const titles[MOS_CONV_MODES] = {"CM TO IN", "KG TO LB", "C TO F"};
    const int mode = sh->conv.mode % MOS_CONV_MODES;
    text_center(fb, 60, titles[mode], MOS_COL_TEXT_DIM, 1);

    char from[24];
    char to[24];
    mos_conv_text(&sh->conv, from, sizeof(from), to, sizeof(to));
    text_center(fb, 88, from, MOS_COL_TEXT, 3);

    mos_fb_fill(fb, 40, 130, fb->width - 80, 1, MOS_COL_PANEL_EDGE);

    text_center(fb, 146, to, MOS_COL_ACCENT, 3);

    text_center(fb, 200, "LEFT / RIGHT CHANGES PAIR", MOS_COL_TEXT_FAINT, 1);

    draw_footer(fb, "Clear", "Back");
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
        const int y = LIST_TOP + i * ROW_H;
        const int selected = i == sh->setting;
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, ROW_H - 6, MOS_COL_SEL);
        }
        const u16 fg = selected ? MOS_COL_STATUS : MOS_COL_TEXT;
        mos_fb_text(fb, 16, y + 6, k_setting_names[i], fg, 2);

        char value[16];
        setting_value(sh, i, value, sizeof(value));
        const int vx = fb->width - 16 - mos_fb_text_width(value, 2);
        mos_fb_text(fb, vx, y + 6, value, fg, 2);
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
        sh->setting = 0;
        sh->screen = MOS_SCREEN_SETTINGS;
        break;
    }
}

static void flip_setting(mos_shell *sh)
{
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
            sh->app_top = 0;
        }
        return MOS_UI_NONE;

    case MOS_SCREEN_APPS:
        if (key == MOS_KEY_UP) {
            sh->app = wrap(sh->app - 1, MOS_SHELL_APPS);
            ensure_app_visible(sh);
        } else if (key == MOS_KEY_DOWN) {
            sh->app = wrap(sh->app + 1, MOS_SHELL_APPS);
            ensure_app_visible(sh);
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

    case MOS_SCREEN_SETTINGS:
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            sh->screen = MOS_SCREEN_APPS;
        } else if (key == MOS_KEY_UP) {
            sh->setting = wrap(sh->setting - 1, MOS_SHELL_SETTINGS);
        } else if (key == MOS_KEY_DOWN) {
            sh->setting = wrap(sh->setting + 1, MOS_SHELL_SETTINGS);
        } else if (key == MOS_KEY_OK || key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT ||
                   key == MOS_KEY_SOFT_LEFT) {
            flip_setting(sh);
        }
        return MOS_UI_NONE;

    default:
        return MOS_UI_NONE;
    }
}
