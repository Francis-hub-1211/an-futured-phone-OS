/* MasstelOS - home screen / game launcher UI.
 *
 * Pure drawing + input state, no platform calls, so tests can drive it and dump
 * frames. The visual language: dark navy shell, S60 title band, 5x7 caps type,
 * a frame around the focused grid item (S60 p.32) and a filled bar for the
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
#define MOS_UI_HEADER_H 46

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

/* Drawing pieces shared with the shell screens (src/ui/shell.c). */
/* Palette used by the launcher and the shared header/status bar. NULL restores
 * the built-in S60 navy; the shell sets the theme palette once per frame. */
void mos_ui_set_palette(const mos_palette *pal);
void mos_ui_status_bar(const mos_fb *fb);
void mos_ui_header(const mos_fb *fb, const char *title, const char *glyph, u16 tint);
void mos_ui_icon(const mos_fb *fb, int x, int y, int size, const char *name, u16 accent);

int mos_ui_handle(mos_launcher *ui, int key);
int mos_ui_selected_index(const mos_launcher *ui);

#endif /* MOS_LAUNCHER_H */
