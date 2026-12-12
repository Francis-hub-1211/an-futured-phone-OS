/* MasstelOS - MRE API registry and dispatch.
 *
 * One table says what we know about every import name we answer, and one
 * handler per row does the work. The table is also the source of
 * docs/mcr/MRE_API_MATRIX.md, so a wrong claim shows up in the document too.
 *
 * Evidence words used in the table:
 *   CONFIRMED           a header (SDK) or both runs agree on the meaning
 *   STRONGLY_SUPPORTED  the call arguments and the effect match in the guest code
 *   INFERRED            read from the guest code only
 *   UNKNOWN             the name exists, the meaning does not
 *
 * A row with a MOS_NULL handler has no body: the call is counted as unanswered
 * and returns 0. No prototype is invented for it.
 */
#include "mre_internal.h"

typedef u32 (*mre_handler)(mre_runtime *rt, const u32 *a);

typedef struct {
    mre_api_desc desc;
    mre_handler fn;
} mre_row;

/* Argument n follows the ARM AAPCS: r0-r3, then the caller's stack. */
static u32 arg(mre_runtime *rt, int n)
{
    u32 value = 0;

    if (n < 4) {
        return rt->cpu.r[n];
    }
    if (mcr_arm_read_u32(&rt->cpu, rt->cpu.r[13] + (u32)(n - 4) * 4u, &value)) {
        return value;
    }
    return 0;
}

/* ------------------------------------------------------------- handlers -- */

static u32 h_screen_width(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return MRE_SCREEN_W;
}

static u32 h_screen_height(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return MRE_SCREEN_H;
}

static u32 h_setcolor(mre_runtime *rt, const u32 *a)
{
    u8 raw[8];
    if (mcr_arm_read_bytes(&rt->cpu, a[0], raw, 8)) {
        mre_gfx_set_color(rt, raw);
    }
    return 0;
}

static u32 h_set_clip(mre_runtime *rt, const u32 *a)
{
    mre_gfx_set_clip(rt, (int)a[1], (int)a[2], (int)a[3], (int)a[4]);
    return 0;
}

static u32 h_flush_layer(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 0;   /* one screen, nothing to flush */
}

static u32 h_create_layer(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 1;   /* placeholder handle: layer contents are NOT modelled */
}

static u32 h_fill_rect(mre_runtime *rt, const u32 *a)
{
    mre_gfx_fill_rect(rt, (int)a[1], (int)a[2], (int)a[3], (int)a[4]);
    return 0;
}

static u32 h_rect(mre_runtime *rt, const u32 *a)
{
    mre_gfx_rect(rt, (int)a[1], (int)a[2], (int)a[3], (int)a[4]);
    return 0;
}

static u32 h_calloc(mre_runtime *rt, const u32 *a)
{
    return mre_mem_alloc(rt, a[0]);
}

static u32 h_realloc(mre_runtime *rt, const u32 *a)
{
    /* Records say the new size is in r1. The old block size is not known, so
     * nothing is copied: the guest must rewrite the data. Stated in the matrix. */
    return mre_mem_alloc(rt, a[1]);
}

static u32 h_free(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 0;
}

static u32 h_load_resource(mre_runtime *rt, const u32 *a)
{
    return mre_res_load(rt, a[0], a[1]);
}

static u32 h_create_timer(mre_runtime *rt, const u32 *a)
{
    return mre_timer_create(rt, a[0], a[1]);
}

static u32 h_app_log(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 0;   /* the message stays in guest memory; the log hook shows it */
}

/* --------------------------------------------------------------- table -- */

#define ROW(n, sub, ev, impl, fn, note) { { n, sub, ev, impl, note }, fn }

static const mre_row g_rows[] = {
    ROW("vm_get_time", MRE_SUB_SYSTEM, MRE_EV_INFERRED, 0, MOS_NULL,
        "guest passes a 6-field date/time structure and formats it; the fields are "
        "not verified, so nothing is written and 0 is returned"),
    ROW("vm_app_log", MRE_SUB_SYSTEM, MRE_EV_CONFIRMED, 1, h_app_log,
        "message pointer in r0; both runs print the same text; returns 0"),
    ROW("vm_get_tick_count", MRE_SUB_SYSTEM, MRE_EV_INFERRED, 0, MOS_NULL,
        "needs a verified tick source; no mos_plat time hook is bound yet"),

    ROW("vm_graphic_get_screen_width", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_screen_width, "SDK header: VMINT vm_graphic_get_screen_width(void)"),
    ROW("vm_graphic_get_screen_height", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_screen_height, "SDK header: VMINT vm_graphic_get_screen_height(void)"),
    ROW("vm_graphic_setcolor", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1, h_setcolor,
        "reads the RGB565 half word at the start of the colour structure"),
    ROW("vm_graphic_set_clip", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1, h_set_clip,
        "(layer, x, y, w, h) as the guest passes them"),
    ROW("vm_graphic_active_layer", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_flush_layer, "returns 0; the single screen is always the target"),
    ROW("vm_graphic_create_layer", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_create_layer,
        "SDK header signature; returns a placeholder handle, contents not modelled"),
    ROW("vm_graphic_create_canvas", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_create_layer, "same shape as create_layer; placeholder handle"),
    ROW("vm_graphic_delete_layer", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_flush_layer, "SDK header signature; returns 0"),
    ROW("vm_graphic_flush_layer", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_flush_layer, "SDK header signature; the single screen needs no flush"),
    ROW("vm_graphic_fill_rect_ex", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_fill_rect, "(layer, x, y, w, h) fills with the current colour"),
    ROW("vm_graphic_rect_ex", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1, h_rect,
        "(layer, x, y, w, h) draws a one-pixel outline"),

    ROW("vm_calloc", MRE_SUB_MEMORY, MRE_EV_STRONGLY_SUPPORTED, 1, h_calloc,
        "size in r0; 8-byte aligned guest pointer from the bump heap"),
    ROW("vm_realloc", MRE_SUB_MEMORY, MRE_EV_STRONGLY_SUPPORTED, 1, h_realloc,
        "new size in r1; allocates only, the old bytes are NOT copied"),
    ROW("vm_free", MRE_SUB_MEMORY, MRE_EV_STRONGLY_SUPPORTED, 1, h_free,
        "no-op; the heap is reset as one block when the app closes"),

    ROW("vm_load_resource", MRE_SUB_RESOURCE, MRE_EV_STRONGLY_SUPPORTED, 1,
        h_load_resource, "(name, size_out); copies the resource into guest heap memory"),

    ROW("vm_create_timer", MRE_SUB_TIMER, MRE_EV_STRONGLY_SUPPORTED, 1, h_create_timer,
        "(interval_ms, callback); recorded, first timer returns 1"),
    ROW("vm_create_timer_ex", MRE_SUB_TIMER, MRE_EV_INFERRED, 1, h_create_timer,
        "same shape as vm_create_timer"),

    ROW("vm_reg_sysevt_callback", MRE_SUB_EVENT, MRE_EV_STRONGLY_SUPPORTED, 1,
        MOS_NULL, "callback address in r0; recorded, never called (arguments unverified)"),
    ROW("vm_reg_keyboard_callback", MRE_SUB_EVENT, MRE_EV_STRONGLY_SUPPORTED, 1,
        MOS_NULL, "callback address in r0; recorded, never called (arguments unverified)"),
    ROW("vm_reg_pen_callback", MRE_SUB_EVENT, MRE_EV_STRONGLY_SUPPORTED, 1,
        MOS_NULL, "callback address in r0; recorded, never called (arguments unverified)"),
};

