#include "mos_audio.h"
#include "mos_settings.h"

#include "mos_fb.h"
#include "mos_i18n.h"
#include "mos_launcher.h"
#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_text.h"
#include "mos_theme.h"

/* Settings app: group list -> item list.
 *
 *   status bar + title (58px)    title of the current level
 *   list                         5 groups, or 7 visible rows of a group
 *   soft keys (30px)             and the modal card over a dimmed screen
 *
 * Focus is a filled rounded bar (S60 p.32, Figure 23a) because every level is
 * a list. On/off values are switches, other values are right-aligned in the
 * accent colour and change with LEFT/RIGHT, so a whole group is usable with
 * four keys. Unsupported rows are dimmed and say so instead of faking a value.
 * Model strings stay English keys; the screen shows mos_tr() of them.
 */
#define LIST_TOP (MOS_UI_HEADER_H + 2)
#define GROUP_ROW_H 44
#define ITEM_ROW_H 32
#define ITEM_ROWS 7

static const char *const k_group_names[MOS_SET_GROUPS] = {"DISPLAY", "SOUND", "STORAGE",
                                                          "SECURITY", "SYSTEM"};
static const int k_group_icons[MOS_SET_GROUPS] = {MOS_ICON_DISPLAY, MOS_ICON_SOUND,
                                                  MOS_ICON_STORAGE, MOS_ICON_LOCK, MOS_ICON_INFO};
static const u16 k_group_tints[MOS_SET_GROUPS] = {MOS_COL_APP2, MOS_COL_APP4, MOS_COL_APP6,
                                                  MOS_COL_APP3, MOS_COL_APP5};

/* ------------------------------------------------------------------ utils -- */

static int wrap_index(int value, int limit)
{
    const int r = value % limit;
    return r < 0 ? r + limit : r;
}

/* Greedy word wrap in `font` inside `max_w` pixels, at most `max_lines`,
 * centred on cx. UTF-8 safe: it only ever breaks at spaces. */
static void draw_wrapped(const mos_fb *fb, int cx, int y, int max_w, int max_lines,
                         const char *text, u16 color, const mos_font *font)
{
    char line[96];
    char candidate[96];
    int line_len = 0;
    int drawn = 0;
    const char *p = text;
    const int step = font->height + 2;

    if (text == MOS_NULL || max_lines <= 0) {
        return;
    }
    line[0] = '\0';
    while (*p != '\0' && drawn < max_lines) {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        const char *word = p;
        while (*p != '\0' && *p != ' ') {
            p++;
        }
        const int word_len = (int)(p - word);

        int len = 0;
        for (int i = 0; i < line_len && len < (int)sizeof(candidate) - 1; i++) {
            candidate[len++] = line[i];
        }
        if (len > 0) {
            candidate[len++] = ' ';
        }
        for (int i = 0; i < word_len && len < (int)sizeof(candidate) - 1; i++) {
            candidate[len++] = word[i];
        }
        candidate[len] = '\0';

        if (line_len > 0 && mos_text_width(font, candidate) > max_w) {
            mos_text_center(fb, cx, y + drawn * step, line, color, font);
            drawn++;
            if (drawn >= max_lines) {
                return;
            }
            len = 0;
            for (int i = 0; i < word_len && len < (int)sizeof(candidate) - 1; i++) {
                candidate[len++] = word[i];
            }
            candidate[len] = '\0';
        }
        for (int i = 0; i <= len; i++) {
            line[i] = candidate[i];
        }
        line_len = len;
    }
    if (line_len > 0 && drawn < max_lines) {
        mos_text_center(fb, cx, y + drawn * step, line, color, font);
    }
}

/* --------------------------------------------------------------- groups -- */

static int group_supported_count(int group)
{
    const int count = mos_settings_item_count(group);
    int works = 0;
    for (int i = 0; i < count; i++) {
        if (mos_settings_item_supported(group, i)) {
            works++;
        }
    }
    return works;
}

