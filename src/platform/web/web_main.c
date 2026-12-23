/* Francis's OS - web emulator (WebAssembly).
 *
 * The same OS code as the phone payload and the Windows emulator, built for
 * wasm32 so it runs in a browser, phone browsers included. Only this file is
 * web-specific: like src/platform/win32 it implements the mos_platform hooks,
 * and the page (tools/web/shell.html) draws the 240x320 RGB565 frame on a
 * canvas and feeds the keypad.
 *
 * A browser cannot block, so instead of a main loop the page calls in:
 *   web_init()                     once
 *   web_set_time(...)              once a second (shell clock)
 *   web_key(down, key)             per key press/release (MOS_KEY_*)
 *   web_step(now_ms)               every animation frame; returns 1 when the
 *                                  frame changed and should be redrawn
 *   web_vxp_buffer(size)           space for a .vxp chosen on the page
 *   web_vxp_start(size)            runs it in the MRE runtime (MCR)
 *   web_vxp_stop()                 back to the launcher
 *   web_set_limit(on)              1 = behave like a real Nokia 215 4G (below)
 *
 * Not available here: the integer-Java games from games.img (SNAKE). The JVM
 * runs a game as one blocking loop, which a browser tab cannot do; selecting
 * one shows a message instead of freezing the page.
 *
 * Freestanding like the payload: no libc, the build passes -DMOS_FREESTANDING.
 */
#include "mos_audio.h"
#include "mos_fb.h"
#include "mos_image.h"
#include "mos_launcher.h"
#include "mos_lcd.h"
#include "mos_printf.h"
#include "mos_pwrkey.h"
#include "mos_platform.h"
#include "mos_shell.h"
#include "mos_string.h"
#include "mre_runtime.h"

#define WEB_EXPORT(name) __attribute__((export_name(name)))
#define WEB_IMPORT(name) __attribute__((import_module("env"), import_name(name)))

WEB_IMPORT("js_log") void js_log(const char *text, unsigned len);
WEB_IMPORT("js_now") u32 js_now(void);
WEB_IMPORT("js_settings_read") int js_settings_read(u8 *dst, int cap);
WEB_IMPORT("js_settings_write") int js_settings_write(const u8 *src, int len);
/* The virtual memory card: files the user copied onto it in the page, kept in
 * the browser. Names are UTF-8, NUL-terminated (mos_sd.h has the contract). */
WEB_IMPORT("js_sd_present") int js_sd_present(void);
WEB_IMPORT("js_sd_count") int js_sd_count(void);
WEB_IMPORT("js_sd_entry") int js_sd_entry(int index, char *name, int cap, u32 *size);
WEB_IMPORT("js_sd_read") int js_sd_read(const char *name, u32 off, u8 *dst, u32 len);
WEB_IMPORT("js_sd_write") int js_sd_write(const char *name, const u8 *src, u32 len);
WEB_IMPORT("js_sd_remove") int js_sd_remove(const char *name);
WEB_IMPORT("js_sd_rename") int js_sd_rename(const char *from, const char *to);

static int web_sd_present(void *ctx) { (void)ctx; return js_sd_present(); }
static int web_sd_count(void *ctx) { (void)ctx; return js_sd_count(); }
static int web_sd_entry(void *ctx, int index, char *name, int cap, u32 *size)
{
    (void)ctx;
    return js_sd_entry(index, name, cap, size);
}
static int web_sd_read(void *ctx, const char *name, u32 off, u8 *dst, u32 len)
{
    (void)ctx;
    return js_sd_read(name, off, dst, len);
}
static int web_sd_write(void *ctx, const char *name, const u8 *src, u32 len)
{
    (void)ctx;
    return js_sd_write(name, src, len);
}
static int web_sd_remove(void *ctx, const char *name)
{
    (void)ctx;
    return js_sd_remove(name);
}
static int web_sd_rename(void *ctx, const char *from, const char *to)
{
    (void)ctx;
    return js_sd_rename(from, to);
}
static const mos_sd_ops g_sd_ops = {web_sd_present, web_sd_count, web_sd_entry, web_sd_read,
                                    web_sd_write,   web_sd_remove, web_sd_rename};

#define PANEL_W 240
#define PANEL_H 320

static u16 g_pixels[PANEL_W * PANEL_H];    /* what the OS or game drew */
static u16 g_panel[PANEL_W * PANEL_H];     /* what the emulated panel shows; the page draws this */
static mos_fb g_fb;
static mos_shell g_shell;
static mos_image g_img;
static int g_have_image;
static int g_need_redraw;
static int g_last_second = -1;

/* Launcher keys (shell) */
#define KEY_QUEUE_LEN 32
static int g_keys[KEY_QUEUE_LEN];
static int g_key_head;
static int g_key_tail;

static void push_key(int key)
{
    const int next = (g_key_head + 1) % KEY_QUEUE_LEN;
    if (next != g_key_tail) {
        g_keys[g_key_head] = key;
        g_key_head = next;
    }
}

