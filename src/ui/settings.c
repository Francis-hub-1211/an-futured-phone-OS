#include "mos_settings.h"

#include "mos_fb.h"
#include "mos_launcher.h"
#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_string.h"
#include "mos_theme.h"

/* Settings app: group list -> item list, S60-style.
 *
 *   status bar / header (46px)   title of the current level
 *   list                         5 groups, or 7 visible rows of a group
 *   soft keys (24px)             Open/Change + Back, and the modal note
 *
 * Focus is a filled bar (S60 p.32, Figure 23a) because every level is a list.
 * Values are right-aligned in the item list and changed with LEFT/RIGHT, so a
 * whole group is usable with four keys. Unsupported rows are dimmed and show
 * what is missing instead of a fake value.
 */
#define FOOTER_H 24
#define LIST_TOP (MOS_UI_HEADER_H + 6)
#define GROUP_ROW_H 42
#define ITEM_ROW_H 34
#define ITEM_ROWS 7

static const char *const k_group_names[MOS_SET_GROUPS] = {"DISPLAY", "SOUND", "STORAGE",
                                                          "SECURITY", "SYSTEM"};
static const char *const k_group_glyphs[MOS_SET_GROUPS] = {"D", "A", "M", "K", "Y"};
static const u16 k_group_tints[MOS_SET_GROUPS] = {MOS_COL_APP2, MOS_COL_APP4, MOS_COL_APP6,
                                                  MOS_COL_APP3, MOS_COL_APP5};

/* ------------------------------------------------------------------ utils -- */

static int wrap_index(int value, int limit)
{
    const int r = value % limit;
    return r < 0 ? r + limit : r;
}

static void text_shadow(const mos_fb *fb, int x, int y, const char *text, u16 color, int scale)
{
    mos_fb_text(fb, x + 1, y + 1, text, MOS_COL_TEXT_SHADOW, scale);
    mos_fb_text(fb, x, y, text, color, scale);
}

static void text_center(const mos_fb *fb, int y, const char *text, u16 color, int scale)
{
    text_shadow(fb, (fb->width - mos_fb_text_width(text, scale)) / 2, y, text, color, scale);
}

static void draw_footer(const mos_fb *fb, const mos_palette *pal, const char *left,
                        const char *right)
{
    const int y = fb->height - FOOTER_H + 7;
    const int half = fb->width / 2;
    if (left != MOS_NULL && left[0] != '\0') {
        text_shadow(fb, (half - mos_fb_text_width(left, 1)) / 2, y, left, pal->text, 1);
    }
    if (right != MOS_NULL && right[0] != '\0') {
        text_shadow(fb, half + (half - mos_fb_text_width(right, 1)) / 2, y, right, pal->text, 1);
    }
}

/* Greedy word wrap at scale 1 inside `max_w` pixels, at most `max_lines`. */
static void draw_wrapped(const mos_fb *fb, int x, int y, int max_w, int max_lines,
                         const char *text, u16 color)
{
    char line[48];
    char candidate[48];
    int line_len = 0;
    int drawn = 0;
    const char *p = text;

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

        if (line_len > 0 && mos_fb_text_width(candidate, 1) > max_w) {
            mos_fb_text(fb, x, y + drawn * 10, line, color, 1);
            drawn++;
            if (drawn >= max_lines) {
                return;
            }
            /* Put the word on the fresh line. */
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
        mos_fb_text(fb, x, y + drawn * 10, line, color, 1);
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
    mos_ui_header(fb, "SETTINGS", "S", MOS_COL_APP3);

    for (int i = 0; i < MOS_SET_GROUPS; i++) {
        const int y = LIST_TOP + i * GROUP_ROW_H;
        const int selected = i == a->group;
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, GROUP_ROW_H - 6, pal->sel);
        }
        mos_ui_icon(fb, 14, y + 5, 28, k_group_glyphs[i], k_group_tints[i]);
        const u16 fg = selected ? pal->status : pal->text;
        mos_fb_text(fb, 52, y + 6, k_group_names[i], fg, 2);

        char sub[16];
        mos_snprintf(sub, sizeof(sub), "%d/%d WORK", group_supported_count(i),
                     mos_settings_item_count(i));
        mos_fb_text(fb, 52, y + 25, sub, selected ? pal->status : pal->text_faint, 1);
    }

    draw_footer(fb, pal, "Open", "Back");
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

