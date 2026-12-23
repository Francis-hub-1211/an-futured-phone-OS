#include "mos_ta1272.h"

#include "mos_hw.h"
#include "mos_platform.h"
#include "mos_string.h"
#include "ta1272_hw_extracted.h"

/* What the panel shows: a copy of the last frame sent (150 KB). */
static u16 g_shown[TA1272_PANEL_W * TA1272_PANEL_H];
static int g_shown_valid;
static ta1272_lcd_refresh_fn g_refresh;
static int g_refresh_failed;
static ta1272_lcd_stats g_stats;

static mos_lcd g_lcd;
static mos_kpd g_kpd;
static mos_lcd_bus g_lcd_bus;
static mos_kpd_backend g_kpd_backend;
static int g_have_lcd_bus;
static int g_have_kpd_backend;
static int g_kpd_ready;

static const mos_kpd_layout k_layout = {
    (int)TA1272_KPD_ROWS,
    (int)TA1272_KPD_COLS,
    (int)TA1272_KPD_COLS, /* the extracted table is packed 4 x 5 */
    &ta1272_keymap[0][0],
};

const mos_kpd_layout *ta1272_kpd_layout(void)
{
    return &k_layout;
}

mos_lcd *ta1272_lcd(void)
{
    return &g_lcd;
}

mos_kpd *ta1272_kpd(void)
{
    return &g_kpd;
}

void ta1272_attach_lcd_bus(const mos_lcd_bus *bus)
{
    g_have_lcd_bus = bus != MOS_NULL;
    g_shown_valid = 0;
    if (bus != MOS_NULL) {
        g_lcd_bus = *bus;
    } else {
        mos_memset(&g_lcd_bus, 0, sizeof(g_lcd_bus));
        mos_memset(&g_lcd, 0, sizeof(g_lcd));
    }
}

void ta1272_attach_kpd_backend(const mos_kpd_backend *backend)
{
    g_have_kpd_backend = backend != MOS_NULL;
    g_kpd_ready = 0;
    if (backend != MOS_NULL) {
        g_kpd_backend = *backend;
    } else {
        mos_memset(&g_kpd_backend, 0, sizeof(g_kpd_backend));
    }
}

int ta1272_lcd_hw_init(void)
{
    if (!g_have_lcd_bus) {
        mos_log("lcd: no SPI backend (controller registers UNKNOWN)\n");
        return MOS_HW_WHY_NO_CHANNEL;
    }
    /* GC9305 vendor sequence (fpdoom, see lcd_gc9305.c), sent only to a panel
     * that answers id 0x009305: the TA-1272 firmware lists that panel alone. */
    const int rc = mos_lcd_init_seq(&g_lcd, &g_lcd_bus, TA1272_PANEL_W, TA1272_PANEL_H,
                                    TA1272_PANEL_MADCTL, mos_lcd_gc9305_seq, MOS_LCD_GC9305_ID);
    switch (rc) {
    case MOS_LCD_OK:
        mos_log("lcd: ready, id 0x%06x\n", (unsigned)g_lcd.id);
        return 0;
    case MOS_LCD_ERR_NO_PANEL:
        mos_log("lcd: no GC9305 answered (id 0x%06x)\n", (unsigned)g_lcd.id);
        return MOS_HW_WHY_SELF_TEST_FAILED;
    case MOS_LCD_ERR_BUS:
        mos_log("lcd: bus error during init\n");
        return MOS_HW_WHY_BUS_ERROR;
    default:
        return MOS_HW_WHY_SELF_TEST_FAILED;
    }
}

int ta1272_kpd_hw_init(void)
{
    g_kpd_ready = 0;
    if (!g_have_kpd_backend) {
        mos_log("kpd: no matrix backend (KPD controller base UNKNOWN)\n");
        return MOS_HW_WHY_NO_CHANNEL;
    }
    if (mos_kpd_init(&g_kpd, &k_layout, &g_kpd_backend, TA1272_KPD_DEBOUNCE,
                     TA1272_KPD_REPEAT_DELAY, TA1272_KPD_REPEAT_RATE) != MOS_KPD_OK) {
        return MOS_HW_WHY_SELF_TEST_FAILED;
    }
    /* Self-test: one read must succeed. Keys held at boot are fine. */
    if (mos_kpd_scan(&g_kpd, 0) == MOS_KPD_ERR_BUS) {
        mos_log("kpd: matrix read failed\n");
        return MOS_HW_WHY_BUS_ERROR;
    }
    g_kpd_ready = 1;
    return 0;
}


