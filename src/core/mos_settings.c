#include "mos_settings.h"

#include "mos_audio.h"
#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_theme.h"

/* Settings model: defaults, palettes, the on-disk blob and the item table.
 * No drawing here (that is src/ui/settings.c) and no hardware assumption: the
 * only platform contact is the optional settings_read/settings_write pair.
 */

/* ------------------------------------------------------------------ names -- */

static const char *const k_wallpaper_names[MOS_SET_WALLPAPERS] = {"DUSK", "GRID", "BANDS",
                                                                  "PLAIN"};
static const char *const k_theme_names[MOS_SET_THEMES] = {"S60 BLUE", "AMBER", "MINT", "MONO"};

const char *mos_settings_wallpaper_name(int wallpaper)
{
    if (wallpaper < 0 || wallpaper >= MOS_SET_WALLPAPERS) {
        return k_wallpaper_names[0];
    }
    return k_wallpaper_names[wallpaper];
}

const char *mos_settings_theme_name(int theme)
{
    if (theme < 0 || theme >= MOS_SET_THEMES) {
        return k_theme_names[0];
    }
    return k_theme_names[theme];
}

/* --------------------------------------------------------------- palettes -- */

/* Theme 0 is the compile-time palette from mos_theme.h, so tests that name
 * MOS_COL_* see the same colours the UI draws. The other themes are
 * hand-picked 565 values with the same roles (see mos_theme.h). */
static const mos_palette k_palettes[MOS_SET_THEMES] = {
    {MOS_COL_BG, MOS_COL_BG_BOTTOM, MOS_COL_STATUS, MOS_COL_TITLE, MOS_COL_TEXT,
     MOS_COL_TEXT_DIM, MOS_COL_TEXT_FAINT, MOS_COL_PANEL, MOS_COL_PANEL_EDGE, MOS_COL_ACCENT,
     MOS_COL_SEL, MOS_COL_SEL_EDGE},
    /* AMBER: warm brown night, honey accent. */
    {MOS_RGB565(46, 28, 14), MOS_RGB565(12, 7, 3), MOS_RGB565(10, 6, 2),
     MOS_RGB565(255, 255, 255), MOS_RGB565(255, 244, 230), MOS_RGB565(218, 194, 165),
     MOS_RGB565(154, 132, 104), MOS_RGB565(58, 39, 22), MOS_RGB565(86, 60, 34),
     MOS_RGB565(255, 181, 71), MOS_RGB565(92, 62, 28), MOS_RGB565(255, 200, 112)},
    /* MINT: deep green-teal, mint accent. */
    {MOS_RGB565(12, 44, 38), MOS_RGB565(3, 16, 13), MOS_RGB565(2, 10, 8),
     MOS_RGB565(255, 255, 255), MOS_RGB565(233, 251, 245), MOS_RGB565(166, 211, 198),
     MOS_RGB565(107, 151, 139), MOS_RGB565(18, 58, 51), MOS_RGB565(30, 82, 72),
     MOS_RGB565(61, 220, 151), MOS_RGB565(22, 86, 68), MOS_RGB565(106, 240, 182)},
    /* MONO: graphite, white accent. */
    {MOS_RGB565(34, 34, 40), MOS_RGB565(8, 8, 10), MOS_RGB565(5, 5, 6),
     MOS_RGB565(255, 255, 255), MOS_RGB565(242, 242, 244), MOS_RGB565(180, 180, 188),
     MOS_RGB565(122, 122, 132), MOS_RGB565(44, 44, 50), MOS_RGB565(62, 62, 70),
     MOS_RGB565(232, 232, 238), MOS_RGB565(64, 64, 74), MOS_RGB565(250, 250, 255)},
};

const mos_palette *mos_settings_palette(int theme)
{
    if (theme < 0 || theme >= MOS_SET_THEMES) {
        theme = 0;
    }
    return &k_palettes[theme];
}