static int pop_key(void)
{
    int key;
    if (g_key_tail == g_key_head) {
        return MOS_KEY_NONE;
    }
    key = g_keys[g_key_tail];
    g_key_tail = (g_key_tail + 1) % KEY_QUEUE_LEN;
    return key;
}

/* MRE key events keep DOWN/UP so a held key stays down between timer ticks,
 * the same scheme as the Windows emulator. */
#define MRE_EV_LEN 64
static struct {
    int action;
    int key;
} g_mre_ev[MRE_EV_LEN];
static int g_mre_head;
static int g_mre_tail;

static void push_mre_ev(int action, int key)
{
    const int next = (g_mre_head + 1) % MRE_EV_LEN;
    if (next != g_mre_tail) {
        g_mre_ev[g_mre_head].action = action;
        g_mre_ev[g_mre_head].key = key;
        g_mre_head = next;
    }
}

static int pop_mre_ev(int *action, int *key)
{
    if (g_mre_tail == g_mre_head) {
        return 0;
    }
    *action = g_mre_ev[g_mre_tail].action;
    *key = g_mre_ev[g_mre_tail].key;
    g_mre_tail = (g_mre_tail + 1) % MRE_EV_LEN;
    return 1;
}

/* ------------------------------------------------------ platform hooks -- */

/* The last 4 KiB of the log, for the Diagnostics screen. */
static char g_log_ring[4096];
static u32 g_log_len;

static void web_uart_write(const char *data, unsigned len)
{
    js_log(data, len);
    for (unsigned i = 0; i < len; i++) {
        g_log_ring[g_log_len % sizeof(g_log_ring)] = data[i];
        g_log_len++;
    }
}

static void web_panel_present(const u16 *pixels, int width, int height)
{
    (void)pixels;
    (void)width;
    (void)height;
    g_need_redraw = 1;     /* the page reads g_pixels after web_step */
}

static int web_key_poll(void)
{
    return pop_key();
}

static u32 web_millis(void)
{
    return js_now();
}

static void web_halt(void)
{
}

/* Torch: the page draws an LED on the phone body from web_torch(). */
static int g_torch_level_shown;

static int web_torch_set(int on, int level)
{
    g_torch_level_shown = on ? (level < 1 ? 1 : level) : 0;
    return 0;
}

/* The page's clock, shifted by what Clock > Đặt giờ set (the browser's own
 * clock cannot be changed from here). */
static mos_datetime g_js_now;
static s64 g_time_offset;            /* seconds */

static s64 dt_seconds(const mos_datetime *t)
{
    return (s64)mos_datetime_minutes(t) * 60 + t->second;
}

static int web_time_set(const mos_datetime *t)
{
    if (!mos_datetime_valid(t) || !mos_datetime_valid(&g_js_now)) {
        return -1;
    }
    const s64 off = dt_seconds(t) - dt_seconds(&g_js_now);
    if (off > 0x7fffffffLL || off < -0x7fffffffLL) {
        return -1;
    }
    g_time_offset = off;
    return 0;
}

/* Vibrator: the page shakes the phone while it is on. */
static int g_vibe_shown;

static int web_vibrate_set(int on)
{
    g_vibe_shown = on != 0;
    return 0;
}

static const mos_platform g_platform = {web_uart_write,
                                        web_panel_present,
                                        web_key_poll,
                                        web_millis,
                                        web_halt,
                                        js_settings_read,
                                        js_settings_write,
                                        web_torch_set,
                                        web_vibrate_set,
                                        web_time_set};
const mos_platform *mos_plat = &g_platform;

/* ---------------------------------------------------------- MRE (.vxp) -- */

/* Same budget per callback as the Windows emulator. */
#define MRE_BUDGET 2000000u
/* Guest memory for one app. mre_runtime_backing_bytes() is checked at start. */
static u8 g_mre_backing[8u * 1024u * 1024u];
static u8 g_vxp_file[4u * 1024u * 1024u];
static mre_runtime g_mre;
static int g_mre_active;
static u32 g_mre_t0;
static char g_status[128];

