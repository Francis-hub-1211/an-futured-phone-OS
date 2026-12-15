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
    /* SDK: vm_graphic_set_clip(VMINT x1, VMINT y1, VMINT x2, VMINT y2); the two
     * corners are inclusive, as the host harness and Tank City's (0,0,239,319)
     * call both show. */
    mre_gfx_set_clip(rt, (int)a[0], (int)a[1], (int)a[2], (int)a[3]);
    return 0;
}

static u32 h_flush_layer(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 0;   /* one screen, nothing to flush */
}

static u32 h_active_layer(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    /* Layer 0 is the screen; any other handle is not modelled, so the active
     * layer stays 0 and the call fails (VM_GDI_FAILED = 0). */
    return a[0] == 0 ? 1u : 0u;
}

static u32 h_get_layer_buffer(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_get_layer_buffer(rt, a[0]);
}

static u32 h_load_image(mre_runtime *rt, const u32 *a)
{
    u32 w = 0, h = 0;
    u32 buf = mre_img_load_canvas(rt, a[0], a[1], &w, &h);
    u32 prop = 0;
    u32 handle;

    if (buf == 0) {
        return 0;
    }
    prop = mre_mem_alloc(rt, 20u);
    if (prop != 0) {
        u8 fp[20];
        u32 i;
        for (i = 0; i < 20u; i++) fp[i] = 0;
        fp[0] = 1;                       /* flag: frame beginning */
        fp[6] = (u8)(w & 0xFF); fp[7] = (u8)((w >> 8) & 0xFF);
        fp[8] = (u8)(h & 0xFF); fp[9] = (u8)((h >> 8) & 0xFF);
        mcr_arm_write_bytes(&rt->cpu, prop, fp, 20u);
    }
    handle = mre_gfx_add_canvas(rt, buf, prop, w, h);
    return handle;
}

static u32 h_get_canvas_buffer(mre_runtime *rt, const u32 *a)
{
    const mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    return c != MOS_NULL ? c->buf : 0u;
}

static u32 h_get_img_property(mre_runtime *rt, const u32 *a)
{
    const mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    return c != MOS_NULL ? c->prop : 0u;
}

static u32 h_release_canvas(mre_runtime *rt, const u32 *a)
{
    mre_gfx_release_canvas(rt, a[0]);
    return 0;
}

