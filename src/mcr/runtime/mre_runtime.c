/* MasstelOS - MRE Runtime Manager. See src/include/mre_runtime.h.
 *
 * Owns the state machine and the SVC entry. The guest code reaches the runtime
 * through three SVC numbers, exactly as the working host harness does:
 *
 *   0x123456            semihosting (r0 = 0x18 is SYS_EXIT)
 *   0x700001            vm_get_sym_entry(name in r0) -> trampoline address
 *   0x800000 | index    one import; the trampoline jumps here and the handler
 *                       sets r0, then the call returns to LR
 *
 * Nothing in this file knows what a vm_* call means: mre_api.c answers it.
 */
#include "mre_internal.h"

#include "mos_audio.h"

u32 mre_rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

void mre_wr32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

int mre_streq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

int mre_strprefix(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

u32 mre_runtime_backing_bytes(void)
{
    return MRE_IMAGE_MAX + MRE_CONTEXT_SZ + MRE_DATA_SZ +
           MRE_STACK_SZ + MRE_HEAP_SZ + MRE_STUB_SZ + MRE_SCREEN_BYTES;
}

mcr_status mre_runtime_init(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    {
        u8 *raw = (u8 *)rt;
        u32 i;
        for (i = 0; i < (u32)sizeof(*rt); i++) {
            raw[i] = 0;
        }
    }
    rt->ready = 1;
    mre_lifecycle_set(rt, MRE_STATE_EMPTY, "no app");
    return MCR_OK;
}

/* ------------------------------------------------------------------ SVC -- */

static int mre_svc(mcr_arm *cpu, u32 imm, void *user)
{
    mre_runtime *rt = (mre_runtime *)user;

    if (imm == 0x123456u) {                 /* semihosting */
        if (cpu->r[0] == 0x18u) {           /* SYS_EXIT */
            rt->semihost_exit = 1;
            return -1;
        }
        cpu->r[0] = 0;
        return 0;
    }
    if (imm == 0x700001u) {                 /* vm_get_sym_entry(name) */
        char name[MRE_NAME_MAX];
        if (!mcr_arm_read_cstr(cpu, cpu->r[0], name, sizeof(name))) {
            rt->svc_unknown++;
            rt->last_unknown_imm = imm;
            rt->last_unknown_pc = cpu->r[15];
            return -1;
        }
        cpu->r[0] = mre_api_resolve(rt, name);
        return 1;
    }
    if ((imm & 0xFF0000u) == 0x800000u) {
        const u16 idx = (u16)(imm & 0xFFFFu);
        if (idx < rt->api.count) {
            cpu->r[0] = mre_api_dispatch(rt, idx);
            if (rt->exit_requested) {
                return -1;                  /* vm_exit_app: stop the guest now */
            }
            return 1;                       /* return to LR */
        }
    }
    rt->svc_unknown++;
    rt->last_unknown_imm = imm;
    rt->last_unknown_pc = cpu->r[15];
    return -1;
}

/* -------------------------------------------------------------- open/run -- */

mcr_status mre_runtime_open(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes)
{
    mcr_status st;

    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->state != MRE_STATE_EMPTY) {
        return MCR_ERR_BUSY;
    }
    st = mre_loader_setup(rt, file, size, backing, backing_bytes);
    if (st != MCR_OK) {
        mre_lifecycle_set(rt, MRE_STATE_FAULT, rt->stop_reason);
        return st;
    }
    rt->cpu.svc = mre_svc;
    rt->cpu.svc_user = rt;
    mre_api_reset(rt);
    mre_mem_reset(rt);
    mre_gfx_reset(rt);
    mre_event_reset(rt);
    mre_timer_reset(rt);
    mre_sound_reset(rt);
    mre_input_reset(rt);
    mre_fs_reset(rt);
    rt->exit_requested = 0;
    rt->lang = 1u; /* VM_LANG_ENG, the SDK's VM_LANG_ID_DEFAULT (vmmullang.h) */
    rt->stat_block = 0;
    rt->imei_str = 0;
    rt->lang2_str = 0;
    rt->ucs2_ring = 0;
    rt->ucs2_next = 0;
    rt->imsi_str = 0;
    rt->img_scratch = 0;
    rt->img_scratch_bytes = 0;
    rt->img_scratch2 = 0;
    rt->img_scratch2_bytes = 0;
    rt->res.loads = 0;
    rt->res.misses = 0;
    rt->res.pending_size_ptr = 0;
    rt->res.last_name[0] = '\0';
    mre_lifecycle_set(rt, MRE_STATE_LOADED, "loaded");
    return MCR_OK;
}

mcr_status mre_runtime_run(mre_runtime *rt, u32 max_insns)
{
    mcr_arm_status st;

    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->state != MRE_STATE_LOADED) {
        return MCR_ERR_STATE;
    }
    mre_lifecycle_set(rt, MRE_STATE_RUNNING, "running");
    st = mcr_arm_run(&rt->cpu, max_insns, MRE_IDLE_ADDR);
    rt->stop_pc = rt->cpu.stop_pc;
    if (rt->semihost_exit) {
        mre_lifecycle_set(rt, MRE_STATE_STOPPED, "app called SYS_EXIT");
        return MCR_OK;
    }
    if (rt->exit_requested) {
        return MCR_OK;
    }
    if (st == MCR_ARM_OK) {
        mre_lifecycle_set(rt, MRE_STATE_STOPPED, "app returned to its entry caller");
        return MCR_OK;
    }
    if (st == MCR_ARM_ERR_LIMIT) {
        mre_lifecycle_set(rt, MRE_STATE_RUNNING, "instruction budget used up");
        return MCR_OK;
    }
    mre_lifecycle_set(rt, MRE_STATE_FAULT, mcr_arm_status_name((int)st));
    return MCR_ERR_CRASH;
}

