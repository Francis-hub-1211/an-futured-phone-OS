/* MRE runtime benchmark (run through tools/mrebench.sh).
 *
 * 1. Interpreter: tools/mrebench/game.c, one game frame per call, compiled to
 *    ARM and to Thumb. Every frame's pixels and return value are compared with
 *    the same code compiled natively; any difference is a failure.
 * 2. Runtime graphics: the per-frame layer composite (vm_graphic_flush of two
 *    full-screen layers), 48 transparent 16x16 sprite blits, a full fill.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "guest.h"
#include "mcr_arm.h"
#include "mre_internal.h"
#include "mre_runtime.h"
#include "mos_platform.h"

/* The OS sources expect a platform; the benchmark has none (no keys, no
 * panel), so every hook is NULL. */
static const mos_platform g_platform = {0};
const mos_platform *mos_plat = &g_platform;

u32 game_init(u32 seed);
u32 game_frame(unsigned short *fb, u32 frame);

#define IMG_BASE 0x00100000u
#define FB_BASE 0x00400000u
#define STK_BASE 0x00800000u
#define IDLE 0x00FFFFF0u
#define W 240
#define H 320

static u8 g_img[256 * 1024];
static u8 g_fb[W * H * 2];
static u8 g_stk[64 * 1024];
static unsigned short g_native[W * H];

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static u32 g_insns;

static int call(mcr_arm *cpu, u32 entry, u32 a0, u32 a1, u32 *ret)
{
    cpu->r[0] = a0;
    cpu->r[1] = a1;
    cpu->r[13] = STK_BASE + sizeof(g_stk);
    cpu->r[14] = IDLE;
    cpu->cpsr = (entry & 1u) ? MCR_ARM_CPSR_T : 0u;
    cpu->r[15] = entry & ~1u;
    const mcr_arm_status st = mcr_arm_run(cpu, 400000000u, IDLE);
    g_insns += cpu->insns;
    *ret = cpu->r[0];
    if (st != MCR_ARM_OK) {
        printf("  guest stopped: %s pc=0x%08x op=0x%08x addr=0x%08x\n", mcr_arm_status_name(st),
               (unsigned)cpu->stop_pc, (unsigned)cpu->last_opcode, (unsigned)cpu->stop_addr);
        return 0;
    }
    return 1;
}

static int bench_mode(const char *name, const unsigned char *img, u32 size, u32 init, u32 frame,
                      int frames)
{
    static mcr_arm cpu;
    u32 ret = 0;
    memset(g_img, 0, sizeof(g_img));
    memset(g_fb, 0, sizeof(g_fb));
    memset(g_native, 0, sizeof(g_native));
    if (size > sizeof(g_img)) {
        printf("image too big\n");
        return 0;
    }
    memcpy(g_img, img, size);
    mcr_arm_reset(&cpu);
    mcr_arm_map(&cpu, IMG_BASE, sizeof(g_img), g_img, 1, 1);
    mcr_arm_map(&cpu, FB_BASE, sizeof(g_fb), g_fb, 1, 0);
    mcr_arm_map(&cpu, STK_BASE, sizeof(g_stk), g_stk, 1, 0);

    const u32 seed = 0x1234567u;
    if (!call(&cpu, init, seed, 0, &ret) || ret != game_init(seed)) {
        printf("%s: init mismatch\n", name);
        return 0;
    }
    g_insns = 0;
    double guest_s = 0;
    for (int f = 0; f < frames; f++) {
        const double t0 = now_s();
        if (!call(&cpu, frame, FB_BASE, (u32)f, &ret)) {
            return 0;
        }
        guest_s += now_s() - t0;
        const u32 want = game_frame(g_native, (u32)f);
        if (ret != want || memcmp(g_fb, g_native, sizeof(g_fb)) != 0) {
            printf("%s: frame %d differs from native (ret %08x vs %08x)\n", name, f,
                   (unsigned)ret, (unsigned)want);
            return 0;
        }
    }
    const double per_frame = guest_s / frames;
    printf("  %-6s %4d frames  %7.3f M insn/frame  %6.2f ms/frame  %5.2f ns/insn  %6.1f MIPS\n",
           name, frames, g_insns / 1e6 / frames, per_frame * 1e3, guest_s * 1e9 / g_insns,
           g_insns / guest_s / 1e6);
    return 1;
}