/* --------------------------------------------- Nokia 215 4G limit mode --
 *
 * With the limit on, a game gets what the phone could give it, so a game that
 * is smooth in the browser but too heavy for the phone shows it here:
 *
 *   RAM    5 MiB per app, chosen by the author (2026-12-17). The phone has
 *          64 MB LPDDR2 (CONFIRMED: firmware config "64MB", public specs). The
 *          OS runs as a RAM payload loaded through FDL, without the stock
 *          kernel or modem stack, and the payload window in src/boot/link.ld is
 *          32 MiB, so 5 MiB for one game is well inside it (INFERRED; fpdoom
 *          runs Doom, ~4 MB, the same way on UMS9117). Free RAM after the
 *          bootloader is still UNMEASURED. docs/mcr/MCR_MEMORY_BUDGET.md keeps
 *          its more cautious 2 MiB profile. An app that does not fit fails to
 *          open or sees vm_malloc fail, as it would on the phone.
 *   CPU    the T117 is one Cortex-A7 at 1 GHz (CONFIRMED by public spec
 *          tables). On the phone our MCR interprets the game's ARM code, so the
 *          work of a callback is charged as phone time:
 *            LIM_NS_PER_INSN  per guest instruction   (ESTIMATE: ~40 cycles of
 *                             interpreter dispatch on an in-order A7)
 *            LIM_NS_PER_PIXEL per pixel the runtime writes (ESTIMATE: LPDDR2
 *                             x16, read-modify-write of RGB565)
 *            LIM_NS_PER_CALL  per vm_* API call       (ESTIMATE)
 *          While that time has not passed, no callback runs: timers fire late
 *          and frames drop, the way an overloaded phone behaves.
 *   LCD    the panel link as the TA-1272 payload drives it now, for the OS and
 *          for games alike (mos_lcd_send_us in lcd_dcs.c): a frame identical
 *          to the one on the panel is not sent; a changed frame goes out by
 *          LCDC DMA, the whole 240x320 at 48 MHz SPI (~29 ms, so at most ~34
 *          frames/s), or, if the LCDC does not come up on the phone, as the
 *          changed rectangle one byte at a time (~0.3 s for the whole panel).
 *          While a frame is going out the panel keeps the previous one; the
 *          newest frame drawn meanwhile goes next. SPI clock: RESEARCHED
 *          (fpdoom); bits a pixel and the byte cost: ESTIMATE.
 *
 * Nothing here is measured on the phone; the numbers are a test fixture for
 * "would this run", not a promise. Change them in one place. */
#define LIM_BACKING_BYTES (5u * 1024u * 1024u)
#define LIM_NS_PER_INSN   40u
#define LIM_NS_PER_PIXEL  4u
#define LIM_NS_PER_CALL   300u

static int g_limit;
static u32 g_busy_until;      /* ms: the emulated CPU is busy until then */
static int g_panel_path = MOS_LCD_PATH_DMA;
static int g_panel_pending;   /* a new frame is waiting for the panel */
static u64 g_panel_free_us;   /* the panel link is busy until then */
static u32 g_panel_last_us;   /* time the last frame took on the link */
static u32 g_panel_sent;      /* frames sent, since start */
static u32 g_panel_dropped;   /* frames replaced by a newer one while waiting */
static u32 g_backing_used;    /* bytes of backing handed to this app */
/* One-second windows for the page's meters. */
static u32 g_win_start;
static u32 g_win_busy_us;
static u32 g_win_frames;
static u32 g_cpu_load;        /* percent, last full window */
static u32 g_fps;             /* frames shown, last full window */
static u32 g_skipped;         /* callbacks deferred because the CPU was busy */

typedef struct {
    u32 insns;
    u32 calls;
    u32 pixels;
} work_mark;

static work_mark mark_now(void)
{
    work_mark m;
    m.insns = g_mre.cpu.insns;
    m.calls = g_mre.api.calls;
    m.pixels = mre_runtime_pixels_written(&g_mre);
    return m;
}

/* Phone time, in microseconds, of the work done since `from`. */
static u32 work_us(work_mark from)
{
    const work_mark to = mark_now();
    const u64 ns = (u64)(to.insns - from.insns) * LIM_NS_PER_INSN +
                   (u64)(to.pixels - from.pixels) * LIM_NS_PER_PIXEL +
                   (u64)(to.calls - from.calls) * LIM_NS_PER_CALL;
    const u64 us = ns / 1000u;
    return us > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)us;
}

static void charge(u32 now, u32 us)
{
    g_win_busy_us += us;
    if (!g_limit) {
        return;
    }
    const u32 start = (s32)(g_busy_until - now) > 0 ? g_busy_until : now;
    g_busy_until = start + (us + 999u) / 1000u;
}

static void meter_tick(u32 now)
{
    if (g_win_start == 0 || (s32)(now - g_win_start) < 0) {
        g_win_start = now;
    }
    const u32 span = now - g_win_start;
    if (span >= 1000u) {
        const u32 load = (u32)((u64)g_win_busy_us / 10u / span);
        g_cpu_load = load;
        g_fps = g_win_frames * 1000u / span;
        g_win_start = now;
        g_win_busy_us = 0;
        g_win_frames = 0;
    }
}

/* Hands the newest frame to the emulated panel. Returns 1 when the page has
 * a new picture to draw. Without the limit every changed frame shows at once;
 * with it, a frame waits while the link is busy. */