static void draw_groups(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                        const mos_palette *pal)
{
    mos_ui_header(fb, "Cài đặt", MOS_NULL);

    for (int i = 0; i < MOS_SET_GROUPS; i++) {
        const int y = LIST_TOP + i * GROUP_ROW_H;
        const int selected = i == a->group;
        if (selected) {
            mos_ui_row_focus(fb, 8, y, fb->width - 16, GROUP_ROW_H - 2);
        }
        mos_ui_tile(fb, 16, y + 5, 32, k_group_icons[i], MOS_NULL, k_group_tints[i]);
        mos_text_draw(fb, 60, y + 4, mos_tr(k_group_names[i]), selected ? pal->title : pal->text,
                      MOS_FONT_M);

        char sub[32];
        const int works = group_supported_count(i);
        const int total = mos_settings_item_count(i);
        if (works == 0) {
            mos_snprintf(sub, sizeof(sub), "Chưa hỗ trợ");
        } else {
            mos_snprintf(sub, sizeof(sub), "%d/%d mục dùng được", works, total);
        }
        mos_text_draw(fb, 60, y + 22, sub, selected ? pal->text_dim : pal->text_faint,
                      MOS_FONT_S);
        if (selected) {
            mos_icon_draw(fb, fb->width - 40, y + (GROUP_ROW_H - 2 - MOS_ICON_SIZE) / 2,
                          MOS_ICON_CHEVRON, pal->text_dim);
        }
    }

    mos_ui_softkeys(fb, MOS_NULL, "Mở", "Quay lại");
    (void)cfg;
}

/* ---------------------------------------------------------------- items -- */

static void ensure_item_visible(mos_settings_app *a, int count)
{
    if (a->top > a->item) {
        a->top = a->item;
    } else if (a->item >= a->top + ITEM_ROWS) {
        a->top = a->item - ITEM_ROWS + 1;
    }
    const int max_top = count > ITEM_ROWS ? count - ITEM_ROWS : 0;
    if (a->top > max_top) {
        a->top = max_top;
    }
    if (a->top < 0) {
        a->top = 0;
    }
}

static int is_switch_value(const char *value)
{
    return mos_strcmp(value, "ON") == 0 || mos_strcmp(value, "OFF") == 0;
}

static void draw_items(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                       const mos_palette *pal)
{
    const int group = a->group;
    const int count = mos_settings_item_count(group);
    const mos_font *name_font = cfg->font ? MOS_FONT_L : MOS_FONT_M;
    mos_ui_header(fb, mos_tr(k_group_names[group]), MOS_NULL);

    for (int i = a->top; i < a->top + ITEM_ROWS && i < count; i++) {
        const int y = LIST_TOP + (i - a->top) * ITEM_ROW_H;
        const int selected = i == a->item;
        const int supported = mos_settings_item_supported(group, i);
        if (selected) {
            mos_ui_row_focus(fb, 8, y, fb->width - 16, ITEM_ROW_H - 2);
        }

        char value[20];
        mos_settings_item_value(cfg, group, i, value, sizeof(value));
        const int right = fb->width - 18;
        int value_w = 0;

        if (supported && is_switch_value(value)) {
            mos_ui_switch(fb, right - 30, y + (ITEM_ROW_H - 2 - 16) / 2, value[1] == 'N');
            value_w = 30;
        } else if (value[0] != '\0') {
            const char *shown = supported ? mos_tr(value) : "Chưa có";
            char fitted[32];
            mos_text_fit(MOS_FONT_S, shown, 96, fitted, sizeof(fitted));
            value_w = mos_text_width(MOS_FONT_S, fitted);
            const u16 vfg = supported ? (selected ? pal->sel_edge : pal->accent) : pal->text_faint;
            mos_text_right(fb, right, y + (ITEM_ROW_H - 2 - mos_font_s.height) / 2, fitted, vfg,
                           MOS_FONT_S);
        } else if (selected) {
            mos_icon_draw(fb, right - MOS_ICON_SIZE + 4, y + (ITEM_ROW_H - 2 - MOS_ICON_SIZE) / 2,
                          MOS_ICON_CHEVRON, pal->text_dim);
            value_w = MOS_ICON_SIZE;
        }

        char name[48];
        const mos_font *nf = name_font;
        const int name_max = right - value_w - 10 - 20;
        if (mos_text_width(nf, mos_tr(mos_settings_item_name(group, i))) > name_max) {
            nf = MOS_FONT_M;
        }
        mos_text_fit(nf, mos_tr(mos_settings_item_name(group, i)), name_max, name, sizeof(name));
        const u16 fg = selected ? pal->title : (supported ? pal->text : pal->text_faint);
        mos_text_draw(fb, 20, y + (ITEM_ROW_H - 2 - nf->height) / 2, name, fg, nf);
    }

    /* Scroll track, same language as the menu. */
    if (count > ITEM_ROWS) {
        const int track_y = LIST_TOP + 2;
        const int track_h = ITEM_ROWS * ITEM_ROW_H - 6;
        int th = track_h * ITEM_ROWS / count;
        if (th < 14) {
            th = 14;
        }
        const int ty = track_y + (track_h - th) * a->top / (count - ITEM_ROWS);
        mos_fb_round(fb, fb->width - 5, track_y, 3, track_h, 1, pal->panel_edge, 200);
        mos_fb_round(fb, fb->width - 5, ty, 3, th, 1, pal->text_dim, 256);
    }

    mos_ui_softkeys(fb, "Đổi", "Chọn", "Quay lại");
}

