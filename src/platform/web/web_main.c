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
 *
 * Not available here: the integer-Java games from games.img (SNAKE). The JVM
 * runs a game as one blocking loop, which a browser tab cannot do; selecting
 * one shows a message instead of freezing the page.
 *
 * Freestanding like the payload: no libc, the build passes -DMOS_FREESTANDING.
 */
#include "mos_fb.h"
#include "mos_image.h"
#include "mos_launcher.h"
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

#define PANEL_W 240
#define PANEL_H 320

static u16 g_pixels[PANEL_W * PANEL_H];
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

static void web_uart_write(const char *data, unsigned len)
{
    js_log(data, len);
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

static const mos_platform g_platform = {web_uart_write,
                                        web_panel_present,
                                        web_key_poll,
                                        web_millis,
                                        web_halt,
                                        js_settings_read,
                                        js_settings_write};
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

/* ------------------------------------------------------------- exports -- */

WEB_EXPORT("web_framebuffer") u16 *web_framebuffer(void)
{
    return g_pixels;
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
    mos_shell_init(&g_shell);
    g_have_image = 0;
    if (g_image_size > 0 && mos_image_parse(&g_img, g_image_bytes, g_image_size)) {
        g_have_image = 1;
        mos_shell_set_games(&g_shell, &g_img);
        mos_log("image: %u games\n", (unsigned)g_img.count);
    }
    mos_ui_draw_splash(&g_fb, 100);
    set_status("ready", MOS_NULL);
    g_need_redraw = 1;
    return g_have_image;
}

WEB_EXPORT("web_set_time") void web_set_time(int y, int mo, int d, int h, int mi, int s)
{
    mos_shell_set_time(&g_shell, y, mo, d, h, mi, s);
}

/* down = 1 press, 0 release, 2 auto-repeat. */
WEB_EXPORT("web_key") void web_key(int down, int key)
{
    if (key <= MOS_KEY_NONE || key > MOS_KEY_HASH) {
        return;
    }
    if (g_mre_active) {
        push_mre_ev(down == 0 ? (int)MRE_KEY_UP : (down == 2 ? (int)MRE_KEY_REPEAT : (int)MRE_KEY_DOWN),
                    key);
        return;
    }
    if (down) {
        push_key(key);
    }
}

static int g_message_shown;

static void step_shell(void)
{
    int key;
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
    if (g_need_redraw == 2) {
        mos_shell_draw(&g_shell, &g_fb);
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
    mos_shell_draw(&g_shell, &g_fb);
    g_need_redraw = 1;
}

static void step_mre(u32 now)
{
    int action;
    int key;
    mcr_status st;

    while (pop_mre_ev(&action, &key)) {
        const int mkey = mre_key_from_mos(key);
        if (mkey == 0) {
            continue;
        }
        st = mre_runtime_key(&g_mre, (u32)action, mkey, MRE_BUDGET);
        if (st != MCR_OK) {
            set_status("key stopped the app: ", mre_runtime_reason(&g_mre));
            mos_log("mre: key %d stopped (%d): %s pc=0x%x\n", mkey, (int)st,
                    mre_runtime_reason(&g_mre), (unsigned)g_mre.cpu.stop_pc);
            g_mre_active = 0;
            break;
        }
    }
    if (g_mre_active) {
        st = mre_runtime_tick(&g_mre, now - g_mre_t0, MRE_BUDGET);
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
    /* What the game shows: copied every frame (150 KB), because a game may
     * draw into its base layer without flushing. */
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
    int changed;
    if (!g_splash_done) {
        if (g_splash_until == 0) {
            g_splash_until = now + SPLASH_MS;
        }
        if ((s32)(now - g_splash_until) < 0) {
            changed = g_need_redraw != 0;
            g_need_redraw = 0;
            return changed;
        }
        g_splash_done = 1;
        g_need_redraw = 2;
        g_key_head = g_key_tail = 0;     /* keys pressed during boot are dropped */
    }
    if (g_mre_active) {
        step_mre(now);
    } else {
        step_shell();
    }
    changed = g_need_redraw != 0;
    g_need_redraw = 0;
    return changed;
}

WEB_EXPORT("web_vxp_buffer") u8 *web_vxp_buffer(u32 size)
{
    return size <= sizeof(g_vxp_file) ? g_vxp_file : MOS_NULL;
}

WEB_EXPORT("web_vxp_active") int web_vxp_active(void)
{
    return g_mre_active;
}

/* Returns 0 on success, otherwise an mcr_status; web_status() says why. */
WEB_EXPORT("web_vxp_start") int web_vxp_start(u32 size, int year, int mon, int day,
                                              int hour, int min, int sec)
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
    st = mre_runtime_init(&g_mre);
    if (st == MCR_OK) {
        st = mre_runtime_open(&g_mre, g_vxp_file, size, g_mre_backing,
                              (u32)sizeof(g_mre_backing));
    }
    if (st != MCR_OK) {
        set_status("cannot open: ", mre_runtime_reason(&g_mre));
        return (int)st;
    }
    {
        const mcr_container *c = mre_runtime_container(&g_mre);
        mos_log("mre: %s by %s, %u resource(s)\n", c->name[0] ? c->name : "(no name)",
                c->developer[0] ? c->developer : "(no developer)", (unsigned)c->res_count);
    }
    mre_runtime_set_time(&g_mre, year, mon, day, hour, min, sec);
    st = mre_runtime_run(&g_mre, 4000000u);
    if (st == MCR_OK && !mre_runtime_exit_requested(&g_mre)) {
        st = mre_runtime_start(&g_mre, MRE_BUDGET);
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

WEB_EXPORT("web_vxp_stop") void web_vxp_stop(void)
{
    if (g_mre_active) {
        stop_mre("closed");
    }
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
    default: return 0;
    }
}