static int panel_present(u32 now)
{
    if (g_need_redraw) {
        if (g_panel_pending) {
            g_panel_dropped++;
        }
        g_panel_pending = 1;
        g_need_redraw = 0;
    }
    if (!g_panel_pending) {
        return 0;
    }
    const u64 now_us = (u64)now * 1000u;
    if (g_limit && g_panel_free_us > now_us) {
        return 0;
    }
    g_panel_pending = 0;
    int x;
    int y;
    int rw;
    int rh;
    if (!mos_lcd_changed_rect(g_pixels, g_panel, PANEL_W, PANEL_H, &x, &y, &rw, &rh)) {
        return 0;                       /* same picture: nothing goes out */
    }
    for (int row = y; row < y + rh; row++) {
        mos_memcpy(&g_panel[row * PANEL_W + x], &g_pixels[row * PANEL_W + x],
                   (size_t)rw * sizeof(u16));
    }
    g_win_frames++;
    g_panel_sent++;
    g_panel_last_us = mos_lcd_send_us(g_panel_path, rw, rh, PANEL_W, PANEL_H);
    if (g_limit) {
        /* A frame that was already waiting starts the moment the link frees
         * (within one browser step), not at this step's later time. */
        u64 start = now_us;
        if (g_panel_free_us != 0 && now_us - g_panel_free_us < 20000u) {
            start = g_panel_free_us;
        }
        g_panel_free_us = start + g_panel_last_us;
    }
    return 1;
}

static void set_status(const char *a, const char *b)
{
    g_status[0] = '\0';
    mos_strlcpy(g_status, a, sizeof(g_status));
    if (b != MOS_NULL) {
        const size_t used = mos_strlen(g_status);
        mos_strlcpy(g_status + used, b, sizeof(g_status) - used);
    }
}

static void draw_message(const char *title, const char *line1, const char *line2)
{
    mos_fb_fill(&g_fb, 12, 110, PANEL_W - 24, 92, MOS_RGB565(20, 30, 46));
    mos_fb_fill(&g_fb, 12, 110, PANEL_W - 24, 3, MOS_RGB565(255, 190, 90));
    mos_fb_text(&g_fb, 22, 124, title, MOS_RGB565(255, 240, 220), 2);
    mos_fb_text(&g_fb, 22, 152, line1, MOS_RGB565(200, 220, 235), 1);
    if (line2 != MOS_NULL) {
        mos_fb_text(&g_fb, 22, 166, line2, MOS_RGB565(200, 220, 235), 1);
    }
    mos_fb_text(&g_fb, 22, 186, "BACK = RETURN", MOS_RGB565(150, 220, 230), 1);
    g_need_redraw = 1;
}

/* Power key level from the page (End, or the ⏻ button); web_step turns it
 * into events with mos_pwrkey. */
static int g_power_level;
static mos_pwrkey g_pwr;

/* Diagnostics screen (hold the power key): the emulator's state, then the
 * log ring. */
#define WEB_DIAG_STATUS 5

static int web_diag_line(int i, char *out, int cap)
{
    if (i < WEB_DIAG_STATUS) {
        switch (i) {
        case 0:
            mos_strlcpy(out, "Trình giả lập web (không phải máy thật)", (size_t)cap);
            return 1;
        case 1:
            mos_snprintf(out, (size_t)cap, "Chế độ: %s",
                         g_limit ? "giới hạn như Nokia 215 4G" : "không giới hạn");
            return 1;
        case 2:
            mos_snprintf(out, (size_t)cap, "Màn hình giả lập: %s, %u khung/giây, khung cuối %u us",
                         g_panel_path == MOS_LCD_PATH_BYTES ? "gửi từng byte" : "LCDC/DMA",
                         (unsigned)g_fps, (unsigned)g_panel_last_us);
            return 1;
        case 3:
            mos_snprintf(out, (size_t)cap, "Game: %s", g_mre_active ? "đang chạy" : "không");
            return 1;
        default:
            mos_strlcpy(out, "-- Log, mới nhất ở cuối --", (size_t)cap);
            return 1;
        }
    }
    const int n = mos_log_ring_lines(g_log_ring, sizeof(g_log_ring), g_log_len, -1, MOS_NULL, 0);
    const int k = i - WEB_DIAG_STATUS;
    if (k >= n) {
        return 0;
    }
    mos_log_ring_lines(g_log_ring, sizeof(g_log_ring), g_log_len, k, out, cap);
    return 1;
}

/* ------------------------------------------------------------- exports -- */

WEB_EXPORT("web_framebuffer") u16 *web_framebuffer(void)
{
    return g_panel;
}

WEB_EXPORT("web_status") const char *web_status(void)
{
    return g_status;
}

/* games.img for the launcher, copied in by the page before web_init. */
static u8 g_image_bytes[64u * 1024u];
static u32 g_image_size;

WEB_EXPORT("web_images_buffer") u8 *web_images_buffer(u32 size)
{
    if (size > sizeof(g_image_bytes)) {
        return MOS_NULL;
    }
    g_image_size = size;
    return g_image_bytes;
}