/* ---------------------------------------------------------------- editor -- */

static void draw_editor(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                        const mos_palette *pal)
{
    mos_ui_header(fb, "Tên máy", MOS_NULL);

    const int x = 12;
    const int y = 74;
    const int w = fb->width - 24;
    const int h = 60;
    mos_fb_round(fb, x, y, w, h, 16, pal->panel, 230);
    mos_fb_round_ring(fb, x, y, w, h, 16, 2, pal->accent);

    const int ty = y + (h - mos_font_l.height) / 2;
    const int text_w = mos_text_draw(fb, x + 16, ty, a->edit, pal->title, MOS_FONT_L);
    /* Caret right after the last character. */
    mos_fb_round(fb, x + 16 + text_w + 2, ty + 3, 2, mos_font_l.height - 6, 1, pal->accent, 256);

    mos_text_center(fb, fb->width / 2, y + h + 18, "Phím số: bấm nhiều lần để đổi chữ",
                    pal->text_dim, MOS_FONT_S);
    mos_text_center(fb, fb->width / 2, y + h + 36, "* xoá   ·   OK lưu   ·   Quay lại huỷ",
                    pal->text_faint, MOS_FONT_S);

    mos_ui_softkeys(fb, "Xoá", "Lưu", "Huỷ");
    (void)cfg;
}

/* ---------------------------------------------------------------- notice -- */

static void draw_notice(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                        const mos_palette *pal)
{
    const int w = 212;
    const int h = 160;
    const int x = (fb->width - w) / 2;
    const int y = 80;
    const int cx = fb->width / 2;

    mos_ui_dim(fb);
    mos_ui_card(fb, x, y, w, h);

    if (a->confirm) {
        mos_text_center(fb, cx, y + 18, "Đặt lại cài đặt?", pal->title, MOS_FONT_M);
        draw_wrapped(fb, cx, y + 44, w - 32, 2, "Mọi giá trị sẽ trở về mặc định.",
                     pal->text_dim, MOS_FONT_S);

        const int by = y + h - 50;
        for (int i = 0; i < 2; i++) {
            const int bx = x + 16 + i * 94;
            const int on = (i == 0) == (a->confirm_yes != 0);
            if (on) {
                mos_fb_round(fb, bx, by, 86, 32, 16, i == 0 ? MOS_COL_WARN : pal->accent, 256);
            } else {
                mos_fb_round_ring(fb, bx, by, 86, 32, 16, 1, pal->panel_edge);
            }
            mos_text_center(fb, bx + 43, by + (32 - mos_font_m.height) / 2,
                            i == 0 ? "Đặt lại" : "Huỷ", on ? MOS_COL_TITLE : pal->text,
                            MOS_FONT_M);
        }
        return;
    }

    const int supported =
        mos_settings_item_supported(a->group, a->item) && a->group != MOS_SET_GROUP_SYSTEM;
    const int system = a->group == MOS_SET_GROUP_SYSTEM;
    const char *name = mos_tr(mos_settings_item_name(a->group, a->item));

    if (system || supported) {
        char value[20];
        mos_settings_item_value(cfg, a->group, a->item, value, sizeof(value));
        mos_ui_tile(fb, cx - 18, y + 16, 36, MOS_ICON_INFO, MOS_NULL, k_group_tints[a->group]);
        mos_text_center(fb, cx, y + 60, name, pal->text_dim, MOS_FONT_S);
        draw_wrapped(fb, cx, y + 80, w - 28, 2, mos_tr(value), pal->title, MOS_FONT_L);
        const char *hint = mos_settings_item_hint(a->group, a->item);
        if (hint[0] != '\0') {
            draw_wrapped(fb, cx, y + 110, w - 28, 2, mos_tr(hint), pal->text_faint, MOS_FONT_S);
        }
    } else {
        mos_ui_tile(fb, cx - 18, y + 16, 36, MOS_ICON_LOCK, MOS_NULL, MOS_COL_WARN);
        mos_text_center(fb, cx, y + 60, name, pal->title, MOS_FONT_M);
        mos_text_center(fb, cx, y + 80, "Chưa hỗ trợ", MOS_COL_WARN, MOS_FONT_S);
        draw_wrapped(fb, cx, y + 100, w - 28, 3, mos_tr(mos_settings_item_hint(a->group, a->item)),
                     pal->text_dim, MOS_FONT_S);
    }
    mos_text_center(fb, cx, y + h - 22, "Nhấn phím bất kỳ", pal->text_faint, MOS_FONT_S);
}