static u32 h_blt(mre_runtime *rt, const u32 *a)
{
    /* 9 arguments: dst, xd, yd, src, xs, ys, w, h, frame_index. The last five
     * come from the caller stack. */
    mre_gfx_blt(rt, a[0], (int)a[1], (int)a[2], a[3], (int)arg(rt, 4),
                (int)arg(rt, 5), (int)arg(rt, 6), (int)arg(rt, 7));
    return 0;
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

static u32 h_draw_image(mre_runtime *rt, const u32 *a)
{
    if (mre_img_draw(rt, a[3], arg(rt, 4), (int)a[1], (int)a[2]) == MCR_OK) {
        return 1;   /* VM_GDI_SUCCEED */
    }
    return 0;       /* VM_GDI_FAILED */
}

static u32 h_textout(mre_runtime *rt, const u32 *a)
{
    /* (layer, x, y, wstr, len): UTF-16LE, len in the fifth argument. */
    mre_text_draw(rt, a[3], arg(rt, 4), (int)a[1], (int)a[2]);
    return 0;
}

static u32 h_text_width(mre_runtime *rt, const u32 *a)
{
    return mre_text_measure(rt, a[0]);
}

static u32 h_char_height(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return mre_text_height();
}

static u32 h_char_width(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 6;
}

static u32 h_baseline(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return mre_text_baseline();
}

static u32 h_set_font(mre_runtime *rt, const u32 *a)
{
    rt->gfx.font_id = a[0];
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

static u32 h_tick_count(mre_runtime *rt, const u32 *a)
{
    (void)a;
    return rt->now_ms;   /* ms since the host loop started this app */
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
    ROW("vm_get_tick_count", MRE_SUB_SYSTEM, MRE_EV_STRONGLY_SUPPORTED, 1,
        h_tick_count, "returns ms since the host loop started; the guest compares it "
        "against its own animation deadlines"),

    ROW("vm_graphic_get_screen_width", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_screen_width, "SDK header: VMINT vm_graphic_get_screen_width(void)"),
    ROW("vm_graphic_get_screen_height", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_screen_height, "SDK header: VMINT vm_graphic_get_screen_height(void)"),
    ROW("vm_graphic_setcolor", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1, h_setcolor,
        "SDK vmgraph.h: {u32 word565; u32 word888}; uses word888 when non-zero, else expands word565"),
    ROW("vm_graphic_set_clip", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1, h_set_clip,
        "SDK: (x1, y1, x2, y2) inclusive corners; normalized and clipped to the screen"),
    ROW("vm_graphic_active_layer", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_active_layer, "handle 0 is the screen (SUCCEED = 1); other handles fail"),
    ROW("vm_graphic_get_layer_buffer", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_get_layer_buffer, "SDK: VMUINT8* (handle); handle 0 returns the guest-mapped screen"),
    ROW("vm_graphic_blt", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1, h_blt,
        "SDK: (dst, xd, yd, src, xs, ys, w, h, frame); raw RGB565 copy between screen and canvas"),
    ROW("vm_graphic_load_image", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1, h_load_image,
        "SDK: (img, len); PNG decoded into a guest RGB565 canvas, returns its handle"),
    ROW("vm_graphic_get_canvas_buffer", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_get_canvas_buffer, "SDK: (hcanvas); guest pointer of the canvas RGB565 pixels"),
    ROW("vm_graphic_get_img_property", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_get_img_property, "SDK: (hcanvas, frame); guest pointer of frame_prop {w,h}"),
    ROW("vm_graphic_release_canvas", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_release_canvas, "SDK: void (hcanvas); drops the handle (heap is not freed)"),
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

    ROW("vm_graphic_draw_image_from_memory", MRE_SUB_GRAPHICS, MRE_EV_STRONGLY_SUPPORTED,
        1, h_draw_image, "(handle, x, y, data, length); PNG decoded into the screen; other "
        "formats refuse with a named error"),

    ROW("vm_graphic_textout_to_layer", MRE_SUB_GRAPHICS, MRE_EV_STRONGLY_SUPPORTED, 1,
        h_textout, "(layer, x, y, wstr, len); UTF-16LE, drawn with the OS 5x7 font"),
    ROW("vm_graphic_get_string_width", MRE_SUB_GRAPHICS, MRE_EV_CONFIRMED, 1,
        h_text_width, "SDK: (VMWSTR str); scans UTF-16 to NUL, chars * 6 px for the 5x7 cell"),
    ROW("vm_graphic_get_character_height", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_char_height, "8 px cell height"),
    ROW("vm_graphic_get_character_width", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_char_width, "6 px cell width"),
    ROW("vm_graphic_get_string_baseline", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1,
        h_baseline, "row 7 of the cell"),
    ROW("vm_graphic_set_font", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1, h_set_font,
        "font id in r0; recorded, the OS font is used for every id"),
    ROW("vm_font_set_font_style", MRE_SUB_GRAPHICS, MRE_EV_INFERRED, 1, h_set_font,
        "style in r0; recorded, no styled font in this OS yet"),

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
        MOS_NULL, "r0 = callback; called with (event, param); event numbers read from the "
        "app's own switch: 2 start, 3 pause, 4 resume, 6 exit"),
    ROW("vm_reg_keyboard_callback", MRE_SUB_EVENT, MRE_EV_STRONGLY_SUPPORTED, 1,
        MOS_NULL, "r0 = callback; called with (event, key); vmio.h event 1 up, 2 down, 4 repeat"),
    ROW("vm_reg_pen_callback", MRE_SUB_EVENT, MRE_EV_STRONGLY_SUPPORTED, 1,
        MOS_NULL, "r0 = callback; called with (event, x, y); event 1 down, 2 move"),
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
