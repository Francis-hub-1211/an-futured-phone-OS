/* Francis's OS - host micro-benchmark for the drawing paths.
 *
 * Times the frames that matter on the phone: a redraw of each screen, the
 * screens that redraw on their own (HOME and CLOCK every second, the stopwatch
 * every frame while running), one frame of the app open transition, and a raw
 * 150 KB frame copy. The phone is a 1 GHz in-order Cortex-A7 doing this in
 * software, so absolute numbers here are far smaller than on the device; the
 * ratios between versions are what this is for.
 *
 * Build the OS sources the way the ARM payload and the web build are built
 * (-ffreestanding -fno-builtin), so the compiler cannot swap our loops for the
 * host libc's memcpy; only this file links against the host libc:
 *
 *   for f in $COMMON; do clang -std=c11 -O2 -ffreestanding -fno-builtin \
 *       -Isrc/include -c $f -o /tmp/bobj/$(basename $f).o; done
 *   clang -std=gnu11 -O2 -Isrc/include -c tools/bench.c -o /tmp/bobj/bench.o
 *   clang -o /tmp/bench /tmp/bobj/(all objects)
 *
 * where $COMMON is the COMMON list from build.sh with MCR_SRC expanded.
 * tools/bench.sh does exactly this.
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <time.h>

#include "mos_fb.h"
#include "mos_platform.h"
#include "mos_shell.h"
#include "mos_string.h"

#define W 240
#define H 320
#ifndef BENCH_N
#define BENCH_N 1000
#endif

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
static u16 g_src[W * H];

/* FNV-1a of the frame: equal hashes before and after a change mean the
 * screen is pixel-identical. */
static unsigned fb_hash(void)
{
    unsigned h = 2166136261u;
    for (int i = 0; i < W * H; i++) {
        h = (h ^ g_px[i]) * 16777619u;
    }
    return h;
}

static double now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

#define TIME(label, n, body)                                                                     \
    do {                                                                                         \
        const double t0_ = now_us();                                                             \
        for (int i = 0; i < (n); i++) {                                                          \
            body;                                                                                \
        }                                                                                        \
        printf("  %-26s %9.1f us  fb %08x\n", label, (now_us() - t0_) / (n), fb_hash());         \
    } while (0)

int main(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_px, W, H);
    mos_shell sh;
    const int N = BENCH_N;

    printf("per frame, averaged over %d:\n", N);

    /* Static screens: what a key press costs. */
    const char *names[] = {"HOME", "APPS (menu)", "GAMES", "CLOCK", "SETTINGS", "CALC",
                           "CALENDAR", "STOPWATCH", "CONVERTER", "TORCH", "SNAKE (ready)"};
    const int screens[] = {MOS_SCREEN_HOME,     MOS_SCREEN_APPS,     MOS_SCREEN_GAMES,
                           MOS_SCREEN_CLOCK,    MOS_SCREEN_SETTINGS, MOS_SCREEN_CALC,
                           MOS_SCREEN_CALENDAR, MOS_SCREEN_STOPWATCH, MOS_SCREEN_CONVERTER,
                           MOS_SCREEN_TORCH,    MOS_SCREEN_SNAKE};
    for (int s = 0; s < (int)(sizeof(screens) / sizeof(screens[0])); s++) {
        mos_shell_init(&sh);
        mos_shell_set_time(&sh, 2026, 12, 18, 10, 8, 30);
        sh.screen = screens[s];
        TIME(names[s], N, mos_shell_draw(&sh, &fb));
    }

    /* Menu navigation: the selection moves every frame. */
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_APPS;
    TIME("APPS, selection moving", N, (sh.app = i % MOS_SHELL_APPS, mos_shell_draw(&sh, &fb)));

    /* Screens that redraw on their own: the second changes every frame. */
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_HOME;
    TIME("HOME, clock ticking", N,
         (mos_shell_set_time(&sh, 2026, 12, 18, 10, (i / 60) % 60, i % 60),
          mos_shell_draw(&sh, &fb)));
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_CLOCK;
    TIME("CLOCK, hands moving", N,
         (mos_shell_set_time(&sh, 2026, 12, 18, 10, (i / 60) % 60, i % 60),
          mos_shell_draw(&sh, &fb)));

    /* Stopwatch running: elapsed time advances every frame. */
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_STOPWATCH;
    g_ms = 1000;
    mos_shell_handle(&sh, MOS_KEY_OK); /* start */
    TIME("STOPWATCH, running", N, (g_ms += 37, mos_shell_draw(&sh, &fb)));

    /* Snake running: one step every frame (worst case, a 60-cell snake). */
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_SNAKE;
    g_ms = 1000;
    mos_shell_handle(&sh, MOS_KEY_5);
    sh.snake.len = 60;
    TIME("SNAKE, stepping", N,
         (sh.snake.state = MOS_SNAKE_RUN, sh.snake.head = (sh.snake.head + 1) % MOS_SNAKE_CELLS,
          mos_shell_draw(&sh, &fb)));

    /* The alarm screen pulses twice a second. */
    mos_shell_init(&sh);
    sh.ringing = 1;
    sh.screen = MOS_SCREEN_RING;
    TIME("RING, pulsing", N, (sh.ring_phase = i & 1, mos_shell_draw(&sh, &fb)));

    /* One composited frame of the app open transition (endpoints are rendered
     * once when it starts; this is the per-frame cost after that). */
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_APPS;
    sh.app = 5;
    mos_shell_handle(&sh, MOS_KEY_OK); /* APPS -> CLOCK, armed */
    mos_shell_draw_anim(&sh, &fb, 0);  /* renders the endpoints */
    TIME("open transition, 1 frame", N,
         mos_shell_draw_anim(&sh, &fb, (u32)(10 + i % (MOS_SHELL_ANIM_MS - 20))));

    /* The raw cost every cache hit pays. */
    TIME("mos_memcpy 150 KB", N, mos_memcpy(g_px, g_src, sizeof(g_px)));
    return 0;
}