static const u16 g_row_count = (u16)(sizeof(g_rows) / sizeof(g_rows[0]));

static const mre_row *row_for(const char *name)
{
    u16 i;

    for (i = 0; i < g_row_count; i++) {
        if (mre_streq(g_rows[i].desc.name, name)) {
            return &g_rows[i];
        }
    }
    return MOS_NULL;
}

u16 mre_api_registry_count(void)
{
    return g_row_count;
}

const mre_api_desc *mre_api_registry_at(u16 index)
{
    if (index >= g_row_count) {
        return MOS_NULL;
    }
    return &g_rows[index].desc;
}

/* ---------------------------------------------------------- resolve/set -- */

void mre_api_reset(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->api.count = 0;
    rt->api.calls = 0;
    rt->api.unanswered = 0;
}

u32 mre_api_resolve(mre_runtime *rt, const char *name)
{
    u16 i;

    if (rt == MOS_NULL || name == MOS_NULL) {
        return 0;
    }
    for (i = 0; i < rt->api.count; i++) {
        if (mre_streq(rt->api.imports[i].name, name)) {
            return rt->api.imports[i].addr;
        }
    }
    if (rt->api.count >= MRE_MAX_IMPORTS) {
        return 0;
    }
    {
        u8 code[8];
        const u16 idx = rt->api.count;
        const u32 addr = MRE_STUB_PAGE + 0x100u + (u32)idx * 8u;
        mre_import *imp = &rt->api.imports[idx];
        u32 n = 0;

        while (name[n] != '\0' && n + 1u < MRE_NAME_MAX) {
            imp->name[n] = name[n];
            n++;
        }
        imp->name[n] = '\0';
        imp->addr = addr;
        imp->calls = 0;
        imp->last_r0 = 0;
        imp->last_r1 = 0;
        imp->last_r2 = 0;
        imp->last_r3 = 0;
        mre_wr32(&code[0], 0xEF000000u | (0x800000u | idx));
        mre_wr32(&code[4], 0xEAFFFFFEu);
        if (!mcr_arm_write_bytes(&rt->cpu, addr, code, 8)) {
            return 0;
        }
        rt->api.count++;
        if (rt->api.log != MOS_NULL) {
            rt->api.log(rt->api.log_user, imp->name, 0, 0, 0, 0, addr);
        }
        return addr;
    }
}

u32 mre_api_dispatch(mre_runtime *rt, u16 index)
{
    mre_import *imp;
    const mre_row *row;
    u32 a[5];
    u32 ret = 0;

    if (rt == MOS_NULL || index >= rt->api.count) {
        return 0;
    }
    imp = &rt->api.imports[index];
    a[0] = arg(rt, 0);
    a[1] = arg(rt, 1);
    a[2] = arg(rt, 2);
    a[3] = arg(rt, 3);
    a[4] = arg(rt, 4);

    imp->calls++;
    rt->api.calls++;
    imp->last_r0 = a[0];
    imp->last_r1 = a[1];
    imp->last_r2 = a[2];
    imp->last_r3 = a[3];

    row = row_for(imp->name);
    if (mre_strprefix(imp->name, "vm_reg_")) {
        /* Registration shape is the same for every callback: address in r0. */
        mre_event_register(rt, imp->name, a[0]);
        ret = 0;
    } else if (row != MOS_NULL && row->fn != MOS_NULL) {
        ret = row->fn(rt, a);
    } else {
        rt->api.unanswered++;
        rt->stub_returns_invented = 1;
        ret = 0;
    }
    if (rt->api.log != MOS_NULL) {
        rt->api.log(rt->api.log_user, imp->name, a[0], a[1], a[2], a[3], ret);
    }
    return ret;
}
