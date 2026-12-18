/* Francis's OS - host micro-benchmark for the shell draw path.
 *
 * Times a full shell redraw per screen, so the cost of the wallpaper (the
 * dithered gradient plus the radial glows) is visible against the content. The
 * phone is a 1 GHz Cortex-A7 doing this in software, so a redraw that is cheap
 * here but heavy in absolute pixel work still matters there; the ratio between
 * screens is what this measures.
 *
 * Not in build.sh (it needs POSIX clock_gettime, unlike the freestanding
 * build). Build it by hand:
 *   clang -std=gnu11 -O2 -D_POSIX_C_SOURCE=199309L -Isrc/include \
 *       -o /tmp/bench $COMMON tools/bench.c
 * where $COMMON is the COMMON list from build.sh (with MCR_SRC expanded).
 */
#include <stdio.h>
#include <time.h>

#include "mos_fb.h"
#include "mos_image.h"
#include "mos_platform.h"
#include "mos_shell.h"

#define W 240
#define H 320

static u32 g_ms;
static void b_uart(const char *d, unsigned n) { (void)d; (void)n; }
static void b_present(const u16 *p, int w, int h) { (void)p; (void)w; (void)h; }
static int b_key(void) { return MOS_KEY_NONE; }
static u32 b_millis(void) { return g_ms; }
static void b_halt(void) {}
static int b_sr(u8 *d, int c) { (void)d; (void)c; return 0; }
static int b_sw(const u8 *s, int n) { (void)s; (void)n; return 0; }
static const mos_platform b_plat = {b_uart, b_present, b_key, b_millis, b_halt, b_sr, b_sw};
const mos_platform *mos_plat = &b_plat;

static u16 g_px[W * H];

static double time_draws(mos_shell *sh, mos_fb *fb, int n)
{
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < n; i++) {
        mos_shell_draw(sh, fb);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    const double us = (b.tv_sec - a.tv_sec) * 1e6 + (b.tv_nsec - a.tv_nsec) / 1e3;
    return us / n;
}

int main(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_px, W, H);
    mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_set_time(&sh, 2026, 12, 18, 6, 42, 0);

    const int N = 2000;
    printf("per full mos_shell_draw (us), averaged over %d:\n", N);
    const char *names[] = {"HOME", "APPS(menu)", "CLOCK", "CALC", "SETTINGS"};
    const int screens[] = {MOS_SCREEN_HOME, MOS_SCREEN_APPS, MOS_SCREEN_CLOCK, MOS_SCREEN_CALC,
                           MOS_SCREEN_SETTINGS};
    for (int i = 0; i < 5; i++) {
        sh.screen = screens[i];
        printf("  %-12s %8.1f us\n", names[i], time_draws(&sh, &fb, N));
    }
    return 0;
}
