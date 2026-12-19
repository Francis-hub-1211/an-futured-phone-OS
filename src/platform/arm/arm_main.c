/* MasstelOS ARM platform: what runs on the phone.
 *
 * Panel: the GC9305 driver (src/drivers) on the UMS9117 SPI1 bus from
 * src/platform/arm/t117_hw.c (after fpdoom, public domain), with the vendor
 * init sequence, then the backlight. Timer: the chip's 1 ms system timer.
 * None of it has run on a TA-1272 yet (CODE IMPLEMENTED, BUILD PASSED; see
 * docs/hardware/TA1272_FPDOOM_BRINGUP.md). Keypad: the chip's scanning
 * controller under the mos_kpd driver, same source. The log stays in an
 * in-RAM ring buffer (no UART driver).
 */
#include "mos_fb.h"
#include "mos_audio_vbc.h"
#include "mos_game.h"
#include "mos_image.h"
#include "mos_shell.h"
#include "mos_board.h"
#include "mos_hw.h"
#include "mos_platform.h"
#include "mos_string.h"
#include "mos_ta1272.h"
#include "mos_pmic.h"
#include "mos_t117.h"

#define MOS_PANEL_W 240
#define MOS_PANEL_H 320

/* Fixed by convention with the uploader (tools/flash.py): the game image is
 * loaded at 0x80800000, 7 MiB above the payload. */
#define MOS_IMAGE_BASE 0x80800000u

/* 32-byte aligned: the LCD controller reads it by DMA (word address). */
static u16 g_framebuffer[MOS_PANEL_W * MOS_PANEL_H] __attribute__((aligned(32)));
static mos_fb g_fb;

/* Log ring: readable from a debugger as `g_log_ring`/`g_log_len`. */
static char g_log_ring[4096];
static volatile u32 g_log_len;

static u32 g_ticks;
static mos_shell g_ui;
static int g_need_redraw = 1;

/* Virtual key queue; a real keypad ISR will push into this later. */
#define KEY_QUEUE_LEN 16
static volatile int g_key_queue[KEY_QUEUE_LEN];
static volatile u32 g_key_head;
static volatile u32 g_key_tail;

void arm_key_push(int key)
{
    const u32 next = (g_key_head + 1u) % KEY_QUEUE_LEN;
    if (next != g_key_tail) {
        g_key_queue[g_key_head] = key;
        g_key_head = next;
    }
}

static int arm_key_poll(void)
{
    if (g_key_tail == g_key_head) {
        /* Matrix keypad driver: returns MOS_KEY_NONE until a KPD backend is
         * attached (none on the phone yet, see mos_ta1272.h). */
        return ta1272_key_poll(t117_millis());
    }
    const int key = g_key_queue[g_key_tail];
    g_key_tail = (g_key_tail + 1u) % KEY_QUEUE_LEN;
    return key;
}

static void arm_uart_write(const char *data, unsigned len)
{
    for (unsigned i = 0; i < len; i++) {
        g_log_ring[g_log_len % sizeof(g_log_ring)] = data[i];
        g_log_len++;
    }
    /* TODO(phase-3): write to the UART once its base address is known from the
     * firmware dump. Do not invent one: a wrong address can hang the bus. */
}

static void arm_panel_present(const u16 *pixels, int width, int height)
{
    /* GC9305 driver (src/drivers/lcd_dcs.c). A no-op until an SPI backend is
     * attached: the SPI controller register layout is still UNKNOWN. */
    mos_fb fb;
    mos_fb_attach(&fb, (u16 *)pixels, width, height);
    ta1272_lcd_present(&fb);
}

static u32 arm_millis(void)
{
    return t117_millis();       /* UMS9117 system timer, 1 ms per step */
}