/* ---------------------------------------------------------------- public -- */

void mos_settings_app_init(mos_settings_app *a)
{
    if (a == MOS_NULL) {
        return;
    }
    mos_memset(a, 0, sizeof(*a));
    a->level = MOS_SET_LEVEL_GROUPS;
}

void mos_settings_app_open(mos_settings_app *a)
{
    if (a == MOS_NULL) {
        return;
    }
    a->level = MOS_SET_LEVEL_GROUPS;
    a->group = 0;
    a->item = 0;
    a->top = 0;
    a->notice = 0;
    a->confirm = 0;
    a->confirm_yes = 0;
    a->edit_key = 0;
}

void mos_settings_app_draw(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb)
{
    if (a == MOS_NULL || cfg == MOS_NULL || fb == MOS_NULL) {
        return;
    }
    const mos_palette *pal = mos_settings_palette(cfg->theme);
    mos_ui_set_palette(pal);
    mos_ui_set_wallpaper(cfg->wallpaper);

    mos_ui_wallpaper(fb);
    mos_ui_status_bar(fb);

    if (a->level == MOS_SET_LEVEL_EDIT) {
        draw_editor(a, cfg, fb, pal);
    } else if (a->level == MOS_SET_LEVEL_ITEMS) {
        draw_items(a, cfg, fb, pal);
    } else {
        draw_groups(a, cfg, fb, pal);
    }

    if (a->notice) {
        draw_notice(a, cfg, fb, pal);
    }
}

/* ------------------------------------------------------------- item logic -- */

/* LEFT/RIGHT and OK on a value row. Returns 1 when a value changed. */
static int change_value(mos_settings *cfg, int group, int item, int dir)
{
    if (group == MOS_SET_GROUP_SOUND && item == 0) {
        /* The volume lives in the mixer; the shell remembers it. It stops at
         * both ends, and a note lets the user hear the new level. */
        const int was = mos_audio_level();
        mos_audio_set_level(was + dir);
        if (mos_audio_level() == was) {
            return 0;
        }
        mos_audio_tone(1047, 90, 160, MOS_WAVE_TRIANGLE);
        return 1;
    }
    if (group != MOS_SET_GROUP_DISPLAY) {
        return 0;
    }
    switch (item) {
    case 0:
        cfg->wallpaper = (u8)wrap_index((int)cfg->wallpaper + dir, MOS_SET_WALLPAPERS);
        return 1;
    case 1:
        cfg->theme = (u8)wrap_index((int)cfg->theme + dir, MOS_SET_THEMES);
        return 1;
    case 2:
        cfg->font = (u8)!cfg->font;
        return 1;
    case 3:
        cfg->show_clock = (u8)!cfg->show_clock;
        return 1;
    case 4:
        cfg->show_date = (u8)!cfg->show_date;
        return 1;
    case 5:
        cfg->clock24 = (u8)!cfg->clock24;
        return 1;
    case 6:
        cfg->show_seconds = (u8)!cfg->show_seconds;
        return 1;
    default:
        return 0;
    }
}

static int activate(mos_settings_app *a, mos_settings *cfg)
{
    if (!mos_settings_item_supported(a->group, a->item)) {
        a->notice = 1;
        a->confirm = 0;
        return MOS_SET_NONE;
    }
    if (a->group == MOS_SET_GROUP_SYSTEM) {
        if (a->item == 0) {
            mos_strlcpy(a->edit, cfg->name, sizeof(a->edit));
            a->edit_len = (int)mos_strlen(a->edit);
            a->edit_key = 0;
            a->level = MOS_SET_LEVEL_EDIT;
            return MOS_SET_NONE;
        }
        if (a->item == 4) {
            a->notice = 1;
            a->confirm = 1;
            a->confirm_yes = 0;
            return MOS_SET_NONE;
        }
        /* OS VERSION / HARDWARE / SETTINGS STORE: show the detail. */
        a->notice = 1;
        a->confirm = 0;
        return MOS_SET_NONE;
    }
    return change_value(cfg, a->group, a->item, 1) ? MOS_SET_CHANGED : MOS_SET_NONE;
}

