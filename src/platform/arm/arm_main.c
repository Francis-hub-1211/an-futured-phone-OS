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
#include "mos_audio.h"
#include "mos_usblog.h"
#include "mos_fat.h"
#include "mos_sd.h"
#include "mre_runtime.h"
#include "mos_game.h"
#include "mos_image.h"
#include "mos_shell.h"
#include "mos_store.h"
#include "mos_board.h"
#include "mos_hw.h"
#include "mos_platform.h"
#include "mos_string.h"
#include "mos_ta1272.h"
#include "mos_pmic.h"
#include "mos_lcd.h"
#include "mos_printf.h"
#include "mos_pwrkey.h"
#include "mos_t117.h"

#define MOS_PANEL_W 240
#define MOS_PANEL_H 320

/* Fixed by convention with the uploader (tools/flash.py): the game image is
 * loaded at 0x80800000, 7 MiB above the payload. */
#define MOS_IMAGE_BASE 0x80800000u

/* 32-byte aligned: the LCD controller reads it by DMA (word address). */
static u16 g_framebuffer[MOS_PANEL_W * MOS_PANEL_H] __attribute__((aligned(32)));
static mos_fb g_fb;

/* Log ring: readable from a debugger as `g_log_ring`/`g_log_len`, and sent
 * to the PC over USB (tools/usblog.py) as it grows. */
static char g_log_ring[16384];
static volatile u32 g_log_len;
static mos_usblog g_usblog;

/* Memory card: the SDIO driver (t117_hw.c) under the FAT driver, as the
 * mos_sd card the File manager and Games use. */
static mos_fat g_fat;
static int g_card_rc = 99;      /* 99 not tried; 0 mounted; < 0 SD step; 200 + MOS_FAT_ERR_* */

/* Games from the card (.vxp) run in MCR as on the web. Their file and guest
 * memory sit above the game image (0x80800000, up to 8 MiB) in the RAM this
 * payload owns, inside the 32 MiB window of link.ld: 4 MiB for the file at
 * 0x81000000, 8 MiB of guest memory at 0x81400000, ending at 0x81c00000.
 * fpdoom uses all RAM past its image the same way. */
#define VXP_FILE ((u8 *)0x81000000u)
#define VXP_FILE_MAX (4u * 1024u * 1024u)
#define VXP_BACKING ((u8 *)0x81400000u)
#define VXP_BACKING_BYTES (8u * 1024u * 1024u)
#define MRE_BUDGET 2000000u
#define EXIT_HOLD_MS 1500u
static mre_runtime g_mre;
static int g_mre_active;
static u32 g_mre_t0, g_mre_shown;
static u32 g_back_since;
static int g_back_held;

/* Power saving (Diagnostics, key 1): 99 off/not tried, 0 on, < 0 refused by
 * t117_tick_use. Never on by itself until it has been seen on the phone. */
static int g_idle_rc = 99;
static int g_idle_on;
static u32 g_idle_sleeps;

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

/* Set when a game ends with keys still down (Back held to leave it): they
 * belong to the game, so nothing reaches the shell until all are released.
 * Otherwise the held Back would go on repeating through the shell's screens. */
static int g_swallow_keys;

