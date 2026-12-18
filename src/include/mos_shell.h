/* MasstelOS - application shell: home screen, menu, clock and settings.
 *
 * The shell owns one mos_launcher (the games grid) and the screens around it,
 * so a single key handler drives the whole OS:
 *
 *   HOME --OK--> MENU --OK--> GAMES (grid) / CLOCK / SETTINGS
 *          <-Back--         <-Back--
 *
 * SETTINGS is its own app (src/ui/settings.c) working on the mos_settings in
 * this struct: theme, wallpaper, font size, clock options and the device name
 * really change what the shell draws; the rows the platform cannot support say
 * so instead of pretending.
 *
 * Layout follows the same S60 rules as the launcher: a frame for the focused
 * grid item, a filled bar for the focused list row, soft keys in the footer.
 * No platform calls happen here, so host tests can drive every screen.
 */
#ifndef MOS_SHELL_H
#define MOS_SHELL_H

#include "mos_apps.h"
#include "mos_fb.h"
#include "mos_image.h"
#include "mos_launcher.h"
#include "mos_settings.h"

enum {
    MOS_SCREEN_HOME = 0,
    MOS_SCREEN_APPS,
    MOS_SCREEN_GAMES,
    MOS_SCREEN_CLOCK,
    MOS_SCREEN_SETTINGS,
    MOS_SCREEN_CALC,
    MOS_SCREEN_CALENDAR,
    MOS_SCREEN_STOPWATCH,
    MOS_SCREEN_CONVERTER
};

/* Apps in the menu. */
#define MOS_SHELL_APPS 7
/* The menu is a grid of icon buttons, Nokia S30+ style: 3 columns, 3 rows
 * visible; it scrolls by whole rows when there are more apps than cells. */
#define MOS_SHELL_GRID_COLS 3
#define MOS_SHELL_GRID_ROWS 3

typedef struct {
    mos_launcher games;
    int screen;
    /* Focused app in the menu grid, and the first app of its top visible row
     * (the grid scrolls by rows when it has more apps than cells). */
    int app;
    int app_top;
    /* State of the built-in apps. */
    mos_calc calc;
    mos_cal cal;
    mos_stopwatch stopwatch;
    mos_conv conv;
    /* 1 while the calendar follows the clock (cleared when the user browses
     * to another day). */
    int cal_today;
    /* System settings, loaded in mos_shell_init and owned here so every screen
     * reads one copy. Saving happens when the Settings app is left. */
    mos_settings cfg;
    mos_settings_app setapp;
    /* Time source. Stays 0 when the platform has no clock (the ARM payload
     * today), so the UI shows "--:--" instead of inventing a time. */
    int time_valid;
    int year, month, day;
    int hour, minute, second;
    /* App open/close transition. anim_phase: 0 none, 1 pending (a transition
     * was just made, the next animated draw starts it), 2 running. dir: 1 open
     * (menu -> app), 2 close (app -> menu). The icon centre is where the app
     * zooms from / collapses to. Only animated draws (mos_shell_draw_anim) use
     * these; mos_shell_draw ignores them, so the host and tests are unchanged. */
    int anim_phase;
    int anim_dir;
    int anim_from_screen;
    int anim_to_screen;
    u32 anim_start_ms;
    int anim_icon_cx, anim_icon_cy;
} mos_shell;

void mos_shell_init(mos_shell *sh);
void mos_shell_set_games(mos_shell *sh, const mos_image *img);
/* Appends one more game entry; same contract as mos_ui_add_name. */
int mos_shell_add_name(mos_shell *sh, const char *name);
/* Feeds the wall clock. Call it every frame from a platform that has one. */
void mos_shell_set_time(mos_shell *sh, int year, int month, int day, int hour, int minute,
                        int second);
void mos_shell_draw(const mos_shell *sh, const mos_fb *fb);

/* Draws the shell, playing an app open/close transition when one is pending or
 * running (see the anim_* fields). Returns 1 while a transition is still in
 * progress and the caller should keep drawing frames, 0 once the screen is
 * static. Platforms with a frame loop (web, ARM) call this; a one-shot caller
 * can keep using mos_shell_draw. now_ms is a free-running millisecond clock. */
int mos_shell_draw_anim(mos_shell *sh, const mos_fb *fb, u32 now_ms);

/* Duration of the open/close transition. */
#define MOS_SHELL_ANIM_MS 220u
/* Returns MOS_UI_PLAY when the selected game should start, MOS_UI_EXIT only
 * from the home screen. */
int mos_shell_handle(mos_shell *sh, int key);
int mos_shell_selected_index(const mos_shell *sh);

/* Formatted strings, shared by the drawing code and the tests.
 * clock: "09:05" (24h) / "9:05 PM" (12h), plus ":03" when seconds are on;
 *        "--:--" before a time source is set.
 * date:  "MON 7 DEC 2026"; "--" without a time source.
 * Both return the number of characters written, like snprintf. */
int mos_shell_clock_text(const mos_shell *sh, char *out, int cap);
int mos_shell_date_text(const mos_shell *sh, char *out, int cap);

#endif /* MOS_SHELL_H */
