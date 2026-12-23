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
#include "mos_player.h"
#include "mos_sd.h"
#include "mos_settings.h"
#include "mos_snake.h"
#include "mos_store.h"
#include "mos_time.h"

enum {
    MOS_SCREEN_HOME = 0,
    MOS_SCREEN_APPS,
    MOS_SCREEN_GAMES,
    MOS_SCREEN_CLOCK,
    MOS_SCREEN_SETTINGS,
    MOS_SCREEN_CALC,
    MOS_SCREEN_CALENDAR,
    MOS_SCREEN_STOPWATCH,
    MOS_SCREEN_CONVERTER,
    MOS_SCREEN_FILES,   /* File manager: only reachable with a memory card */
    MOS_SCREEN_TORCH,   /* Đèn pin */
    MOS_SCREEN_RING,    /* the alarm is ringing */
    MOS_SCREEN_SNAKE,   /* Rắn săn mồi, opened from Games */
    MOS_SCREEN_PLAYER,  /* Nghe nhạc: a music file of the card */
    MOS_SCREEN_LOADING, /* a .vxp from the card is being loaded / failed */
    MOS_SCREEN_DIAG     /* Chẩn đoán: what the platform reports, then its log */
};

/* Apps in the menu without a memory card. With a card, "Quản lý tệp" (File
 * manager) is shown too, just before Settings, so the menu has
 * MOS_SHELL_APPS_MAX buttons. */
#define MOS_SHELL_APPS 8
#define MOS_SHELL_APPS_MAX 9
/* File manager layers over the file list. */
enum {
    MOS_FILES_LIST = 0,
    MOS_FILES_MENU,     /* Options: Mở, Đổi tên, Đổi định dạng, Xoá */
    MOS_FILES_CONFIRM,  /* "Xoá tệp?" Không / Có */
    MOS_FILES_EDIT,     /* name editor */
    MOS_FILES_TYPES     /* file type list */
};
#define MOS_SHELL_FILE_ACTIONS 4
/* Types offered by "Đổi định dạng", then "Khác..." to type one. */
#define MOS_SHELL_FILE_TYPES 7
/* Multi-tap: a second tap on the same key within this time changes the letter
 * just typed instead of adding one. */
#define MOS_SHELL_TAP_MS 1000u
/* VXP games launched from the card that get a shortcut in Games. */
#define MOS_SHELL_SHORTCUTS 32
/* The loading screen stays up at least this long, so it is seen even when the
 * card is fast. */
#define MOS_SHELL_LOADING_MIN_MS 700u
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
    /* Which transition (MOS_ANIM_*). Every kind but ZOOM works on two whole
     * frames: what the screen showed when the key came (the frame buffer is
     * taken as it is) and the new screen, limited to the rectangle where they
     * differ (anim_rx/ry/rw/rh). A key during one of those ends it at once and
     * is handled; only ZOOM swallows keys while it runs. anim_glide_from is
     * the menu button the highlight leaves (GLIDE). */
    int anim_kind;
    int anim_rx, anim_ry, anim_rw, anim_rh;
    int anim_glide_from;
    /* File manager: focused file and first visible row (among the files the
     * user sees, hidden '.' files excluded). */
    int files_sel;
    int files_top;
    /* What the File manager shows over its list (MOS_FILES_*): the Options
     * list, the delete confirmation, the name editor or the type list.
     * files_menu is the focused row of the Options or type list; files_yes
     * is 1 when "Có" is focused in the confirmation. */
    int files_mode;
    int files_menu;
    int files_yes;
    char files_target[MOS_SD_NAME_LEN];
    /* Name editor (multi-tap on the number keys). edit_ext is 1 when the
     * extension itself is being typed ("Khác..." in the type list). edit_case:
     * 0 abc, 1 ABC, 2 123. edit_key is the digit of the letter still open for
     * more taps (-1 none), until edit_ms + MOS_SHELL_TAP_MS. */
    int edit_ext;
    char edit[MOS_SD_NAME_LEN];
    int edit_len;
    int edit_key;
    int edit_case;
    u32 edit_ms;
    /* A short note drawn over the current screen ("cannot open this type")
     * until toast_until (ms). */
    const char *toast;
    u32 toast_until;
    /* Game launch (see mos_shell_launch_pending). launch_state: 0 idle,
     * 1 loading, 2 the game is running, 3 failed (launch_error says why). */
    int launch_state;
    int launch_from;
    int launch_percent;
    u32 launch_start_ms;
    char launch_file[MOS_SD_NAME_LEN];
    char launch_label[MOS_IMAGE_NAME_LEN];
    char launch_error[64];
    /* Games = the image's games, then the shortcuts: launcher entries
     * [games_base, games_base + shortcuts) open shortcut_file[i] from the card.
     * Shortcuts live in MOS_SD_SHORTCUTS on the card and leave with it. */
    const mos_image *img;
    int games_base;
    int shortcuts;
    char shortcut_file[MOS_SHELL_SHORTCUTS][MOS_SD_NAME_LEN];
    char shortcut_label[MOS_SHELL_SHORTCUTS][MOS_IMAGE_NAME_LEN];
    /* Diagnostics: first visible (wrapped) row, and the screen it was opened
     * from, which Back returns to. */
    int diag_top;
    int diag_from;
    /* Torch: wanted state, level 1..15, SOS pattern running, what the LED
     * shows right now (SOS blinks it), and whether the platform refused. */
    int torch_on;
    int torch_level;
    int torch_sos;
    int torch_lit;
    int torch_err;
    u32 torch_sos_start;
    /* Clock app: 0 the face, 1 the alarm editor, 2 the time editor. The
     * editors work on clock_edit; edit_field is the focused field and
     * clock_typed how many digits were typed into it. */
    int clock_mode;
    int edit_field;
    int clock_typed;
    mos_datetime clock_edit;
    /* Alarm (remembered on the card, mos_store.h). alarm_last is the minute (mos_datetime_minutes)
     * it last rang, so it rings once; snooze_at a minute to ring again or -1.
     * While ringing, ring_from is the screen to go back to. */
    int alarm_on;
    int alarm_hour, alarm_minute;
    s32 alarm_last;
    s32 snooze_at;
    int ringing;
    int ring_from;
    u32 ring_start;
    int ring_vibe;
    int ring_phase;
    int ring_note;      /* last alarm note played */
    /* Music: plays only while its screen is open. */
    mos_player player;
    u32 player_vol_ms;  /* the volume was changed then; 0 = not shown */
    int player_ended;   /* the end of this file was seen: once on to the next */
    /* Snake: the game, and its place in the Games list (after the image's
     * games, before the card shortcuts). */
    mos_snake snake;
    int snake_index;    /* -1 when the list was already full */
    int image_games;    /* entries 0..image_games-1 come from games.img */
    /* What was last read from or offered to the store, so that only changes
     * are written, and whether the store refused it (no card, read-only): then
     * it is offered again when a card comes. */
    mos_state stored;
    int state_unsaved;
    u8 cfg_stored[MOS_SET_BLOB_LEN];
    int cfg_unsaved;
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