WEB_EXPORT("web_init") int web_init(void)
{
    mos_fb_attach(&g_fb, g_pixels, PANEL_W, PANEL_H);
    mos_shell_set_diag(web_diag_line);
    mos_pwrkey_init(&g_pwr);
    mos_audio_init();
    mos_audio_set_level(MOS_AUDIO_LEVEL_MAX);   /* the computer has a volume of its own */
    mos_shell_init(&g_shell);
    mos_sd_set_ops(&g_sd_ops, MOS_NULL);
    g_have_image = 0;
    if (g_image_size > 0 && mos_image_parse(&g_img, g_image_bytes, g_image_size)) {
        g_have_image = 1;
        mos_shell_set_games(&g_shell, &g_img);
        mos_log("image: %u games\n", (unsigned)g_img.count);
    }
    mos_shell_sd_changed(&g_shell);
    mos_ui_draw_splash(&g_fb, 100);
    set_status("ready", MOS_NULL);
    g_need_redraw = 1;
    return g_have_image;
}

WEB_EXPORT("web_set_time") void web_set_time(int y, int mo, int d, int h, int mi, int s)
{
    const mos_datetime js = {y, mo, d, h, mi, s};
    g_js_now = js;
    mos_datetime t = js;
    if (g_time_offset != 0 && mos_datetime_valid(&t)) {
        mos_datetime_add_seconds(&t, (s32)g_time_offset);
    }
    mos_shell_set_time(&g_shell, t.year, t.month, t.day, t.hour, t.minute, t.second);
}

/* down = 1 press, 0 release, 2 auto-repeat. */
/* Leaving a game: Back held for EXIT_HOLD_MS stops it, the way a Nokia's
 * End key leaves an app. A short press still goes to the game, so games that
 * use Back keep working; a game with no Exit of its own cannot trap the
 * user. While Back is held a bar grows across the top of the screen. */
#define EXIT_HOLD_MS 1500u
#define EXIT_HINT_MS 300u
static int g_back_held;
static u32 g_back_since;

WEB_EXPORT("web_key") void web_key(int down, int key)
{
    if (key == MOS_KEY_POWER) {
        g_power_level = down != 0;
        return;
    }
    if (key <= MOS_KEY_NONE || key > MOS_KEY_HASH) {
        return;
    }
    if (g_mre_active) {
        if (key == MOS_KEY_BACK && down == 1) {
            g_back_held = 1;
            g_back_since = js_now();
        } else if (key == MOS_KEY_BACK && down == 0) {
            g_back_held = 0;
        }
        push_mre_ev(down == 0 ? (int)MRE_KEY_UP : (down == 2 ? (int)MRE_KEY_REPEAT : (int)MRE_KEY_DOWN),
                    key);
        return;
    }
    if (down) {
        push_key(key);
    }
}

static int g_message_shown;

static u32 g_now; /* set at the top of web_step, used for UI animations */

static int vxp_start(u32 size, int year, int mon, int day, int hour, int min, int sec);

/* Loading a .vxp the shell asked for (File manager or a Games shortcut): read
 * it from the card in slices, one per frame, so the loading bar moves; start
 * it once the shell's loading screen has been up long enough. */
#define LOAD_SLICE (256u * 1024u)
static int g_loading;
static u32 g_load_off;
static u32 g_load_size;
static char g_load_name[MOS_SD_NAME_LEN];

static void step_launch(void)
{
    char name[MOS_SD_NAME_LEN];
    if (!mos_shell_launch_pending(&g_shell, name, sizeof(name))) {
        g_loading = 0;                      /* idle, or the user cancelled */
        return;
    }
    g_need_redraw = 2;
    if (!g_loading || mos_strcmp(name, g_load_name) != 0) {
        u32 size = 0;
        if (!mos_sd_find(name, &size) || size == 0) {
            mos_shell_launch_result(&g_shell, 0, "Không đọc được tệp trên thẻ nhớ");
            return;
        }
        if (size > sizeof(g_vxp_file)) {
            mos_shell_launch_result(&g_shell, 0, "Tệp quá lớn (tối đa 4 MB)");
            return;
        }
        mos_strlcpy(g_load_name, name, sizeof(g_load_name));
        g_load_size = size;
        g_load_off = 0;
        g_loading = 1;
    }
    if (g_load_off < g_load_size) {
        const u32 want = g_load_size - g_load_off < LOAD_SLICE ? g_load_size - g_load_off : LOAD_SLICE;
        const int got = mos_sd_read(name, g_load_off, g_vxp_file + g_load_off, want);
        if (got <= 0) {
            g_loading = 0;
            mos_shell_launch_result(&g_shell, 0, "Không đọc được tệp trên thẻ nhớ");
            return;
        }
        g_load_off += (u32)got;
        mos_shell_launch_progress(&g_shell, (int)(g_load_off * 100u / g_load_size));
        return;
    }
    if (!mos_shell_launch_ready(&g_shell)) {
        return;
    }
    g_loading = 0;
    mos_log("== card: %s (%u bytes) ==\n", name, (unsigned)g_load_size);
    if (vxp_start(g_load_size, g_shell.year, g_shell.month, g_shell.day, g_shell.hour,
                  g_shell.minute, g_shell.second) == 0) {
        const mcr_container *c = mre_runtime_container(&g_mre);
        mos_shell_launch_result(&g_shell, 1, c != MOS_NULL ? c->name : MOS_NULL);
    } else {
        mos_shell_launch_result(&g_shell, 0, mre_runtime_reason(&g_mre));
    }
}