static void draw_items(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                       const mos_palette *pal)
{
    const int group = a->group;
    const int count = mos_settings_item_count(group);
    mos_ui_header(fb, k_group_names[group], k_group_glyphs[group], k_group_tints[group]);

    for (int i = a->top; i < a->top + ITEM_ROWS && i < count; i++) {
        const int y = LIST_TOP + (i - a->top) * ITEM_ROW_H;
        const int selected = i == a->item;
        const int supported = mos_settings_item_supported(group, i);
        if (selected) {
            mos_fb_fill(fb, 6, y, fb->width - 12, ITEM_ROW_H - 4, pal->sel);
        }

        char value[20];
        mos_settings_item_value(cfg, group, i, value, sizeof(value));

        int scale = mos_settings_label_scale(cfg);
        const char *name = mos_settings_item_name(group, i);
        if (mos_fb_text_width(name, scale) > 150) {
            scale--;
        }
        const u16 fg = selected ? pal->status : (supported ? pal->text : pal->text_faint);
        const int ty = y + (ITEM_ROW_H - 4 - scale * 7) / 2;
        mos_fb_text(fb, 12, ty, name, fg, scale);

        /* The value column shrinks to scale 1 when it would collide with the
         * name, so a long label can never run into its value. */
        int vscale = 2;
        const int name_w = mos_fb_text_width(name, scale);
        if (mos_fb_text_width(value, vscale) > 88 ||
            12 + name_w + 8 + mos_fb_text_width(value, vscale) > fb->width - 12) {
            vscale = 1;
        }
        const int vx = fb->width - 12 - mos_fb_text_width(value, vscale);
        const u16 vfg = selected ? pal->status : (supported ? pal->accent : pal->text_faint);
        mos_fb_text(fb, vx, y + (ITEM_ROW_H - 4 - vscale * 7) / 2, value, vfg, vscale);
    }

    /* Scroll marks, same language as the menu. */
    if (a->top > 0) {
        mos_fb_fill(fb, fb->width - 10, LIST_TOP - 3, 6, 2, pal->text_faint);
    }
    if (a->top + ITEM_ROWS < count) {
        mos_fb_fill(fb, fb->width - 10, LIST_TOP + ITEM_ROWS * ITEM_ROW_H - 10, 6, 2,
                    pal->text_faint);
    }

    draw_footer(fb, pal, "Change", "Back");
}

/* ---------------------------------------------------------------- editor -- */

static void draw_editor(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                        const mos_palette *pal)
{
    mos_ui_header(fb, "DEVICE NAME", "Y", k_group_tints[MOS_SET_GROUP_SYSTEM]);

    const int x = 12;
    const int y = 84;
    const int w = fb->width - 24;
    const int h = 64;
    mos_fb_fill(fb, x, y, w, h, pal->panel);
    mos_fb_frame(fb, x, y, w, h, pal->panel_edge);

    const int text_w = mos_fb_text_width(a->edit, 2);
    mos_fb_text(fb, x + 10, y + 16, a->edit, pal->text, 2);
    /* Cursor block right after the last character. */
    mos_fb_fill(fb, x + 10 + text_w + 2, y + 16, 9, 14, pal->accent);

    text_center(fb, y + h + 14, "0-9 MULTI-TAP  * DEL", pal->text_dim, 1);
    text_center(fb, y + h + 30, "OK SAVES, BACK CANCELS", pal->text_faint, 1);

    draw_footer(fb, pal, "* Del", "Cancel");
    (void)cfg;
}

/* ---------------------------------------------------------------- notice -- */

static void draw_notice(const mos_settings_app *a, const mos_settings *cfg, const mos_fb *fb,
                        const mos_palette *pal)
{
    const int w = 216;
    const int h = 132;
    const int x = (fb->width - w) / 2;
    const int y = 100;

    mos_fb_fill(fb, x, y, w, h, pal->panel);
    mos_fb_frame(fb, x, y, w, h, pal->panel_edge);

    if (a->confirm) {
        text_center(fb, y + 12, "RESET SETTINGS?", pal->accent, 1);
        text_center(fb, y + 36, "ALL VALUES RETURN", pal->text, 1);
        text_center(fb, y + 50, "TO THE DEFAULTS", pal->text, 1);

        const int by = y + 80;
        for (int i = 0; i < 2; i++) {
            const int bx = x + 36 + i * 76;
            const int on = (i == 0) == (a->confirm_yes != 0);
            if (on) {
                mos_fb_fill(fb, bx, by, 68, 24, pal->sel);
            } else {
                mos_fb_frame(fb, bx, by, 68, 24, pal->panel_edge);
            }
            const char *label = i == 0 ? "YES" : "NO";
            mos_fb_text(fb, bx + (68 - mos_fb_text_width(label, 2)) / 2, by + 5, label,
                        on ? pal->status : pal->text, 2);
        }
        text_center(fb, y + h - 16, "LEFT/RIGHT CHOOSE, OK APPLY", pal->text_faint, 1);
        return;
    }

    const int supported =
        mos_settings_item_supported(a->group, a->item) && a->group != MOS_SET_GROUP_SYSTEM;
    char value[20];
    mos_settings_item_value(cfg, a->group, a->item, value, sizeof(value));

    text_center(fb, y + 10, supported ? mos_settings_item_name(a->group, a->item)
                                      : "NOT SUPPORTED",
                supported ? pal->accent : MOS_COL_APP4, 1);
    if (supported) {
        mos_fb_text(fb, x + 10, y + 30, mos_settings_item_name(a->group, a->item), pal->text, 1);
        draw_wrapped(fb, x + 10, y + 46, w - 20, 2, value, pal->text);
    } else {
        text_center(fb, y + 34, mos_settings_item_name(a->group, a->item), pal->text, 1);
        draw_wrapped(fb, x + 10, y + 54, w - 20, 3, mos_settings_item_hint(a->group, a->item),
                     pal->text_dim);
    }
    text_center(fb, y + h - 16, "PRESS ANY KEY", pal->text_faint, 1);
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

    mos_fb_gradient(fb, 0, 0, fb->width, fb->height, pal->bg, pal->bg_bottom);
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