/* --------------------------------------------------------------- defaults -- */

void mos_settings_defaults(mos_settings *s)
{
    if (s == MOS_NULL) {
        return;
    }
    mos_memset(s, 0, sizeof(*s));
    s->wallpaper = 0;
    s->theme = 0;
    s->font = 0;
    s->show_clock = 1;
    s->show_date = 1;
    s->clock24 = 1;
    s->show_seconds = 1;
    mos_strlcpy(s->name, "MASSTEL 215", sizeof(s->name));
}

void mos_settings_reset(mos_settings *s)
{
    mos_settings_defaults(s);
}

int mos_settings_label_scale(const mos_settings *s)
{
    return (s != MOS_NULL && s->font) ? 3 : 2;
}

/* ------------------------------------------------------------------ blob -- */

static u8 name_byte(const mos_settings *s, int i)
{
    /* Always NUL-terminated inside the 16-byte field. */
    const char *name = s->name;
    for (int n = 0; n < MOS_SET_NAME_LEN; n++) {
        if (name[n] == '\0') {
            return 0;
        }
        if (n == i) {
            return (u8)name[n];
        }
    }
    return 0;
}

int mos_settings_encode(const mos_settings *s, u8 *out, int cap)
{
    if (s == MOS_NULL || out == MOS_NULL || cap < MOS_SET_BLOB_LEN) {
        return 0;
    }
    mos_memset(out, 0, (size_t)MOS_SET_BLOB_LEN);
    out[0] = 'M';
    out[1] = 'S';
    out[2] = 'S';
    out[3] = 'T';
    out[4] = 1; /* format version */
    out[5] = s->wallpaper;
    out[6] = s->theme;
    out[7] = s->font;
    out[8] = s->show_clock;
    out[9] = s->show_date;
    out[10] = s->clock24;
    out[11] = s->show_seconds;
    for (int i = 0; i < MOS_SET_NAME_LEN; i++) {
        out[12 + i] = name_byte(s, i);
    }
    u8 sum = 0;
    for (int i = 0; i < MOS_SET_BLOB_LEN - 1; i++) {
        sum = (u8)(sum + out[i]);
    }
    out[MOS_SET_BLOB_LEN - 1] = sum;
    return MOS_SET_BLOB_LEN;
}

int mos_settings_decode(mos_settings *s, const u8 *src, int len)
{
    if (s == MOS_NULL || src == MOS_NULL || len < MOS_SET_BLOB_LEN) {
        return 0;
    }
    if (src[0] != 'M' || src[1] != 'S' || src[2] != 'S' || src[3] != 'T' || src[4] != 1) {
        return 0;
    }
    u8 sum = 0;
    for (int i = 0; i < MOS_SET_BLOB_LEN - 1; i++) {
        sum = (u8)(sum + src[i]);
    }
    if (sum != src[MOS_SET_BLOB_LEN - 1]) {
        return 0;
    }
    /* Range check before touching the caller's values. */
    if (src[5] >= MOS_SET_WALLPAPERS || src[6] >= MOS_SET_THEMES || src[7] > 1) {
        return 0;
    }
    for (int i = 8; i <= 11; i++) {
        if (src[i] > 1) {
            return 0;
        }
    }
    if (src[12] == 0) {
        return 0; /* an empty device name is not a name */
    }

    mos_settings out;
    mos_settings_defaults(&out);
    out.wallpaper = src[5];
    out.theme = src[6];
    out.font = src[7];
    out.show_clock = src[8];
    out.show_date = src[9];
    out.clock24 = src[10];
    out.show_seconds = src[11];
    for (int i = 0; i < MOS_SET_NAME_LEN - 1; i++) {
        out.name[i] = (char)src[12 + i];
        if (out.name[i] == '\0') {
            break;
        }
    }
    out.name[MOS_SET_NAME_LEN - 1] = '\0';
    /* Field by field: a whole-struct assignment makes the compiler emit
     * __aeabi_memcpy, which the freestanding ARM payload does not provide. */
    s->wallpaper = out.wallpaper;
    s->theme = out.theme;
    s->font = out.font;
    s->show_clock = out.show_clock;
    s->show_date = out.show_date;
    s->clock24 = out.clock24;
    s->show_seconds = out.show_seconds;
    for (int i = 0; i < MOS_SET_NAME_LEN; i++) {
        s->name[i] = out.name[i];
    }
    return 1;
}