static void step_shell(void)
{
    int key;
    /* A game started from the card stopped on its own (a fault): back to the
     * screen it was opened from. */
    if (g_shell.launch_state == 2 && !g_mre_active) {
        mos_shell_game_ended(&g_shell);
        mos_shell_toast(&g_shell, "Game đã dừng");
        g_need_redraw = 2;
    }
    if (g_shell.second != g_last_second) {
        g_last_second = g_shell.second;
        if (g_shell.screen == MOS_SCREEN_HOME || g_shell.screen == MOS_SCREEN_CLOCK) {
            g_need_redraw = 2;
        }
    }
    if (g_shell.screen == MOS_SCREEN_STOPWATCH && g_shell.stopwatch.running) {
        g_need_redraw = 2;
    }
    while ((key = pop_key()) != MOS_KEY_NONE) {
        int action;
        if (g_message_shown) {
            g_message_shown = 0;
            g_need_redraw = 2;
            if (key == MOS_KEY_BACK || key == MOS_KEY_OK) {
                continue;
            }
        }
        action = mos_shell_handle(&g_shell, key);
        g_need_redraw = 2;
        if (action == MOS_UI_PLAY) {
            mos_shell_draw(&g_shell, &g_fb);
            draw_message("NOT ON WEB", "Java games run in a", "blocking loop. Use .vxp.");
            g_message_shown = 1;
        }
    }
    step_launch();
    if (mos_shell_needs_frames(&g_shell)) {
        g_need_redraw = 2;                  /* loading dots, a note, the editor */
    }
    /* Redraw when something changed or while an open/close animation plays. */
    if (g_need_redraw == 2 || g_shell.anim_phase != 0) {
        /* Something was drawn either way: the last call of a transition
         * draws the settled screen, which must reach the panel too. */
        g_need_redraw = mos_shell_draw_anim(&g_shell, &g_fb, g_now)
                            ? 2   /* keep the frame loop running until it finishes */
                            : 1;
        if (g_message_shown) {
            draw_message("NOT ON WEB", "Java games run in a", "blocking loop. Use .vxp.");
        }
    }
}

static void stop_mre(const char *why)
{
    g_mre_active = 0;
    mre_runtime_close(&g_mre);
    set_status("stopped: ", why);
    mos_shell_game_ended(&g_shell);
    mos_shell_draw(&g_shell, &g_fb);
    g_need_redraw = 1;
}

/* Back held long enough: leave the game. Returns 1 when it did. Runs before
 * the limit-mode check, so even a game that keeps the CPU busy can be left. */
static int exit_by_hold(u32 now)
{
    if (!g_back_held) {
        return 0;
    }
    if (now - g_back_since < EXIT_HOLD_MS) {
        return 0;
    }
    g_back_held = 0;
    g_mre_head = g_mre_tail = 0;            /* the held Back is not delivered */
    stop_mre("Back held");
    mos_shell_toast(&g_shell, "Đã thoát game");
    g_need_redraw = 2;
    return 1;
}

/* While Back is held: a 4 px bar across the top, over the game's frame. */
static void draw_exit_hint(u32 now)
{
    if (!g_back_held || now - g_back_since < EXIT_HINT_MS) {
        return;
    }
    u32 held = now - g_back_since;
    if (held > EXIT_HOLD_MS) {
        held = EXIT_HOLD_MS;
    }
    const u32 w = PANEL_W * (held - EXIT_HINT_MS) / (EXIT_HOLD_MS - EXIT_HINT_MS);
    for (u32 y = 0; y < 4u; y++) {
        for (u32 x = 0; x < PANEL_W; x++) {
            g_pixels[y * PANEL_W + x] = x < w ? MOS_RGB565(64, 156, 255) : MOS_RGB565(20, 28, 40);
        }
    }
    g_need_redraw = 1;
}

static void step_mre_body(u32 now);

static void step_mre(u32 now)
{
    if (exit_by_hold(now)) {
        return;
    }
    step_mre_body(now);
    if (g_mre_active) {
        draw_exit_hint(now);
    }
}