/* ---------------------------------------------------------- graphics -- */

static mre_runtime g_rt;
static u16 g_screen[W * H];
static u16 g_layer0[W * H];
static u16 g_layer1[W * H];
static u16 g_sprite[16 * 16];

static mre_surf surf(u16 *px, int w, int h, s32 trans)
{
    mre_surf s;
    memset(&s, 0, sizeof(s));
    s.px = px;
    s.w = w;
    s.h = h;
    s.trans = trans;
    return s;
}

#define TIME(label, n, stmt)                                                    \
    do {                                                                        \
        const double t0_ = now_s();                                             \
        for (int i_ = 0; i_ < (n); i_++) {                                      \
            stmt;                                                               \
        }                                                                       \
        const double us_ = (now_s() - t0_) * 1e6 / (n);                         \
        printf("  %-38s %8.1f us\n", label, us_);                               \
    } while (0)

static void bench_gfx(void)
{
    g_rt.gfx.screen = g_screen;
    mre_gfx_reset(&g_rt);
    for (int i = 0; i < W * H; i++) {
        g_layer0[i] = (u16)(i * 7);
        g_layer1[i] = (i % 3) ? 0xF81Fu : (u16)(i * 13);
    }
    for (int i = 0; i < 16 * 16; i++) {
        g_sprite[i] = (i % 5) ? (u16)(i * 31) : 0xF81Fu;
    }
    mre_surf disp = surf(g_screen, W, H, MRE_NO_TRANS);
    mre_surf l0 = surf(g_layer0, W, H, MRE_NO_TRANS);
    mre_surf l1 = surf(g_layer1, W, H, 0xF81F);
    mre_surf sp = surf(g_sprite, 16, 16, 0xF81F);
    u32 check = 0;

    TIME("flush: opaque + keyed full layer", 400, (mre_gfx_blit(&g_rt, &disp, 0, 0, &l0, 0, 0, W, H, 255, 0),
                                                  mre_gfx_blit(&g_rt, &disp, 0, 0, &l1, 0, 0, W, H, 255, 0)));
    TIME("48 sprites 16x16, keyed", 2000, for (int k = 0; k < 48; k++) mre_gfx_blit(&g_rt, &disp, (k * 37) % 224, (k * 53) % 304, &sp, 0, 0, 16, 16, 255, 0));
    TIME("48 sprites 16x16, alpha 128", 500, for (int k = 0; k < 48; k++) mre_gfx_blit(&g_rt, &disp, (k * 37) % 224, (k * 53) % 304, &sp, 0, 0, 16, 16, 128, 0));
    TIME("48 sprites 16x16, mirrored", 500, for (int k = 0; k < 48; k++) mre_gfx_blit(&g_rt, &disp, (k * 37) % 224, (k * 53) % 304, &sp, 0, 0, 16, 16, 255, 1));
    TIME("fill full screen", 1000, mre_gfx_fill(&g_rt, &disp, 0, 0, W, H, (u16)i_));
    for (int i = 0; i < W * H; i++) {
        check = check * 31u + g_screen[i];
    }
    printf("  (screen checksum %08x)\n", (unsigned)check);
}

int main(void)
{
    const int frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 60;
    int ok = 1;
    printf("interpreter (game frame, checked against native every frame):\n");
    ok &= bench_mode("arm", guest_arm, sizeof(guest_arm), GUEST_ARM_INIT, GUEST_ARM_FRAME, frames);
    ok &= bench_mode("thumb", guest_thumb, sizeof(guest_thumb), GUEST_THUMB_INIT, GUEST_THUMB_FRAME,
                     frames);
    if (getenv("NOGFX") == NULL) {
        printf("runtime graphics:\n");
        bench_gfx();
    }
    if (!ok) {
        printf("FAIL\n");
        return 1;
    }
    return 0;
}