int mos_settings_persistent(void)
{
    return mos_plat != MOS_NULL && mos_plat->settings_write != MOS_NULL &&
           mos_plat->settings_read != MOS_NULL;
}

int mos_settings_load(mos_settings *s)
{
    mos_settings_defaults(s);
    if (s == MOS_NULL || mos_plat == MOS_NULL || mos_plat->settings_read == MOS_NULL) {
        return 0;
    }
    u8 blob[MOS_SET_BLOB_LEN];
    const int got = mos_plat->settings_read(blob, (int)sizeof(blob));
    if (got <= 0) {
        return 0;
    }
    return mos_settings_decode(s, blob, got);
}

int mos_settings_save(const mos_settings *s)
{
    if (s == MOS_NULL || mos_plat == MOS_NULL || mos_plat->settings_write == MOS_NULL) {
        return 0;
    }
    u8 blob[MOS_SET_BLOB_LEN];
    const int len = mos_settings_encode(s, blob, (int)sizeof(blob));
    if (len <= 0) {
        return 0;
    }
    return mos_plat->settings_write(blob, len) == len;
}

/* ------------------------------------------------------------ item table -- */

static const char *const k_display_items[] = {
    "WALLPAPER", "THEME", "FONT SIZE", "CLOCK", "DATE", "HOUR FORMAT", "SECONDS",
    "BRIGHTNESS", "SCREEN TIMEOUT"};
static const char *const k_sound_items[] = {"VOLUME",     "RING VOLUME",  "NOTIFY VOLUME",
                                           "RINGTONE",   "NOTIFY SOUND", "SILENT MODE"};
static const char *const k_storage_items[] = {"INTERNAL", "AVAILABLE", "USED", "MEMORY CARD"};
static const char *const k_security_items[] = {"DEVICE LOCK", "PIN CODE", "AUTO LOCK"};
static const char *const k_system_items[] = {"DEVICE NAME", "OS VERSION", "HARDWARE",
                                             "SETTINGS STORE", "RESET"};

static const char *const *items_of(int group, int *count)
{
    switch (group) {
    case MOS_SET_GROUP_DISPLAY:
        *count = (int)(sizeof(k_display_items) / sizeof(k_display_items[0]));
        return k_display_items;
    case MOS_SET_GROUP_SOUND:
        *count = (int)(sizeof(k_sound_items) / sizeof(k_sound_items[0]));
        return k_sound_items;
    case MOS_SET_GROUP_STORAGE:
        *count = (int)(sizeof(k_storage_items) / sizeof(k_storage_items[0]));
        return k_storage_items;
    case MOS_SET_GROUP_SECURITY:
        *count = (int)(sizeof(k_security_items) / sizeof(k_security_items[0]));
        return k_security_items;
    case MOS_SET_GROUP_SYSTEM:
        *count = (int)(sizeof(k_system_items) / sizeof(k_system_items[0]));
        return k_system_items;
    default:
        *count = 0;
        return MOS_NULL;
    }
}

int mos_settings_item_count(int group)
{
    int count = 0;
    (void)items_of(group, &count);
    return count;
}

const char *mos_settings_item_name(int group, int item)
{
    int count = 0;
    const char *const *table = items_of(group, &count);
    if (table == MOS_NULL || item < 0 || item >= count) {
        return "";
    }
    return table[item];
}