static void step_mre_body(u32 now)
{
    int action;
    int key;
    mcr_status st;

    /* Limit mode: the phone's CPU is still on the last callback. Keys wait
     * in the queue, timers fire late, the screen keeps its last frame. */
    if (g_limit && (s32)(g_busy_until - now) > 0) {
        g_skipped++;
        return;
    }

    while (pop_mre_ev(&action, &key)) {
        const int mkey = mre_key_from_mos(key);
        if (mkey == 0) {
            continue;
        }
        const work_mark m = mark_now();
        st = mre_runtime_key(&g_mre, (u32)action, mkey, MRE_BUDGET);
        charge(now, work_us(m));
        if (st != MCR_OK) {
            set_status("key stopped the app: ", mre_runtime_reason(&g_mre));
            mos_log("mre: key %d stopped (%d): %s pc=0x%x\n", mkey, (int)st,
                    mre_runtime_reason(&g_mre), (unsigned)g_mre.cpu.stop_pc);
            g_mre_active = 0;
            break;
        }
    }
    if (g_mre_active) {
        const work_mark m = mark_now();
        st = mre_runtime_tick(&g_mre, now - g_mre_t0, MRE_BUDGET);
        charge(now, work_us(m));
        if (mre_runtime_exit_requested(&g_mre)) {
            stop_mre("the game exited");
            return;
        }
        if (st != MCR_OK) {
            set_status("app stopped: ", mre_runtime_reason(&g_mre));
            mos_log("mre: tick stopped (%d): %s pc=0x%x op=0x%x addr=0x%x\n", (int)st,
                    mre_runtime_reason(&g_mre), (unsigned)g_mre.cpu.stop_pc,
                    (unsigned)g_mre.cpu.last_opcode, (unsigned)g_mre.cpu.stop_addr);
            g_mre_active = 0;
        }
    }
    /* What the game shows: copied every step (150 KB), because a game may
     * draw into its base layer without flushing. panel_present decides what
     * reaches the panel and when. */
    {
        const u16 *scr = mre_runtime_screen(&g_mre);
        if (scr != MOS_NULL) {
            mos_memcpy(g_pixels, scr, sizeof(g_pixels));
            g_need_redraw = 1;
        }
    }
}

/* The splash stays up this long, like the phone's boot screen. */
#define SPLASH_MS 1200u
static u32 g_splash_until;
static int g_splash_done;

WEB_EXPORT("web_step") int web_step(u32 now)
{
    g_now = now;
    if (!g_splash_done) {
        if (g_splash_until == 0) {
            g_splash_until = now + SPLASH_MS;
        }
        if ((s32)(now - g_splash_until) < 0) {
            return panel_present(now);
        }
        g_splash_done = 1;
        g_need_redraw = 2;
        g_key_head = g_key_tail = 0;     /* keys pressed during boot are dropped */
    }
    {
        const int pk = mos_pwrkey_feed(&g_pwr, g_power_level, now);
        if (pk == MOS_KEY_POWER && g_mre_active) {
            stop_mre("power key");           /* the red key leaves the app */
            push_key(MOS_KEY_POWER);
        } else if (pk != MOS_KEY_NONE && !g_mre_active) {
            push_key(pk);
        }
    }
    if (mos_shell_tick(&g_shell, now) && !g_mre_active) {
        g_need_redraw = 2;                   /* SOS blink */
    }
    if (g_mre_active) {
        step_mre(now);
    } else {
        step_shell();
    }
    meter_tick(now);
    return panel_present(now);
}

WEB_EXPORT("web_vxp_buffer") u8 *web_vxp_buffer(u32 size)
{
    return size <= sizeof(g_vxp_file) ? g_vxp_file : MOS_NULL;
}

WEB_EXPORT("web_vxp_active") int web_vxp_active(void)
{
    return g_mre_active;
}

/* Opens and starts the .vxp in g_vxp_file. Returns 0 on success, otherwise an
 * mcr_status; web_status() and mre_runtime_reason() say why. */
static int vxp_start(u32 size, int year, int mon, int day, int hour, int min, int sec)
{
    mcr_status st;

    if (g_mre_active) {
        stop_mre("replaced");
    }
    if ((u32)sizeof(g_mre_backing) < mre_runtime_backing_bytes()) {
        set_status("backing block too small", MOS_NULL);
        return (int)MCR_ERR_ARG;
    }
    g_mre_head = g_mre_tail = 0;
    g_back_held = 0;
    g_backing_used = g_limit ? LIM_BACKING_BYTES : (u32)sizeof(g_mre_backing);
    st = mre_runtime_init(&g_mre);
    if (st == MCR_OK) {
        st = mre_runtime_open(&g_mre, g_vxp_file, size, g_mre_backing, g_backing_used);
    }
    if (st != MCR_OK) {
        set_status(g_limit ? "too big for the 5 MiB game limit: " : "cannot open: ",
                   mre_runtime_reason(&g_mre));
        return (int)st;
    }
    {
        const mcr_container *c = mre_runtime_container(&g_mre);
        mos_log("mre: %s by %s, %u resource(s)\n", c->name[0] ? c->name : "(no name)",
                c->developer[0] ? c->developer : "(no developer)", (unsigned)c->res_count);
    }
    mre_runtime_set_time(&g_mre, year, mon, day, hour, min, sec);
    g_busy_until = js_now();
    g_skipped = 0;
    {
        const work_mark m = mark_now();
        st = mre_runtime_run(&g_mre, 4000000u);
        if (st == MCR_OK && !mre_runtime_exit_requested(&g_mre)) {
            st = mre_runtime_start(&g_mre, MRE_BUDGET);
        }
        /* Start-up work counts too: a heavy game loads slowly on the phone. */
        charge(js_now(), work_us(m));
    }
    if (st != MCR_OK) {
        set_status("start failed: ", mre_runtime_reason(&g_mre));
        mos_log("mre: start stopped (%d): %s pc=0x%x op=0x%x\n", (int)st,
                mre_runtime_reason(&g_mre), (unsigned)g_mre.cpu.stop_pc,
                (unsigned)g_mre.cpu.last_opcode);
        mos_memcpy(g_pixels, mre_runtime_screen(&g_mre), sizeof(g_pixels));
        g_need_redraw = 1;
        return (int)st;
    }
    g_mre_active = 1;
    g_mre_t0 = js_now();
    set_status("running", MOS_NULL);
    return 0;
}