void ta1272_attach_lcd_refresh(ta1272_lcd_refresh_fn fn)
{
    g_refresh = fn;
    g_refresh_failed = 0;
    g_shown_valid = 0;
}

void ta1272_lcd_get_stats(ta1272_lcd_stats *out)
{
    if (out != MOS_NULL) {
        *out = g_stats;
        out->fast = g_refresh != MOS_NULL && !g_refresh_failed;
    }
}

void ta1272_lcd_invalidate(void)
{
    g_shown_valid = 0;
}

int ta1272_lcd_present(const mos_fb *fb)
{
    if (!g_lcd.ready) {
        return MOS_LCD_ERR_NOT_READY;
    }
    if (fb == MOS_NULL || fb->pixels == MOS_NULL) {
        return MOS_LCD_ERR_ARG;
    }
    const int panel_sized = fb->width == TA1272_PANEL_W && fb->height == TA1272_PANEL_H;
    int x = 0, y = 0, w = fb->width, h = fb->height;
    if (panel_sized && g_shown_valid &&
        !mos_lcd_changed_rect(fb->pixels, g_shown, w, h, &x, &y, &w, &h)) {
        g_stats.skipped++;
        return MOS_LCD_OK;                  /* nothing changed: send nothing */
    }
    if (panel_sized && g_refresh != MOS_NULL && !g_refresh_failed) {
        if (g_refresh(fb) == 0) {
            mos_memcpy(g_shown, fb->pixels, sizeof(g_shown));
            g_shown_valid = 1;
            g_stats.sent++;
            return MOS_LCD_OK;
        }
        g_refresh_failed = 1;               /* byte path from now on */
        mos_log("lcd: fast refresh failed, byte path from now on\n");
        x = 0;
        y = 0;
        w = fb->width;
        h = fb->height;
    }
    const int rc = mos_lcd_flush(&g_lcd, fb, x, y, w, h);
    if (rc == MOS_LCD_ERR_BUS && mos_hw_get_status(MOS_DEV_LCD) == MOS_HW_AVAILABLE) {
        mos_hw_fail(MOS_DEV_LCD, MOS_HW_WHY_BUS_ERROR);
    }
    if (rc == MOS_LCD_OK) {
        g_stats.sent++;
        g_stats.pixels += (u32)w * (u32)h;
        if (panel_sized) {
            for (int row = y; row < y + h; row++) {
                mos_memcpy(g_shown + row * TA1272_PANEL_W + x,
                           fb->pixels + row * TA1272_PANEL_W + x, (u32)w * 2u);
            }
            g_shown_valid = 1;
        }
    } else {
        g_shown_valid = 0;                  /* panel state unknown: resend all */
    }
    return rc;
}

int ta1272_key_event(u32 now_ms, int *action)
{
    if (!g_kpd_ready) {
        return MOS_KEY_NONE;
    }
    mos_kpd_event e;
    for (int pass = 0; pass < 2; pass++) {
        while (mos_kpd_next(&g_kpd, &e)) {
            if (e.key != MOS_KEY_NONE) {
                if (action != MOS_NULL) {
                    *action = e.action;
                }
                return e.key;
            }
        }
        if (pass == 0 && mos_kpd_scan(&g_kpd, now_ms) == MOS_KPD_ERR_BUS) {
            return MOS_KEY_NONE;
        }
    }
    return MOS_KEY_NONE;
}

int ta1272_any_key_down(void)
{
    for (int r = 0; g_kpd_ready && r < k_layout.rows; r++) {
        if (g_kpd.stable[r] != 0) {
            return 1;
        }
    }
    return 0;
}

int ta1272_key_poll(u32 now_ms)
{
    if (!g_kpd_ready) {
        return MOS_KEY_NONE;
    }
    mos_kpd_event e;
    if (!mos_kpd_next(&g_kpd, &e)) {
        if (mos_kpd_scan(&g_kpd, now_ms) == MOS_KPD_ERR_BUS) {
            if (mos_hw_get_status(MOS_DEV_KEYPAD) == MOS_HW_AVAILABLE) {
                mos_hw_fail(MOS_DEV_KEYPAD, MOS_HW_WHY_BUS_ERROR);
            }
            return MOS_KEY_NONE;
        }
        if (!mos_kpd_next(&g_kpd, &e)) {
            return MOS_KEY_NONE;
        }
    }
    /* The OS input model is press events; releases only end repeats. */
    while (e.action == MOS_KPD_UP || e.key == MOS_KEY_NONE) {
        if (!mos_kpd_next(&g_kpd, &e)) {
            return MOS_KEY_NONE;
        }
    }
    return e.key;
}