/* Transitions (anim_kind):
 *   ZOOM   app opens from / closes to its menu button (anim_dir 1 / 2)
 *   RISE   the new picture comes up from below and fades in: Home -> menu,
 *          a pop-up opening (File manager layers, Games options and info,
 *          Settings notes)
 *   SINK   the old picture goes down and fades out: menu -> Home, a pop-up
 *          closing
 *   PUSH_L / PUSH_R  the new picture pushes the old one out sideways:
 *          Settings going in (L) and back (R), Calendar to the next (L) or
 *          previous (R) month
 *   FADE   cross-fade: to and from the loading screen, File manager layers
 *          that replace one another, the menu scrolling a row
 *   GLIDE  the menu highlight slides from one button to the next */
enum {
    MOS_ANIM_ZOOM = 0,
    MOS_ANIM_RISE,
    MOS_ANIM_SINK,
    MOS_ANIM_PUSH_L,
    MOS_ANIM_PUSH_R,
    MOS_ANIM_FADE,
    MOS_ANIM_GLIDE
};
#define MOS_SHELL_RISE_MS 180u
#define MOS_SHELL_PUSH_MS 200u
#define MOS_SHELL_FADE_MS 160u
#define MOS_SHELL_GLIDE_MS 110u
/* How far a RISE / SINK picture travels; Home <-> menu travels further. */
#define MOS_SHELL_RISE_PX 24
#define MOS_SHELL_RISE_HOME_PX 64
/* Returns MOS_UI_PLAY when the selected game should start, MOS_UI_EXIT only
 * from the home screen. */
int mos_shell_handle(mos_shell *sh, int key);
int mos_shell_selected_index(const mos_shell *sh);

/* Apps currently in the menu (MOS_SHELL_APPS, plus File manager with a card). */
int mos_shell_app_count(void);

/* The card was inserted or removed, or its files changed: re-reads the alarm,
 * the Snake record and the shortcuts from it and rebuilds Games (image games + shortcuts). A platform
 * that also adds its own entries with mos_shell_add_name must add them again
 * after this call. */
void mos_shell_sd_changed(mos_shell *sh);
/* The platform's settings store appeared (the phone keeps it on the card):
 * Settings changed while there was none are written to it, otherwise what it
 * holds is loaded. */
void mos_shell_store_changed(mos_shell *sh);

/* Launching a .vxp from the card. The shell owns the screens; the platform
 * owns the file and the runtime:
 *   1. While mos_shell_launch_pending() returns 1 (copying the card file name
 *      into name), the platform reads that file, reporting
 *      mos_shell_launch_progress(percent of bytes read). If pending turns 0
 *      the user cancelled: drop the partial read.
 *   2. Once it has the whole file and mos_shell_launch_ready() is 1, it opens
 *      and starts the game, then reports mos_shell_launch_result(): ok with the
 *      game's own name (or NULL to use the file name) - this also creates the
 *      shortcut in Games - or not ok with a short reason for the error screen.
 *   3. When the game ends, mos_shell_game_ended() returns to the screen the
 *      game was opened from (File manager or Games). */