WEB_EXPORT("web_vxp_start") int web_vxp_start(u32 size, int year, int mon, int day,
                                              int hour, int min, int sec)
{
    return vxp_start(size, year, mon, day, hour, min, sec);
}

/* The page changed the card: inserted, removed, or files added/deleted. */
WEB_EXPORT("web_sd_changed") void web_sd_changed(void)
{
    mos_shell_sd_changed(&g_shell);
    if (!g_mre_active) {
        g_need_redraw = 2;
    }
}

WEB_EXPORT("web_vxp_stop") void web_vxp_stop(void)
{
    if (g_mre_active) {
        stop_mre("closed");
    }
}

/* ---------------------------------------------------------------- audio -- */

/* The page pulls mono 16-bit samples at MOS_AUDIO_RATE from its audio
 * callback; the OS mixes tones and MIDI into them (src/audio). */
#define WEB_AUDIO_CAP 4096
static s16 g_audio_buf[WEB_AUDIO_CAP];

WEB_EXPORT("web_audio_rate") int web_audio_rate(void) { return MOS_AUDIO_RATE; }

WEB_EXPORT("web_audio_render") s16 *web_audio_render(int frames)
{
    if (frames < 0) {
        frames = 0;
    } else if (frames > WEB_AUDIO_CAP) {
        frames = WEB_AUDIO_CAP;
    }
    mos_audio_render(g_audio_buf, frames);
    return g_audio_buf;
}

/* 1 when the page has a running audio output (sound on), 0 when muted. */
WEB_EXPORT("web_audio_output") void web_audio_output(int on)
{
    mos_audio_set_output(on);
    if (!on) {
        mos_audio_stop_all();
    }
}

/* 1 = Nokia 215 4G limits (see the block above), 0 = run as fast as the
 * browser can. Takes effect at once for CPU and LCD; RAM applies from the
 * next game started. */
WEB_EXPORT("web_set_limit") void web_set_limit(int on)
{
    g_limit = on != 0;
    g_busy_until = js_now();
    g_panel_free_us = 0;
}

/* Torch LED for the page: 0 off, else the level 1..15. */
WEB_EXPORT("web_torch") int web_torch(void)
{
    return g_torch_level_shown;
}

/* 1 while the vibrator runs. */
WEB_EXPORT("web_vibrate") int web_vibrate(void)
{
    return g_vibe_shown;
}

/* Which path the Nokia mode models: 0 = LCDC DMA (the payload's normal
 * path), 1 = changed area one byte at a time (its fallback). */
WEB_EXPORT("web_set_panel_path") void web_set_panel_path(int path)
{
    g_panel_path = path == MOS_LCD_PATH_BYTES ? MOS_LCD_PATH_BYTES : MOS_LCD_PATH_DMA;
    g_panel_free_us = 0;
}

/* Panel counters for the page. */
WEB_EXPORT("web_panel_info") u32 web_panel_info(int what)
{
    switch (what) {
    case 0: return (u32)g_panel_path;
    case 1: return g_fps;                 /* frames sent to the panel, last second */
    case 2: return g_panel_last_us;       /* link time of the last frame */
    case 3: return g_panel_sent;
    case 4: return g_panel_dropped;
    default: return 0;
    }
}

WEB_EXPORT("web_get_limit") int web_get_limit(void)
{
    return g_limit;
}

/* Counters for the page's status line. */
WEB_EXPORT("web_mre_info") u32 web_mre_info(int what)
{
    switch (what) {
    case 0: return g_mre.cpu.insns;
    case 1: return g_mre.api.calls;
    case 2: return g_mre.api.unanswered;
    case 3: return g_mre.timer.fired;
    case 4: return g_mre.cpu.stop_pc;
    case 5: return g_cpu_load;            /* % of the emulated phone CPU, last second */
    case 6: return g_fps;                 /* frames shown, last second */
    case 7: return g_mre.mem.in_use;      /* guest heap bytes in use */
    case 8: return g_mre.mem.peak;
    case 9: return g_mre.heap_size;       /* guest heap for this app */
    case 10: return g_backing_used;       /* whole block this app was given */
    case 11: return g_skipped;            /* callbacks held back by a busy CPU */
    case 12: return g_mre.mem.failures;   /* vm_malloc calls that found no room */
    default: return 0;
    }
}