void mre_runtime_close(mre_runtime *rt)
{
    if (rt == MOS_NULL || !rt->ready) {
        return;
    }
    mre_loader_release(rt);
    mos_audio_stop_all(); /* a closed app must not keep playing */
    mos_audio_set_app_gain(256);
    rt->cpu.svc = MOS_NULL;
    rt->cpu.svc_user = MOS_NULL;
    rt->api.count = 0;
    rt->semihost_exit = 0;
    rt->stop_pc = 0;
    mre_lifecycle_set(rt, MRE_STATE_EMPTY, "closed");
}

/* ------------------------------------------------------------- accessors -- */

mre_state mre_runtime_state(const mre_runtime *rt)
{
    return rt == MOS_NULL ? MRE_STATE_EMPTY : (mre_state)rt->state;
}

const char *mre_runtime_reason(const mre_runtime *rt)
{
    return rt == MOS_NULL ? "" : rt->stop_reason;
}

const u16 *mre_runtime_screen(const mre_runtime *rt)
{
    if (rt == MOS_NULL || rt->gfx.screen == MOS_NULL) {
        return MOS_NULL;
    }
    return mre_gfx_visible(rt);
}

u32 mre_runtime_pixels_written(const mre_runtime *rt)
{
    return rt == MOS_NULL ? 0 : rt->gfx.pixels_written;
}

const mcr_container *mre_runtime_container(const mre_runtime *rt)
{
    return rt == MOS_NULL ? MOS_NULL : &rt->container;
}

void mre_runtime_set_log(mre_runtime *rt, mre_log_fn fn, void *user)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->api.log = fn;
    rt->api.log_user = user;
}

/* --------------------------------------------------- event delivery -- */

mcr_status mre_runtime_deliver(mre_runtime *rt, u32 event, u32 param, u32 budget)
{
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->ev.sysevt_cb == 0 || rt->exit_requested) {
        return MCR_OK;          /* no handler registered, or the app is ending */
    }
    return mre_event_call(rt, rt->ev.sysevt_cb, event, param, 0, budget);
}

mcr_status mre_runtime_key(mre_runtime *rt, u32 action, int key, u32 budget)
{
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->ev.keyboard_cb == 0 || rt->exit_requested) {
        return MCR_OK;          /* no handler registered, or the app is ending */
    }
    return mre_event_call(rt, rt->ev.keyboard_cb, action, (u32)key, 0, budget);
}

mcr_status mre_runtime_pen(mre_runtime *rt, u32 action, int x, int y, u32 budget)
{
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->ev.pen_cb == 0 || rt->exit_requested) {
        return MCR_OK;          /* no handler registered, or the app is ending */
    }
    return mre_event_call(rt, rt->ev.pen_cb, action, (u32)x, (u32)y, budget);
}

mcr_status mre_runtime_tick(mre_runtime *rt, u32 now_ms, u32 budget)
{
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    rt->now_ms = now_ms;
    if (rt->exit_requested) {
        return MCR_OK;
    }
    const mcr_status st = mre_sound_tick(rt, budget);
    return st != MCR_OK || rt->exit_requested ? st : mre_timer_tick(rt, now_ms, budget);
}

mcr_status mre_runtime_start(mre_runtime *rt, u32 budget)
{
    /* CREATE, PAINT, ACTIVE: the Mtone games build their app object on the first
     * PAINT and crash on an ACTIVE that comes before it; Tank City starts on 2
     * (ACTIVE). This order serves both (tested on 12 games, docs/mcr). */
    static const u32 seq[3] = {MRE_SYSEVT_CREATE, MRE_SYSEVT_PAINT, MRE_SYSEVT_ACTIVE};
    u32 i;
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_STATE;
    }
    if (rt->ev.sysevt_cb == 0) {
        return MCR_OK;          /* nothing registered: nothing to tell */
    }
    for (i = 0; i < 3u && !rt->exit_requested; i++) {
        const mcr_status st = mre_event_call(rt, rt->ev.sysevt_cb, seq[i], 0, 0, budget);
        if (st != MCR_OK) {
            return st;
        }
    }
    return MCR_OK;
}

void mre_runtime_set_time(mre_runtime *rt, int year, int mon, int day, int hour,
                          int min, int sec)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->clock_valid = 1;
    rt->clock_year = year;
    rt->clock_mon = mon;
    rt->clock_day = day;
    rt->clock_hour = hour;
    rt->clock_min = min;
    rt->clock_sec = sec;
}

int mre_runtime_exit_requested(const mre_runtime *rt)
{
    return rt != MOS_NULL && rt->exit_requested;
}

const char *mre_subsystem_name(int id)
{
    switch (id) {
    case MRE_SUB_SYSTEM:   return "system";
    case MRE_SUB_GRAPHICS: return "graphics";
    case MRE_SUB_MEMORY:   return "memory";
    case MRE_SUB_RESOURCE: return "resource";
    case MRE_SUB_TIMER:    return "timer";
    case MRE_SUB_EVENT:    return "event";
    case MRE_SUB_INPUT:    return "input";
    case MRE_SUB_SOUND:    return "sound";
    case MRE_SUB_FILE:     return "file";
    default:               return "none";
    }
}

const char *mre_evidence_name(int id)
{
    switch (id) {
    case MRE_EV_INFERRED:             return "INFERRED";
    case MRE_EV_STRONGLY_SUPPORTED:   return "STRONGLY_SUPPORTED";
    case MRE_EV_CONFIRMED:            return "CONFIRMED";
    default:                          return "UNKNOWN";
    }
}