static void arm_halt(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static const mos_platform g_platform = {
    .uart_write = arm_uart_write,
    .panel_present = arm_panel_present,
    .key_poll = arm_key_poll,
    .millis = arm_millis,
    .halt = arm_halt,
    /* No flash/key-value store driver yet, so Settings values live in RAM for
     * the session and Settings > System reports "RAM ONLY". Both hooks become
     * real once the UMS9117 flash layout is known from a dump - do not fake a
     * write to an unverified address. */
    .settings_read = MOS_NULL,
    .settings_write = MOS_NULL,
};
const mos_platform *mos_plat = &g_platform;

/* Battery: the SC2720 fuel gauge (mos_pmic.h), read at boot and every
 * BATT_PERIOD_MS. Until a reading succeeds the status bar keeps its plain
 * icon. Failures are logged once, so the log ring says why. */
#define BATT_PERIOD_MS 30000u
static mos_sc2720_battery g_batt;
static int g_batt_init_rc = 99;     /* 99: not tried yet */
static u32 g_batt_next;
static int g_batt_shown = -2;
static int g_batt_logged;

static void battery_poll(void)
{
    const u32 now = t117_millis();
    if (g_batt_init_rc != 99 && (s32)(now - g_batt_next) < 0) {
        return;
    }
    g_batt_next = now + BATT_PERIOD_MS;
    if (g_batt_init_rc != MOS_PMIC_OK) {
        const int rc = mos_sc2720_battery_init(&g_batt, t117_pmic_bus());
        if (rc != g_batt_init_rc) {
            mos_log("battery: init %s\n", rc == MOS_PMIC_OK       ? "ok"
                                       : rc == MOS_PMIC_NODATA   ? "gauge held, retrying"
                                       : rc == MOS_PMIC_UNSAFE   ? "efuse busy, left alone"
                                                                 : "no SC2720 answer");
        }
        g_batt_init_rc = rc;
        if (rc == MOS_PMIC_UNSAFE) {
            g_batt_next = now + 0x7fffffffu;    /* do not touch the eFuse again */
        }
        if (rc != MOS_PMIC_OK) {
            return;
        }
        mos_log("battery: %u codes per volt\n", (unsigned)g_batt.codes_per_1000mv);
    }
    int mv = 0;
    const int rc = mos_sc2720_battery_mv(&g_batt, &mv);
    const int charging = mos_sc2720_charger_on(t117_pmic_bus()) == 1;
    int percent = -1;
    if (rc == MOS_PMIC_OK) {
        percent = mos_battery_percent(mv);
        if (!g_batt_logged) {
            mos_log("battery: %d mV, ~%d%%, charger %s\n", mv, percent, charging ? "on" : "off");
            g_batt_logged = 1;
        }
    } else if (rc == MOS_PMIC_NODATA) {
        g_batt_next = now + 1000u;              /* gauge warming up: look again soon */
    }
    const int shown = percent < 0 ? -1 : percent * 2 + charging;
    if (shown != g_batt_shown) {
        g_batt_shown = shown;
        mos_ui_set_battery(percent, charging);
        g_need_redraw = 1;
    }
}

/* There is no timer driver yet and g_ticks advances once per main-loop pass,
 * not once per millisecond. Feeding it to the transition would stretch the
 * MOS_SHELL_ANIM_MS animation over that many frames (each frame is a full
 * redraw plus an SPI push). Instead the transition gets its own clock that
 * moves a fixed step per drawn frame, so it always takes about
 * MOS_SHELL_ANIM_MS / ANIM_FRAME_MS frames. Replace with a real timer once a
 * verified one exists. */
#define ANIM_FRAME_MS 33u
static u32 g_anim_clock;

/* Draws one frame, playing any app open/close transition. Returns 1 while the
 * transition is still running, so the main loop keeps redrawing. */
static int draw_frame(void)
{
    const int more = mos_shell_draw_anim(&g_ui, &g_fb, g_anim_clock);
    g_anim_clock += ANIM_FRAME_MS;
    if (mos_plat->panel_present != MOS_NULL) {
        mos_plat->panel_present(g_fb.pixels, g_fb.width, g_fb.height);
    }
    return more;
}

static void play_selected(const mos_image *img)
{
    const int index = mos_shell_selected_index(&g_ui);
    if (index < 0) {
        return;
    }
    const mos_game_entry *entry = mos_image_entry(img, (u32)index);
    if (entry == MOS_NULL) {
        return;
    }
    u32 size = 0;
    const u8 *blob = mos_image_blob(img, entry, &size);
    if (blob == MOS_NULL) {
        return;
    }

    char err[64];
    const int rc = mos_game_run_blob(blob, size, &g_fb, err, sizeof(err));
    if (rc != MOS_GAME_OK && rc != MOS_GAME_ERR_EXIT) {
        mos_log("game failed: %s\n", err);
        mos_fb_fill(&g_fb, 12, 128, MOS_PANEL_W - 24, 56, MOS_RGB565(120, 20, 20));
        mos_fb_text(&g_fb, 20, 140, "GAME ERROR", MOS_RGB565(255, 240, 240), 2);
        mos_fb_text(&g_fb, 20, 160, err, MOS_RGB565(255, 200, 200), 1);
        if (mos_plat->panel_present != MOS_NULL) {
            mos_plat->panel_present(g_fb.pixels, g_fb.width, g_fb.height);
        }
    }
    g_need_redraw = 1;
}

int kmain(void)
{
    /* Declaration lives in mos_platform.h indirectly; keep the signature the
     * same as the C entry point the assembly stub calls. */
    mos_fb_attach(&g_fb, g_framebuffer, MOS_PANEL_W, MOS_PANEL_H);

    mos_log("MasstelOS payload %s\n", "0.1");
    mos_ui_draw_splash(&g_fb, 100);

    /* Hardware detection: record the platform this payload runs on, then build
     * the registry from the board table. On the TA-1272 every row is UNKNOWN
     * today, so nothing reaches AVAILABLE - that is the truth, not a failure.
     * The summary lands in the in-RAM log ring, which a debugger can read while
     * there is still no UART driver. */
    /* Pins and SPI1 first, then the registry runs the GC9305 init through the
     * attached bus; the backlight comes on only if the panel answered. */
    t117_board_init();
    ta1272_attach_lcd_bus(t117_lcd_bus());
    ta1272_attach_kpd_backend(t117_kpd_backend());
    mos_hw_note_platform(&g_platform);
    mos_hw_init(&mos_board_ta1272);
    mos_hw_log_summary();
    if (ta1272_lcd()->ready) {
        /* Full-frame DMA refresh when the controller finishes a test frame;
         * otherwise the byte path (changed area only) stays in use. */
        if (t117_lcdc_init() == 0) {
            ta1272_attach_lcd_refresh(t117_lcd_refresh);
            mos_log("lcd: LCDC refresh on\n");
        } else {
            mos_log("lcd: LCDC refresh failed, byte path\n");
        }
        ta1272_lcd_invalidate();
        t117_backlight_on(60);
        g_need_redraw = 1;
    }

    mos_image img;
    const u32 declared = *(const u32 *)(MOS_IMAGE_BASE + 20);
    /* Never trust a size field read out of uninitialised RAM: cap it at the
     * amount the uploader is allowed to place there. */
    const u32 image_size = declared <= (8u * 1024u * 1024u) ? declared : 0u;
    const int have_image = mos_image_parse(&img, (const u8 *)MOS_IMAGE_BASE, image_size);
    if (have_image) {
        mos_log("image: %u games\n", (unsigned)img.count);
    } else {
        mos_log("image: none at 0x%08x\n", (unsigned)MOS_IMAGE_BASE);
    }

    /* Audio output: stub today (no verified VBC/codec registers), so this
     * reports "silent" and leaves mos_audio_output() at 0. */
    mos_audio_vbc_init();

    mos_shell_init(&g_ui);
    if (have_image) {
        mos_shell_set_games(&g_ui, &img);
    }

    for (;;) {
        if (g_need_redraw) {
            /* draw_frame returns 1 while a transition is still animating; keep
             * redrawing until it settles. */
            g_need_redraw = draw_frame();
        }
        battery_poll();
        const int key = arm_key_poll();
        if (key != MOS_KEY_NONE) {
            const int action = mos_shell_handle(&g_ui, key);
            g_need_redraw = 1;
            if (action == MOS_UI_PLAY && have_image) {
                play_selected(&img);
            } else if (action == MOS_UI_EXIT) {
                mos_log("exit requested (nothing to return to yet)\n");
            }
        }
        g_ticks++;
    }
    return 0;
}