static int arm_key_poll(void)
{
    t117_audio_poll();          /* here too: a Java game loops in this hook */
    if (g_swallow_keys) {
        int action;
        while (ta1272_key_event(t117_millis(), &action) != MOS_KEY_NONE) {
        }
        g_swallow_keys = ta1272_any_key_down();
        return MOS_KEY_NONE;
    }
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
    /* No UART: the ring goes out over USB from the main loop (usb_log_poll).
     * A wrong UART address could hang the bus, so none is guessed. */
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

/* Torch: the register read back after each change, for Diagnostics. */
static u32 g_torch_raw;
static int g_torch_rc = 99;

static int arm_torch_set(int on, int level)
{
    g_torch_rc = mos_sc2720_torch_set(t117_pmic_bus(), on, level, &g_torch_raw);
    if (g_torch_rc != MOS_PMIC_OK) {
        mos_log("torch: PMIC refused (%d)\n", g_torch_rc);
    }
    return g_torch_rc == MOS_PMIC_OK ? 0 : -1;
}

/* Clock: the SC2720 RTC (mos_pmic.h), read once a second into the shell. */
static int g_rtc_rc = 99;            /* last read: OK, NODATA (lost power), ERR */
static mos_datetime g_rtc_now;
static u32 g_rtc_next;

static int arm_time_set(const mos_datetime *t)
{
    const int rc = mos_sc2720_rtc_write(t117_pmic_bus(), t);
    mos_log("rtc: set %04d-%02d-%02d %02d:%02d:%02d -> %s\n", t->year, t->month, t->day, t->hour,
            t->minute, t->second, rc == MOS_PMIC_OK ? "ok" : "failed");
    g_rtc_next = 0;                  /* read it back at once */
    return rc == MOS_PMIC_OK ? 0 : -1;
}

/* Vibrator: never left on for more than SC2720_VIBR_MAX_ON_MS. */
static int g_vibe_on;
static u32 g_vibe_since;
static int g_vibe_rc = 99;

static int arm_vibrate_set(int on)
{
    g_vibe_rc = mos_sc2720_vibrate(t117_pmic_bus(), on, 3);
    if (g_vibe_rc == MOS_PMIC_OK) {
        g_vibe_on = on;
        g_vibe_since = t117_millis();
    }
    /* on a failure the motor keeps its state: clock_poll tries "off" again */
    return g_vibe_rc == MOS_PMIC_OK ? 0 : -1;
}

static void clock_poll(void)
{
    const u32 now = t117_millis();
    if (g_vibe_on && now - g_vibe_since > SC2720_VIBR_MAX_ON_MS) {
        /* a stuck caller, or a switch-off that failed, cannot run the motor on */
        if (arm_vibrate_set(0) == 0) {
            mos_log("vibrator: stopped after %u ms\n", (unsigned)SC2720_VIBR_MAX_ON_MS);
        }
    }
    if (g_rtc_rc != 99 && (s32)(now - g_rtc_next) < 0) {
        return;
    }
    g_rtc_next = now + 1000u;
    if (g_rtc_rc == 99 && mos_sc2720_rtc_init(t117_pmic_bus()) != MOS_PMIC_OK) {
        g_rtc_rc = MOS_PMIC_ERR;
        mos_log("rtc: no SC2720 answer\n");
        return;
    }
    mos_datetime t;
    const int rc = mos_sc2720_rtc_read(t117_pmic_bus(), &t);
    if (rc != g_rtc_rc) {
        if (rc == MOS_PMIC_OK) {
            mos_log("rtc: %04d-%02d-%02d %02d:%02d:%02d\n", t.year, t.month, t.day, t.hour, t.minute,
                    t.second);
        } else {
            mos_log("rtc: %s\n", rc == MOS_PMIC_NODATA ? "no time (lost power): set it in Clock"
                                                       : "read failed");
        }
    }
    g_rtc_rc = rc;
    if (rc != MOS_PMIC_OK) {
        return;
    }
    if (t.second != g_rtc_now.second || t.minute != g_rtc_now.minute) {
        g_rtc_now = t;
        mos_shell_set_time(&g_ui, t.year, t.month, t.day, t.hour, t.minute, t.second);
        mos_fat_set_clock(&g_fat, t.year, t.month, t.day, t.hour, t.minute, t.second);
        g_need_redraw = 1;
    }
}

/* Not const: the settings hooks come and go with the card (card_mount). */
static mos_platform g_platform = {
    .uart_write = arm_uart_write,
    .panel_present = arm_panel_present,
    .key_poll = arm_key_poll,
    .millis = arm_millis,
    .halt = arm_halt,
    /* Settings live on the memory card (mos_store.h) while one is mounted.
     * Without a card they stay in RAM and Settings > System says so. The
     * phone's flash is never written. */
    .settings_read = MOS_NULL,
    .settings_write = MOS_NULL,
    /* Torch through the SC2720 current sink (mos_pmic.h: INFERRED for this
     * phone from the Nokia 2660, same chip and PMIC). */
    .torch_set = arm_torch_set,
    /* Vibrator and clock through the SC2720 (mos_pmic.h). */
    .vibrate_set = arm_vibrate_set,
    .time_set = arm_time_set,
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
static int g_batt_mv;
static int g_batt_off;            /* eFuse found busy: never again */

static void battery_poll(void)
{
    const u32 now = t117_millis();
    if (g_batt_off || (g_batt_init_rc != 99 && (s32)(now - g_batt_next) < 0)) {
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
            g_batt_off = 1;                     /* do not touch the eFuse again */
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
        g_batt_mv = mv;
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

/* Power key and the Diagnostics screen (hold the power key). */
static mos_pwrkey g_pwr;

static const char *batt_state_text(void)
{
    switch (g_batt_init_rc) {
    case 99: return "chưa đọc";
    case MOS_PMIC_NODATA: return "bộ đo pin đang bị giữ, thử lại sau";
    case MOS_PMIC_UNSAFE: return "eFuse không ở trạng thái nghỉ, không đụng tới";
    case MOS_PMIC_ERR: return "PMIC không trả lời đúng SC2720";
    default: return "?";
    }
}

/* Status first, then the log ring (oldest to newest). */
#define DIAG_STATUS_LINES 17

static int diag_line(int i, char *out, int cap)
{
    if (i < DIAG_STATUS_LINES) {
        const mos_lcd *lcd = ta1272_lcd();
        ta1272_lcd_stats st;
        ta1272_lcd_get_stats(&st);
        const u32 up = t117_millis() / 1000u;
        switch (i) {
        case 0:
            mos_snprintf(out, (size_t)cap, "MasstelOS 0.1 · TA-1272 · chạy %u:%02u:%02u",
                         (unsigned)(up / 3600u), (unsigned)(up / 60u % 60u), (unsigned)(up % 60u));
            return 1;
        case 1:
            mos_snprintf(out, (size_t)cap, "Màn hình: id 0x%06x, %s, %u lỗi bus", (unsigned)lcd->id,
                         lcd->ready ? "đã khởi tạo" : "CHƯA khởi tạo", (unsigned)lcd->bus_errors);
            return 1;
        case 2:
            mos_snprintf(out, (size_t)cap, "Gửi hình: %s · đã gửi %u, bỏ qua %u",
                         st.fast ? "LCDC/DMA" : "từng byte", (unsigned)st.sent, (unsigned)st.skipped);
            return 1;
        case 3:
            if (g_batt_init_rc == MOS_PMIC_OK && g_batt_shown >= 0) {
                mos_snprintf(out, (size_t)cap, "Pin: %d mV, ~%d%%, %s", g_batt_mv, g_batt_shown / 2,
                             (g_batt_shown & 1) ? "đang sạc" : "không sạc");
            } else if (g_batt_init_rc == MOS_PMIC_OK) {
                mos_snprintf(out, (size_t)cap, "Pin: chưa có mẫu đo hợp lệ");
            } else {
                mos_snprintf(out, (size_t)cap, "Pin: %s", batt_state_text());
            }
            return 1;
        case 4:
            mos_snprintf(out, (size_t)cap, "Hiệu chuẩn pin: %u mã/1 V",
                         (unsigned)g_batt.codes_per_1000mv);
            return 1;
        case 5: {
            const int lv = t117_power_key();
            mos_snprintf(out, (size_t)cap, "Phím nguồn: %s",
                         lv < 0 ? "không đọc được" : (lv ? "đang bấm" : "nhả"));
            return 1;
        }
        case 6:
            if (g_torch_rc == 99) {
                mos_strlcpy(out, "Đèn pin: chưa dùng", (size_t)cap);
            } else {
                mos_snprintf(out, (size_t)cap, "Đèn pin: 0xdf4 = 0x%04x%s", (unsigned)g_torch_raw,
                             g_torch_rc == MOS_PMIC_OK ? "" : " (PMIC từ chối)");
            }
            return 1;
        case 7:
            if (g_rtc_rc == MOS_PMIC_OK) {
                mos_snprintf(out, (size_t)cap, "Đồng hồ RTC: %04d-%02d-%02d %02d:%02d:%02d",
                             g_rtc_now.year, g_rtc_now.month, g_rtc_now.day, g_rtc_now.hour,
                             g_rtc_now.minute, g_rtc_now.second);
            } else {
                mos_snprintf(out, (size_t)cap, "Đồng hồ RTC: %s",
                             g_rtc_rc == MOS_PMIC_NODATA ? "mất giờ, hãy đặt giờ trong Đồng hồ"
                             : g_rtc_rc == 99            ? "chưa đọc"
                                                         : "đọc lỗi");
            }
            return 1;
        case 8:
            mos_snprintf(out, (size_t)cap, "Rung: %s",
                         g_vibe_rc == 99 ? "chưa dùng"
                         : g_vibe_rc != MOS_PMIC_OK ? "PMIC từ chối"
                         : g_vibe_on ? "đang rung" : "tắt");
            return 1;
        case 9:
            mos_snprintf(out, (size_t)cap, "Log: %u byte (giữ %u byte cuối)", (unsigned)g_log_len,
                         (unsigned)sizeof(g_log_ring));
            return 1;
        case 13: {
            if (g_idle_on) {
                mos_snprintf(out, (size_t)cap, "Tiết kiệm pin: bật · %u ngắt · %u lần ngủ · %u ngắt lạ",
                             (unsigned)t117_ticks(), (unsigned)g_idle_sleeps,
                             (unsigned)t117_stray_irqs());
            } else if (g_idle_rc < 0) {
                mos_snprintf(out, (size_t)cap, "Tiết kiệm pin: không bật được (%s)",
                             g_idle_rc == -1 ? "timer không trả lời" : "không có ngắt timer");
            } else {
                mos_strlcpy(out, "Tiết kiệm pin: tắt", (size_t)cap);
            }
            return 1;
        }
        case 14:
            mos_strlcpy(out, "Phím 1: tiết kiệm pin (thử) · Phím 2: đọc lại thẻ nhớ · Phím 3: thử loa",
                        (size_t)cap);
            return 1;
        case 15: {
            static const char *const k_why[] = {"", "khối âm thanh đang bị chiếm",
                                                "khối âm thanh không trả lời", "FIFO lỗi",
                                                "SC2720 từ chối", "không có ngắt timer"};
            t117_audio_state a;
            t117_audio_info(&a);
            if (a.error < 0 && a.error >= -5) {
                mos_snprintf(out, (size_t)cap, "Loa: không bật được (%s)", k_why[-a.error]);
            } else {
                mos_snprintf(out, (size_t)cap, "Loa: %s · âm lượng %d · %u lần bật · hụt %u/%u · đệm %u ms",
                             a.on ? "đang bật" : "nghỉ", mos_audio_level(), (unsigned)a.starts,
                             (unsigned)a.underruns, (unsigned)a.missed, (unsigned)a.ahead_ms);
            }
            return 1;
        }
        case 12:
            if (g_card_rc == 0) {
                mos_snprintf(out, (size_t)cap, "Thẻ nhớ: FAT%d, %d tệp, %u lỗi SD", g_fat.type,
                             g_fat.count, (unsigned)t117_sd_errors());
            } else if (g_card_rc == 99) {
                mos_strlcpy(out, "Thẻ nhớ: chưa thử", (size_t)cap);
            } else if (g_card_rc == 200 + MOS_FAT_ERR_IO) {
                mos_strlcpy(out, "Thẻ nhớ: đọc lỗi", (size_t)cap);
            } else if (g_card_rc > 100) {
                mos_strlcpy(out, "Thẻ nhớ: không phải FAT (exFAT/NTFS chưa đọc được)",
                            (size_t)cap);
            } else {
                mos_snprintf(out, (size_t)cap, "Thẻ nhớ: %s", t117_sd_state());
            }
            return 1;
        case 11:
            mos_snprintf(out, (size_t)cap, "USB log: %u lần gửi, %u byte mất, %u yêu cầu PC%s",
                         (unsigned)g_usblog.transfers, (unsigned)g_usblog.dropped,
                         (unsigned)t117_usb_events(),
                         g_usblog.inflight || g_usblog.note ? " · đang chờ PC đọc" : "");
            return 1;
        case 10:
            mos_strlcpy(out,
                        t117_dcache_on() ? "Bộ đệm dữ liệu (D-cache): bật, MMU bật"
                                         : "Bộ đệm dữ liệu (D-cache): tắt trong bản build này",
                        (size_t)cap);
            return 1;
        default:
            mos_strlcpy(out, "-- Log, mới nhất ở cuối --", (size_t)cap);
            return 1;
        }
    }
    const int n = mos_log_ring_lines(g_log_ring, sizeof(g_log_ring), g_log_len, -1, MOS_NULL, 0);
    const int k = i - DIAG_STATUS_LINES;
    if (k >= n) {
        return 0;
    }
    mos_log_ring_lines(g_log_ring, sizeof(g_log_ring), g_log_len, k, out, cap);
    return 1;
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

/* Keys on the Diagnostics screen (mos_shell_set_diag_key). */
static void card_mount(void);

static int diag_key_fn(int key)
{
    if (key == MOS_KEY_1) {
        if (g_idle_on) {
            g_idle_on = 0;
            (void)t117_tick_use(T117_TICK_IDLE, 0, MOS_NULL);
            mos_log("idle: off\n");
        } else {
            g_idle_rc = t117_tick_use(T117_TICK_IDLE, 1, MOS_NULL);
            g_idle_on = g_idle_rc == 0;
            mos_log("idle: %s (%d)\n", g_idle_on ? "on" : "refused", g_idle_rc);
        }
        return 1;
    }
    if (key == MOS_KEY_3) {
        /* C major chord and its octave; louder than a key click */
        static const u16 k_chord[4] = {523, 659, 784, 1047};
        if (!mos_audio_output()) {
            (void)t117_audio_init();    /* it failed before: try again */
        }
        for (int i = 0; i < 4; i++) {
            mos_audio_tone(k_chord[i], 900, 110, MOS_WAVE_TRIANGLE);
        }
        mos_log("audio: test, output %d level %d\n", mos_audio_output(), mos_audio_level());
        return 1;
    }
    if (key == MOS_KEY_2) {
        card_mount();
        mos_shell_store_changed(&g_ui);
        mos_shell_sd_changed(&g_ui);
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------- memory card -- */

static void card_mount(void)
{
    /* Until the mount succeeds there is no card: after a failed re-read the
     * file list of the card that was there before must not stay in use. */
    mos_sd_set_ops(MOS_NULL, MOS_NULL);
    g_platform.settings_read = MOS_NULL;
    g_platform.settings_write = MOS_NULL;
    int rc = t117_sd_init();
    if (rc == 0) {
        rc = mos_fat_mount(&g_fat, t117_sd_dev());
        if (rc == MOS_FAT_OK) {
            mos_fat_set_clock(&g_fat, g_rtc_now.year, g_rtc_now.month, g_rtc_now.day,
                              g_rtc_now.hour, g_rtc_now.minute, g_rtc_now.second);
            mos_sd_set_ops(mos_fat_sd_ops(&g_fat), &g_fat);
            g_platform.settings_read = mos_card_settings_read;
            g_platform.settings_write = mos_card_settings_write;
            mos_log("card: FAT%d, %d file(s), %u KB clusters\n", g_fat.type, g_fat.count,
                    (unsigned)(mos_fat_cluster_bytes(&g_fat) / 1024u));
        } else {
            mos_log("card: no FAT file system (%d); exFAT and NTFS are not read\n", rc);
            rc = 200 + rc;              /* 195..199: kept apart from the SD steps */
        }
    } else {
        mos_log("card: %s\n", t117_sd_state());
    }
    g_card_rc = rc;
}

/* ------------------------------------------------------- games (.vxp) -- */

static void game_stop(const char *why)
{
    g_mre_active = 0;
    g_back_held = 0;
    g_swallow_keys = 1;
    mre_runtime_close(&g_mre);
    mos_log("mre: stopped (%s)\n", why);
    mos_shell_game_ended(&g_ui);
    ta1272_lcd_invalidate();
    g_need_redraw = 1;
}

static int game_start(u32 size)
{
    if (mre_runtime_backing_bytes() > VXP_BACKING_BYTES) {
        return (int)MCR_ERR_ARG;
    }
    mcr_status st = mre_runtime_init(&g_mre);
    if (st == MCR_OK) {
        st = mre_runtime_open(&g_mre, VXP_FILE, size, VXP_BACKING, VXP_BACKING_BYTES);
    }
    if (st != MCR_OK) {
        return (int)st;
    }
    mre_runtime_set_time(&g_mre, g_ui.year, g_ui.month, g_ui.day, g_ui.hour, g_ui.minute,
                         g_ui.second);
    st = mre_runtime_run(&g_mre, 4000000u);
    if (st == MCR_OK && !mre_runtime_exit_requested(&g_mre)) {
        st = mre_runtime_start(&g_mre, MRE_BUDGET);
    }
    if (st != MCR_OK) {
        mos_log("mre: start stopped (%d): %s\n", (int)st, mre_runtime_reason(&g_mre));
        mre_runtime_close(&g_mre);
        return (int)st;
    }
    g_mre_active = 1;
    g_mre_t0 = t117_millis();
    g_mre_shown = 0;
    g_back_held = 0;
    return 0;
}

/* The shell's loading screen asked for a card file (see mos_shell.h): read
 * it in slices, one per pass, so the bar moves, then start it. */
#define LOAD_SLICE (64u * 1024u)
static int g_loading;
static u32 g_load_off, g_load_size;
static char g_load_name[MOS_SD_NAME_LEN];

static void step_launch(void)
{
    char name[MOS_SD_NAME_LEN];
    if (!mos_shell_launch_pending(&g_ui, name, sizeof(name))) {
        g_loading = 0;
        return;
    }
    g_need_redraw = 1;
    if (!g_loading || mos_strcmp(name, g_load_name) != 0) {
        u32 size = 0;
        if (!mos_sd_find(name, &size) || size == 0) {
            mos_shell_launch_result(&g_ui, 0, "Không đọc được tệp trên thẻ nhớ");
            return;
        }
        if (size > VXP_FILE_MAX) {
            mos_shell_launch_result(&g_ui, 0, "Tệp quá lớn (tối đa 4 MB)");
            return;
        }
        mos_strlcpy(g_load_name, name, sizeof(g_load_name));
        g_load_size = size;
        g_load_off = 0;
        g_loading = 1;
    }
    if (g_load_off < g_load_size) {
        const u32 left = g_load_size - g_load_off;
        const int got = mos_sd_read(name, g_load_off, VXP_FILE + g_load_off,
                                    left < LOAD_SLICE ? left : LOAD_SLICE);
        if (got <= 0) {
            g_loading = 0;
            mos_shell_launch_result(&g_ui, 0, "Không đọc được tệp trên thẻ nhớ");
            return;
        }
        g_load_off += (u32)got;
        mos_shell_launch_progress(&g_ui, (int)(g_load_off * 100u / g_load_size));
        return;
    }
    if (!mos_shell_launch_ready(&g_ui)) {
        return;
    }
    g_loading = 0;
    mos_log("card game: %s (%u bytes)\n", name, (unsigned)g_load_size);
    if (game_start(g_load_size) == 0) {
        const mcr_container *c = mre_runtime_container(&g_mre);
        mos_shell_launch_result(&g_ui, 1, c != MOS_NULL ? c->name : MOS_NULL);
    } else {
        mos_shell_launch_result(&g_ui, 0, mre_runtime_reason(&g_mre));
    }
}

/* One pass while a game runs: its keys (with releases), its timers, and its
 * screen at most every 20 ms. Back held 1.5 s or the power key leave it. The
 * TA-1272 keypad has no key of its own for Back: it is the right soft key, as
 * everywhere in the shell. */
static void step_game(void)
{
    const u32 now = t117_millis();
    int action = 0;
    int key;
    while ((key = ta1272_key_event(now, &action)) != MOS_KEY_NONE) {
        if (key == MOS_KEY_BACK || key == MOS_KEY_SOFT_RIGHT) {
            if (action == MOS_KPD_DOWN) {
                g_back_held = 1;
                g_back_since = now;
            } else if (action == MOS_KPD_UP) {
                g_back_held = 0;
            }
        }
        const int mkey = mre_key_from_mos(key);
        if (mkey == 0) {
            continue;
        }
        const u32 mact = action == MOS_KPD_UP       ? MRE_KEY_UP
                         : action == MOS_KPD_REPEAT ? MRE_KEY_REPEAT
                                                    : MRE_KEY_DOWN;
        if (mre_runtime_key(&g_mre, mact, mkey, MRE_BUDGET) != MCR_OK) {
            game_stop(mre_runtime_reason(&g_mre));
            return;
        }
    }
    if (g_back_held && now - g_back_since >= EXIT_HOLD_MS) {
        game_stop("Back held");
        mos_shell_toast(&g_ui, "Đã thoát game");
        return;
    }
    const int level = t117_power_key();
    if (level >= 0 && mos_pwrkey_feed(&g_pwr, level, now) == MOS_KEY_POWER) {
        game_stop("power key");
        mos_shell_handle(&g_ui, MOS_KEY_POWER);     /* and goes home, as on the web */
        return;
    }
    const mcr_status st = mre_runtime_tick(&g_mre, now - g_mre_t0, MRE_BUDGET);
    if (mre_runtime_exit_requested(&g_mre)) {
        game_stop("the game exited");
        return;
    }
    if (st != MCR_OK) {
        mos_log("mre: tick stopped (%d): %s\n", (int)st, mre_runtime_reason(&g_mre));
        game_stop("fault");
        mos_shell_toast(&g_ui, "Game đã dừng");
        return;
    }
    if (now - g_mre_shown >= 20u) {
        const u16 *scr = mre_runtime_screen(&g_mre);
        if (scr != MOS_NULL) {
            mos_memcpy(g_framebuffer, scr, sizeof(g_framebuffer));
            arm_panel_present(g_framebuffer, MOS_PANEL_W, MOS_PANEL_H);
        }
        g_mre_shown = now;
    }
}

/* A CPU fault: say what and where, on the screen and in the log, and keep the
 * USB log running so a PC can fetch it. */
static void fault_report(const t117_fault_info *f)
{
    static const char *const k_kind[] = {"?", "UNDEFINED INSTRUCTION", "STRAY EXCEPTION",
                                         "CODE FETCH ABORT", "DATA ABORT", "?", "?", "FIQ"};
    char line[48];
    const u16 white = MOS_RGB565(255, 255, 255);
    mos_log("FAULT %s pc %08x lr %08x addr %08x status %08x cpsr %08x\n",
            k_kind[f->kind & 7u], (unsigned)f->pc, (unsigned)f->regs[14], (unsigned)f->address,
            (unsigned)f->status, (unsigned)f->cpsr);
    for (int i = 0; i < 13; i++) {
        mos_log("r%d %08x%s", i, (unsigned)f->regs[i], i % 4 == 3 || i == 12 ? "\n" : "  ");
    }
    arm_vibrate_set(0);
    mos_audio_set_output(0);        /* nothing may start or feed the speaker now */
    if (g_fb.pixels != MOS_NULL) {
        mos_fb_fill(&g_fb, 0, 0, MOS_PANEL_W, MOS_PANEL_H, MOS_RGB565(110, 12, 24));
        mos_fb_text(&g_fb, 12, 24, "OS STOPPED", white, 3);
        mos_fb_text(&g_fb, 12, 70, k_kind[f->kind & 7u], white, 1);
        const u32 v[4] = {f->pc, f->regs[14], f->address, f->status};
        static const char *const k_name[4] = {"PC  ", "LR  ", "ADDR", "STAT"};
        for (int i = 0; i < 4; i++) {
            mos_snprintf(line, sizeof(line), "%s %08x", k_name[i], (unsigned)v[i]);
            mos_fb_text(&g_fb, 12, 96 + i * 24, line, white, 2);
        }
        mos_fb_text(&g_fb, 12, 210, "PHOTOGRAPH THIS SCREEN.", white, 1);
        mos_fb_text(&g_fb, 12, 226, "REMOVE THE BATTERY TO RESTART.", white, 1);
        arm_panel_present(g_framebuffer, MOS_PANEL_W, MOS_PANEL_H);
    }
    for (;;) {
        t117_usb_poll();
        mos_usblog_poll(&g_usblog, t117_usb_log_port(), g_log_ring, sizeof(g_log_ring), g_log_len);
    }
}

int kmain(void)
{
    /* Declaration lives in mos_platform.h indirectly; keep the signature the
     * same as the C entry point the assembly stub calls. */
    /* Caches first (MOS_DCACHE builds only), before any driver runs. */
    const int dcache = t117_cache_init();
    t117_vectors_install();
    t117_on_fault(fault_report);
    mos_fb_attach(&g_fb, g_framebuffer, MOS_PANEL_W, MOS_PANEL_H);

    mos_usblog_init(&g_usblog);     /* the boot log goes out from the start */
    mos_log("MasstelOS payload %s\n", "0.1");
    mos_log("cache: D-cache %s\n", dcache ? "on (MMU, RAM write-back)" : "off");
    mos_ui_draw_splash(&g_fb, 100);

    /* Hardware detection: record the platform this payload runs on, then build
     * the registry from the board table. On the TA-1272 every row is UNKNOWN
     * today, so nothing reaches AVAILABLE - that is the truth, not a failure.
     * The summary lands in the in-RAM log ring, which a debugger can read while
     * there is still no UART driver. */
    /* Pins and SPI1 first, then the registry runs the GC9305 init through the
     * attached bus; the backlight comes on only if the panel answered. */
    t117_board_init();
    const int pwr_rc = t117_power_key_init();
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

    /* Speaker: only announced here; it opens with the first sound. */
    mos_log("audio: %s\n", t117_audio_init() == 0 ? "ready" : "no SC2720 answer");

    mos_log("power key: %s\n", pwr_rc == 0 ? "ok" : "no PMIC answer");
    mos_shell_init(&g_ui);
    mos_shell_set_diag(diag_line);
    mos_shell_set_diag_key(diag_key_fn);
    mos_pwrkey_init(&g_pwr);
    if (have_image) {
        mos_shell_set_games(&g_ui, &img);
    }
    card_mount();
    mos_shell_store_changed(&g_ui);     /* Settings kept on the card */
    mos_shell_sd_changed(&g_ui);        /* File manager, card shortcuts, alarm */

    for (;;) {
        if (g_mre_active) {
            /* a game owns the screen and the keys */
            clock_poll();
            t117_usb_poll();
            mos_usblog_poll(&g_usblog, t117_usb_log_port(), g_log_ring, sizeof(g_log_ring),
                            g_log_len);
            mos_shell_tick(&g_ui, t117_millis());   /* alarm vibration keeps going */
            t117_audio_poll();
            step_game();
            continue;
        }
        step_launch();
        if (mos_shell_needs_frames(&g_ui)) {
            g_need_redraw = 1;          /* loading bar, Diagnostics, editors, toasts */
        }
        if (g_need_redraw) {
            /* draw_frame returns 1 while a transition is still animating; keep
             * redrawing until it settles. */
            g_need_redraw = draw_frame();
        }
        battery_poll();
        clock_poll();
        t117_usb_poll();
        mos_usblog_poll(&g_usblog, t117_usb_log_port(), g_log_ring, sizeof(g_log_ring), g_log_len);
        if (mos_shell_tick(&g_ui, t117_millis())) {
            g_need_redraw = 1;          /* SOS blink: status bar and torch screen */
        }
        int key = arm_key_poll();
        if (key == MOS_KEY_NONE) {
            const int level = t117_power_key();
            if (level >= 0) {
                key = mos_pwrkey_feed(&g_pwr, level, t117_millis());
            }
        }
        if (key != MOS_KEY_NONE) {
            const int action = mos_shell_handle(&g_ui, key);
            g_need_redraw = 1;
            if (action == MOS_UI_PLAY && have_image) {
                play_selected(&img);
            } else if (action == MOS_UI_EXIT) {
                mos_log("exit requested (nothing to return to yet)\n");
            }
        } else if (g_idle_on && !t117_audio_starting() && !g_need_redraw && g_ui.anim_phase == 0 &&
                   !mos_shell_needs_frames(&g_ui) && !g_loading && g_ui.screen != MOS_SCREEN_SNAKE &&
                   !g_ui.ringing && !(g_ui.torch_on && g_ui.torch_sos) &&
                   !(g_ui.screen == MOS_SCREEN_STOPWATCH && g_ui.stopwatch.running)) {
            /* nothing to draw and no key: sleep until the next tick */
            t117_idle();
            g_idle_sleeps++;
        }
        g_ticks++;
    }
    return 0;
}
