/* MasstelOS - system settings: the shared configuration every screen reads.
 *
 * One small struct holds the values the shell and the launcher honour, plus a
 * compact 29-byte blob so the values survive a reboot. There is no filesystem
 * on the phone yet, so persistence goes through two optional mos_platform
 * hooks (settings_read / settings_write). A platform that has neither keeps the
 * values in RAM for the session and says so in Settings > System.
 *
 * What is real today: wallpaper, theme, font size, clock/date/24h/seconds,
 * device name, reset. What is not: brightness, screen timeout, audio, storage
 * figures, device lock/PIN - the platform has no hook for them, so Settings
 * shows them as NOT SUPPORTED instead of pretending. See docs/SETTINGS.md.
 */
#ifndef MOS_SETTINGS_H
#define MOS_SETTINGS_H

#include "mos_fb.h"
#include "mos_types.h"

/* Version strings shown in Settings > System. Keep the splash in sync. */
#define MOS_OS_NAME "MASSTELOS"
#define MOS_OS_VERSION "0.2"
#define MOS_OS_HARDWARE "UMS9117 240X320"

#define MOS_SET_NAME_LEN 16
#define MOS_SET_WALLPAPERS 4
#define MOS_SET_THEMES 4

/* RGB565 palette used by every shell screen. Theme 0 reproduces the original
 * S60 navy from mos_theme.h, so a fresh install looks unchanged. */
typedef struct {
    u16 bg;
    u16 bg_bottom;
    u16 status;
    u16 title;
    u16 text;
    u16 text_dim;
    u16 text_faint;
    u16 panel;
    u16 panel_edge;
    u16 accent;
    u16 sel;
    u16 sel_edge;
} mos_palette;

const mos_palette *mos_settings_palette(int theme);
const char *mos_settings_theme_name(int theme);
const char *mos_settings_wallpaper_name(int wallpaper);

typedef struct {
    u8 wallpaper; /* MOS_SET_WALLPAPERS styles, see mos_settings_wallpaper_name */
    u8 theme;     /* MOS_SET_THEMES palettes */
    u8 font;      /* 0 = normal, 1 = large list labels */
    u8 show_clock;
    u8 show_date;
    u8 clock24;
    u8 show_seconds;
    char name[MOS_SET_NAME_LEN];
} mos_settings;

void mos_settings_defaults(mos_settings *s);
/* Same as defaults; kept as its own name because the UI resets on purpose. */
void mos_settings_reset(mos_settings *s);

/* Compact blob: "MSST", version 1, the values, one checksum byte. Returns the
 * bytes written, or 0 when the buffer is too small. */
#define MOS_SET_BLOB_LEN 29
int mos_settings_encode(const mos_settings *s, u8 *out, int cap);
/* Returns 1 when the blob is intact and every value is in range. On 0 the
 * caller's struct is untouched. */
int mos_settings_decode(mos_settings *s, const u8 *src, int len);

/* Load via mos_plat->settings_read; silently keeps the defaults when the
 * platform has no store or the blob is damaged. Returns 1 when loaded. */
int mos_settings_load(mos_settings *s);
int mos_settings_save(const mos_settings *s);
/* 1 when the platform declares a settings store. */
int mos_settings_persistent(void);

/* List-label text scale for the current font setting (2 normal, 3 large). */
int mos_settings_label_scale(const mos_settings *s);

/* ------------------------------------------------------------- Settings UI --
 * Groups top to bottom, then the items of one group.
 */
enum {
    MOS_SET_GROUP_DISPLAY = 0,
    MOS_SET_GROUP_SOUND,
    MOS_SET_GROUP_STORAGE,
    MOS_SET_GROUP_SECURITY,
    MOS_SET_GROUP_SYSTEM,
    MOS_SET_GROUPS
};

enum { MOS_SET_LEVEL_GROUPS = 0, MOS_SET_LEVEL_ITEMS, MOS_SET_LEVEL_EDIT };

/* Return values of mos_settings_app_key. */
enum {
    MOS_SET_NONE = 0,
    MOS_SET_CHANGED, /* a value changed: redraw */
    MOS_SET_BACK     /* Back from the group list: leave the app and save */
};

typedef struct {
    int level;
    int group;
    int item;
    int top; /* first visible item row (the list scrolls) */
    /* Modal note: an unsupported row's explanation, or the reset question. */
    int notice;
    int confirm; /* the notice is the reset confirmation */
    int confirm_yes;
    /* Device-name editor. */
    char edit[MOS_SET_NAME_LEN];
    int edit_len;
    int edit_key; /* last multi-tap key, 0 = none */
} mos_settings_app;

void mos_settings_app_init(mos_settings_app *a);
void mos_settings_app_open(mos_settings_app *a);
void mos_settings_app_draw(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb);
int mos_settings_app_key(mos_settings_app *a, mos_settings *cfg, int key);

/* Item table, shared by the drawing code and the tests. */
int mos_settings_item_count(int group);
int mos_settings_item_supported(int group, int item);
const char *mos_settings_item_name(int group, int item);
const char *mos_settings_item_hint(int group, int item);
/* Current value as shown in the right column ("ON", "DUSK", "0.2", "N/A"). */
void mos_settings_item_value(const mos_settings *cfg, int group, int item, char *out, int cap);

#endif /* MOS_SETTINGS_H */