int mos_shell_launch_pending(const mos_shell *sh, char *name, int cap);
void mos_shell_launch_progress(mos_shell *sh, int percent);
int mos_shell_launch_ready(const mos_shell *sh);
void mos_shell_launch_result(mos_shell *sh, int ok, const char *label_or_reason);
void mos_shell_game_ended(mos_shell *sh);
/* Starts the loading screen for a card file, as OK in the File manager does.
 * Returns 0 if there is no card or no such file. */
int mos_shell_open_vxp(mos_shell *sh, const char *file);

/* Power key (MOS_KEY_POWER / MOS_KEY_POWER_LONG, see mos_pwrkey.h):
 *   short  back to the home screen from anywhere in the shell, closing
 *          pop-ups, cancelling a load and saving Settings on the way, as the
 *          red key does on a Nokia
 *   hold   the Diagnostics screen (Chẩn đoán)
 * Diagnostics shows lines from the platform: line(i) writes line i into out
 * and returns 1, or returns 0 past the last one. Long lines wrap. Up/Down
 * scroll a row, Left/Right a page, the left soft key jumps to the end (the
 * newest log lines), Back returns. Without a source the screen says so. */
typedef int (*mos_diag_fn)(int line, char *out, int cap);
void mos_shell_set_diag(mos_diag_fn fn);
/* Keys on the Diagnostics screen go to the platform first (digits, for
 * actions such as re-reading the card); it returns 1 when it used the key. */
typedef int (*mos_diag_key_fn)(int key);
void mos_shell_set_diag_key(mos_diag_key_fn fn);
#define MOS_SHELL_DIAG_LINE 96

/* Clock app (Đồng hồ): the left soft key opens the alarm editor, OK the time
 * editor when the platform can set the clock (mos_plat->time_set), else OK
 * leaves as before. Editors: Left/Right pick a field, Up/Down change it,
 * digits type it (two per field, then the next field), OK saves, Back
 * cancels; in the alarm editor the left soft key turns the alarm off.
 * When the alarm minute comes (checked in mos_shell_set_time) the ringing
 * screen opens over whatever was showing: the vibrator pulses through
 * mos_plat->vibrate_set (MOS_SHELL_VIBE_ON_MS on, _OFF_MS off), OK, the
 * left soft key, Back or the power key stop it, the right soft key snoozes
 * MOS_SHELL_SNOOZE_MIN minutes, and it stops by itself after
 * MOS_SHELL_RING_MS. */
#define MOS_SHELL_SNOOZE_MIN 5
#define MOS_SHELL_RING_MS 60000u
#define MOS_SHELL_VIBE_ON_MS 700u
#define MOS_SHELL_VIBE_OFF_MS 500u

/* Torch app (Đèn pin): OK switches the torch, Left/Right set the level
 * (1..15), the left soft key or 0 starts/stops SOS (... --- ... at
 * MOS_SHELL_SOS_UNIT_MS a dot). The torch stays as set when the app is
 * left; the status bar shows it. The LED goes through mos_plat->torch_set. */
#define MOS_SHELL_TORCH_LEVEL 8
#define MOS_SHELL_SOS_UNIT_MS 200u

/* Games list: the image's games, then "Rắn săn mồi" (built in), then one
 * entry per card shortcut. In Snake, Back pauses and returns to Games; the
 * game also pauses whenever its screen is left. */
#define MOS_SHELL_SNAKE_NAME "Rắn săn mồi"

/* Timed work outside drawing: the SOS blink, the alarm's vibration and the
 * Snake's steps. Call it often (every loop pass
 * or frame) with a millisecond clock. Returns 1 when the screen changed and
 * should be drawn again. */
int mos_shell_tick(mos_shell *sh, u32 now_ms);

/* 1 while the shell draws something that changes by itself (loading dots, a
 * note timing out, the editor's open letter): keep redrawing every frame. */
int mos_shell_needs_frames(const mos_shell *sh);

/* A short note over the current screen for 2 s. text must stay valid (a
 * string literal). _active is 1 while it shows, so a platform keeps
 * redrawing until it is gone. */
void mos_shell_toast(mos_shell *sh, const char *text);
int mos_shell_toast_active(const mos_shell *sh);

/* Display name for a game file: "Tank_City_240x320.vxp" -> "Tank City". */
void mos_shell_game_label(const char *file, char *out, int cap);

/* Formatted strings, shared by the drawing code and the tests.
 * clock: "09:05" (24h) / "9:05 PM" (12h), plus ":03" when seconds are on;
 *        "--:--" before a time source is set.
 * date:  "MON 7 DEC 2026"; "--" without a time source.
 * Both return the number of characters written, like snprintf. */
int mos_shell_clock_text(const mos_shell *sh, char *out, int cap);
int mos_shell_date_text(const mos_shell *sh, char *out, int cap);

#endif /* MOS_SHELL_H */