static void editor_key(mos_settings_app *a, mos_settings *cfg, int key)
{
    static const char *const letters[10] = {" ", ".-_", "ABC", "DEF", "GHI",
                                           "JKL", "MNO", "PQRS", "TUV", "WXYZ"};

    if (key == MOS_KEY_OK) {
        if (a->edit_len > 0) {
            a->edit[a->edit_len] = '\0';
            mos_strlcpy(cfg->name, a->edit, sizeof(cfg->name));
        }
        a->level = MOS_SET_LEVEL_ITEMS;
        a->edit_key = 0;
        return;
    }
    if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
        a->level = MOS_SET_LEVEL_ITEMS;
        a->edit_key = 0;
        return;
    }
    if (key == MOS_KEY_STAR || key == MOS_KEY_SOFT_LEFT) {
        if (a->edit_len > 0) {
            a->edit_len--;
            a->edit[a->edit_len] = '\0';
        }
        a->edit_key = 0;
        return;
    }
    if (key < MOS_KEY_0 || key > MOS_KEY_9) {
        return;
    }
    const int digit = key - MOS_KEY_0;
    const char *group = letters[digit];
    const int n = (int)mos_strlen(group);
    if (n == 0) {
        return;
    }

    /* Multi-tap: pressing the same key again advances the last letter. */
    int replaced = 0;
    if (a->edit_len > 0 && a->edit_key == digit) {
        const char last = a->edit[a->edit_len - 1];
        for (int i = 0; i < n; i++) {
            if (group[i] == last) {
                a->edit[a->edit_len - 1] = group[(i + 1) % n];
                replaced = 1;
                break;
            }
        }
    }
    if (!replaced && a->edit_len < MOS_SET_NAME_LEN - 1) {
        a->edit[a->edit_len++] = group[0];
        a->edit[a->edit_len] = '\0';
    }
    a->edit_key = digit;
}

/* ---------------------------------------------------------------- key API -- */

int mos_settings_app_key(mos_settings_app *a, mos_settings *cfg, int key)
{
    if (a == MOS_NULL || cfg == MOS_NULL) {
        return MOS_SET_NONE;
    }

    /* Modal note owns every key until it is dismissed. */
    if (a->notice) {
        if (a->confirm) {
            if (key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT || key == MOS_KEY_UP ||
                key == MOS_KEY_DOWN) {
                a->confirm_yes = !a->confirm_yes;
            } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT) {
                const int yes = a->confirm_yes;
                a->notice = 0;
                a->confirm = 0;
                if (yes) {
                    mos_settings_reset(cfg);
                    return MOS_SET_CHANGED;
                }
            } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
                a->notice = 0;
                a->confirm = 0;
            }
        } else {
            a->notice = 0;
        }
        return MOS_SET_NONE;
    }

    if (a->level == MOS_SET_LEVEL_EDIT) {
        editor_key(a, cfg, key);
        return MOS_SET_NONE;
    }

    if (a->level == MOS_SET_LEVEL_GROUPS) {
        if (key == MOS_KEY_UP || key == MOS_KEY_DOWN) {
            const int dir = key == MOS_KEY_UP ? -1 : 1;
            a->group = wrap_index(a->group + dir, MOS_SET_GROUPS);
        } else if (key == MOS_KEY_OK || key == MOS_KEY_SOFT_LEFT || key == MOS_KEY_RIGHT) {
            a->level = MOS_SET_LEVEL_ITEMS;
            a->item = 0;
            a->top = 0;
            a->edit_key = 0;
        } else if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            return MOS_SET_BACK;
        }
        return MOS_SET_NONE;
    }

    const int count = mos_settings_item_count(a->group);
    if (count <= 0) {
        a->level = MOS_SET_LEVEL_GROUPS;
        return MOS_SET_NONE;
    }

    if (key == MOS_KEY_UP || key == MOS_KEY_DOWN) {
        const int dir = key == MOS_KEY_UP ? -1 : 1;
        a->item = wrap_index(a->item + dir, count);
        ensure_item_visible(a, count);
        return MOS_SET_NONE;
    }
    if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
        a->level = MOS_SET_LEVEL_GROUPS;
        return MOS_SET_NONE;
    }
    if (key == MOS_KEY_OK) {
        return activate(a, cfg);
    }
    if (key == MOS_KEY_LEFT || key == MOS_KEY_RIGHT || key == MOS_KEY_SOFT_LEFT) {
        if (!mos_settings_item_supported(a->group, a->item)) {
            a->notice = 1;
            a->confirm = 0;
            return MOS_SET_NONE;
        }
        if (a->group == MOS_SET_GROUP_SYSTEM) {
            return MOS_SET_NONE; /* name/version/... are not spin values */
        }
        const int dir = key == MOS_KEY_LEFT ? -1 : 1;
        return change_value(cfg, a->group, a->item, dir) ? MOS_SET_CHANGED : MOS_SET_NONE;
    }
    return MOS_SET_NONE;
}