int mos_settings_item_supported(int group, int item)
{
    if (mos_settings_item_name(group, item)[0] == '\0') {
        return 0;
    }
    switch (group) {
    case MOS_SET_GROUP_DISPLAY:
        return item < 7; /* brightness and timeout have no platform hook */
    case MOS_SET_GROUP_SOUND:
        return item == 0 && mos_audio_output(); /* the volume, where there is a speaker */
    case MOS_SET_GROUP_SYSTEM:
        return 1; /* name, version, hardware, store and reset all work */
    default:
        return 0; /* audio, storage figures, lock: no driver in the platform */
    }
}

const char *mos_settings_item_hint(int group, int item)
{
    switch (group) {
    case MOS_SET_GROUP_DISPLAY:
        if (item == 7) {
            return "NO BACKLIGHT CONTROL IN THE PLATFORM";
        }
        if (item == 8) {
            return "NO IDLE TIMER IN THE PLATFORM";
        }
        return "";
    case MOS_SET_GROUP_SOUND:
        return mos_audio_output() ? "NOT IN THE OS YET: USE VOLUME"
                                  : "NO AUDIO DRIVER (board.Audio) YET";
    case MOS_SET_GROUP_STORAGE:
        return "NO FLASH OR FILESYSTEM DRIVER YET";
    case MOS_SET_GROUP_SECURITY:
        return "NO LOCK SCREEN OR SECURE STORE YET";
    case MOS_SET_GROUP_SYSTEM:
        if (item == 3 && !mos_settings_persistent()) {
            return "NO STORE HOOK: VALUES LIVE IN RAM";
        }
        return "";
    default:
        return "";
    }
}

static void bool_text(int value, char *out, int cap)
{
    mos_snprintf(out, (size_t)cap, "%s", value ? "ON" : "OFF");
}

void mos_settings_item_value(const mos_settings *cfg, int group, int item, char *out, int cap)
{
    if (out == MOS_NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (cfg == MOS_NULL) {
        return;
    }
    if (!mos_settings_item_supported(group, item)) {
        mos_snprintf(out, (size_t)cap, "N/A");
        return;
    }

    switch (group) {
    case MOS_SET_GROUP_DISPLAY:
        switch (item) {
        case 0:
            mos_snprintf(out, (size_t)cap, "%s", mos_settings_wallpaper_name(cfg->wallpaper));
            break;
        case 1:
            mos_snprintf(out, (size_t)cap, "%s", mos_settings_theme_name(cfg->theme));
            break;
        case 2:
            mos_snprintf(out, (size_t)cap, "%s", cfg->font ? "LARGE" : "NORMAL");
            break;
        case 3:
            bool_text(cfg->show_clock, out, cap);
            break;
        case 4:
            bool_text(cfg->show_date, out, cap);
            break;
        case 5:
            mos_snprintf(out, (size_t)cap, "%s", cfg->clock24 ? "24 HOUR" : "12 HOUR");
            break;
        default:
            bool_text(cfg->show_seconds, out, cap);
            break;
        }
        break;

    case MOS_SET_GROUP_SOUND:
        if (mos_audio_level() == 0) {
            mos_snprintf(out, (size_t)cap, "OFF");
        } else {
            mos_snprintf(out, (size_t)cap, "%d", mos_audio_level());
        }
        break;

    case MOS_SET_GROUP_SYSTEM:
        switch (item) {
        case 0:
            mos_snprintf(out, (size_t)cap, "%s", cfg->name);
            break;
        case 1:
            mos_snprintf(out, (size_t)cap, "%s", MOS_OS_VERSION);
            break;
        case 2:
            mos_snprintf(out, (size_t)cap, "%s", MOS_OS_HARDWARE);
            break;
        case 3:
            mos_snprintf(out, (size_t)cap, "%s",
                         mos_settings_persistent() ? "SAVED" : "RAM ONLY");
            break;
        default:
            break; /* RESET is an action, it has no value */
        }
        break;

    default:
        break;
    }
}
