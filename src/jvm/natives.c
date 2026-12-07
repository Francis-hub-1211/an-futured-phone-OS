#include "mos_natives.h"

#include "mos_platform.h"

static mos_fb *g_fb;
static int g_exit;

void mos_natives_set_fb(mos_fb *fb)
{
    g_fb = fb;
}

void mos_natives_reset(void)
{
    g_exit = 0;
}

int mos_natives_exit_requested(void)
{
    return g_exit;
}

static s32 n_clear(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    if (g_fb != MOS_NULL && nargs >= 1) {
        mos_fb_clear(g_fb, (u16)args[0]);
    }
    return 0;
}

static s32 n_fill_rect(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    if (g_fb != MOS_NULL && nargs >= 5) {
        mos_fb_fill(g_fb, args[1], args[2], args[3], args[4], (u16)args[0]);
    }
    return 0;
}

static s32 n_frame(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    if (g_fb != MOS_NULL && nargs >= 5) {
        mos_fb_frame(g_fb, args[1], args[2], args[3], args[4], (u16)args[0]);
    }
    return 0;
}

static s32 n_print(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    if (nargs >= 1) {
        mos_log("java: %d\n", (int)args[0]);
    }
    return 0;
}

static s32 n_ticks(mos_vm *vm, const s32 *args, int nargs)
{
    (void)args;
    (void)nargs;
    (void)vm;
    return mos_plat != MOS_NULL && mos_plat->millis != MOS_NULL ? (s32)mos_plat->millis() : 0;
}

static s32 n_key(mos_vm *vm, const s32 *args, int nargs)
{
    (void)args;
    (void)nargs;
    (void)vm;
    return mos_plat != MOS_NULL && mos_plat->key_poll != MOS_NULL ? mos_plat->key_poll() : MOS_KEY_NONE;
}

static s32 n_rand(mos_vm *vm, const s32 *args, int nargs)
{
    (void)args;
    (void)nargs;
    return (s32)(mos_vm_rand(vm) & 0x7FFFFFFFu);
}

static s32 n_present(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    (void)args;
    (void)nargs;
    if (g_fb != MOS_NULL && mos_plat != MOS_NULL && mos_plat->panel_present != MOS_NULL) {
        mos_plat->panel_present(g_fb->pixels, g_fb->width, g_fb->height);
    }
    return 0;
}

static s32 n_exit(mos_vm *vm, const s32 *args, int nargs)
{
    (void)vm;
    (void)args;
    (void)nargs;
    g_exit = 1;
    return 0;
}

static const mos_native g_natives[] = {
    {"mos/native", "clear", "(I)V", n_clear, 0, 1},
    {"mos/native", "fillRect", "(IIIII)V", n_fill_rect, 0, 5},
    {"mos/native", "frame", "(IIIII)V", n_frame, 0, 5},
    {"mos/native", "print", "(I)V", n_print, 0, 1},
    {"mos/native", "ticks", "()I", n_ticks, 1, 0},
    {"mos/native", "key", "()I", n_key, 1, 0},
    {"mos/native", "rand", "()I", n_rand, 1, 0},
    {"mos/native", "present", "()V", n_present, 0, 0},
    {"mos/native", "exit", "()V", n_exit, 0, 0},
};

const mos_native *mos_natives_table(int *out_count)
{
    if (out_count != MOS_NULL) {
        *out_count = (int)MOS_ARRAY_LEN(g_natives);
    }
    return g_natives;
}
