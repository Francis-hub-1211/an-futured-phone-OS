/* MasstelOS - home screen / game launcher UI.
 *
 * Pure drawing + input state, no platform calls, so tests can drive it and dump
 * frames. The visual language: dark wallpaper with soft glows, Inter text,
 * rounded tiles, a ring around the focused grid item (S60 p.32) and a filled bar for the
 * focused row of the Options list. Designed for 240x320 at scale 1 and 2.
 */
#ifndef MOS_LAUNCHER_H
#define MOS_LAUNCHER_H

#include "mos_fb.h"
#include "mos_image.h"
#include "mos_settings.h"

/* Room for the built-in image entries plus every .jar found on the SD card. */
#define MOS_LAUNCHER_MAX_GAMES 128
/* S60 main menu: a 3x3 icon grid, one page of nine applications. */
#define MOS_LAUNCHER_COLS 3
#define MOS_LAUNCHER_ROWS 3
#define MOS_LAUNCHER_PAGE (MOS_LAUNCHER_COLS * MOS_LAUNCHER_ROWS)
/* Height of the status bar plus the title band, shared with the shell screens. */
#define MOS_UI_STATUS_H 22
#define MOS_UI_HEADER_H 58
/* Soft-key bar at the bottom of every screen. */
#define MOS_UI_FOOTER_H 30

typedef struct {
    char names[MOS_LAUNCHER_MAX_GAMES][MOS_IMAGE_NAME_LEN];
    u32 blob_offset[MOS_LAUNCHER_MAX_GAMES];
    u32 blob_size[MOS_LAUNCHER_MAX_GAMES];
    int count;
    int selected;
    /* First item of the top visible row, so it is always a multiple of
     * MOS_LAUNCHER_COLS: the grid scrolls, it does not page (S60 p.34). */
    int top;
    /* Options pop-up list (S60 p.37) and its modal info panel. */
    int menu_open;
    int menu_index;
    int info_open;
    /* Footer soft-key labels; NULL falls back to "Options" / "Exit". The shell
     * swaps the right one for "Back" while the grid is a sub-screen. */
    const char *soft_left;
    const char *soft_right;
} mos_launcher;

enum {
    MOS_UI_NONE = 0,
    MOS_UI_PLAY,  /* OK pressed: caller should run the selected blob */
    MOS_UI_EXIT   /* BACK / right soft key */
};

void mos_ui_init(mos_launcher *ui);
void mos_ui_set_games(mos_launcher *ui, const mos_image *img);
/* Appends one more entry (used for .jar games found on the card). Returns the
 * new index, or -1 when the menu is full. The caller keeps the path. */
int mos_ui_add_name(mos_launcher *ui, const char *name);
void mos_ui_draw(const mos_launcher *ui, const mos_fb *fb);
void mos_ui_draw_splash(const mos_fb *fb, int progress_percent);

/* Drawing pieces shared with the shell and settings screens. */

/* Palette used by the launcher and the shared pieces below. NULL restores the
 * built-in theme 0; the shell sets the theme palette once per frame. */
void mos_ui_set_palette(const mos_palette *pal);
const mos_palette *mos_ui_palette(void);
/* Wallpaper style (mos_settings.wallpaper) and the status-bar clock text
 * ("18:57"; NULL or "" hides it). Both are set by the shell once per frame. */
void mos_ui_set_wallpaper(int style);
void mos_ui_set_status_time(const char *text);
/* Battery shown in the status bar: percent 0..100, or -1 when the platform
 * cannot read it (the icon keeps its plain look). charging adds a bolt. */
void mos_ui_set_battery(int percent, int charging);
/* 1 shows a small torch in the status bar (the LED is lit). */
void mos_ui_set_torch(int lit);
/* 1 shows a bell in the status bar (an alarm or a snooze is set). */
void mos_ui_set_alarm(int on);

void mos_ui_wallpaper(const mos_fb *fb);
void mos_ui_status_bar(const mos_fb *fb);
/* Screen title (big, left) with an optional small note on the right. */
void mos_ui_header(const mos_fb *fb, const char *title, const char *note);
/* Soft-key labels; any may be NULL. The centre one is the OK action. */
void mos_ui_softkeys(const mos_fb *fb, const char *left, const char *center, const char *right);
/* Rounded gradient tile with a white line icon (MOS_ICON_*), or with the first
 * letter of `letter` when icon < 0. */
void mos_ui_tile(const mos_fb *fb, int x, int y, int size, int icon, const char *letter, u16 tint);
/* Focused list row: a rounded bar in the palette's selection colour. */
void mos_ui_row_focus(const mos_fb *fb, int x, int y, int w, int h);
/* Darkens the whole frame behind a dialog. */
void mos_ui_dim(const mos_fb *fb);
/* Rounded dialog card. */
void mos_ui_card(const mos_fb *fb, int x, int y, int w, int h);
/* On/off switch, 30x16, top-left at (x, y). */
void mos_ui_switch(const mos_fb *fb, int x, int y, int on);

int mos_ui_handle(mos_launcher *ui, int key);
int mos_ui_selected_index(const mos_launcher *ui);

#endif /* MOS_LAUNCHER_H */
