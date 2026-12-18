/* Francis's OS - MRE graphics imports (vm_graphic_*, vm_font_*).
 *
 * Signatures are copied from the MRE SDK header vmgraph.h (evidence CONFIRMED
 * for the signature); where the meaning of a value is read from games rather
 * than the header, the row says INFERRED and why. GDI results follow the
 * header: VM_GDI_SUCCEED 0, VM_GDI_FAILED -1, other errors below -1.
 */
#include "mre_internal.h"

#define GDI_OK          0u
#define GDI_FAILED      ((u32)-1)
#define GDI_ERR_CANVAS  ((u32)-3)     /* VM_GDI_ERR_CREATE_CANVAS_FAILED */
#define GDI_ERR_LAYER   ((u32)-4)     /* VM_GDI_ERR_CREATE_LAYER_FAILED  */
#define GDI_ERR_IMAGE   ((u32)-8)     /* VM_GDI_ERR_UNSUPPORT_IMAGE_TYPE */

#define S32(x) ((int)(s32)(x))

static u32 h_screen_width(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return MRE_SCREEN_W; }
static u32 h_screen_height(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return MRE_SCREEN_H; }
static u32 h_zero(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }

static u32 h_setcolor(mre_runtime *rt, const u32 *a)
{
    u8 raw[8];
    if (!mcr_arm_read_bytes(&rt->cpu, a[0], raw, 8)) {
        return GDI_FAILED;
    }
    mre_gfx_set_color(rt, raw);
    return GDI_OK;
}

/* vm_graphic_color vm_graphic_getcolor(void): an 8-byte struct comes back
 * through the hidden result pointer in r0 (AAPCS). */
static u32 h_getcolor(mre_runtime *rt, const u32 *a)
{
    const u32 c = rt->gfx.color;
    const u32 r = ((c >> 11) & 0x1Fu) << 3, g = ((c >> 5) & 0x3Fu) << 2, b = (c & 0x1Fu) << 3;
    mcr_arm_write_u32(&rt->cpu, a[0], c);
    mcr_arm_write_u32(&rt->cpu, a[0] + 4u, (r << 16) | (g << 8) | b);
    return a[0];
}

static u32 h_set_clip(mre_runtime *rt, const u32 *a)
{
    mre_gfx_set_clip(rt, S32(a[0]), S32(a[1]), S32(a[2]), S32(a[3]));
    return 0;
}

static u32 h_reset_clip(mre_runtime *rt, const u32 *a)
{
    (void)a;
    mre_gfx_reset_clip(rt);
    return 0;
}

static u32 h_layer_clip(mre_runtime *rt, const u32 *a)
{
    mre_gfx_set_clip(rt, (s16)(u16)a[1], (s16)(u16)a[2], (s16)(u16)a[3], (s16)(u16)mre_arg(rt, 4));
    return GDI_OK;
}

/* ----------------------------------------------------------------- layers -- */

static u32 h_create_layer(mre_runtime *rt, const u32 *a)
{
    const s32 h = mre_gfx_create_layer(rt, S32(a[0]), S32(a[1]), S32(a[2]), S32(a[3]),
                                       (s32)mre_arg(rt, 4), 0, 0);
    return h < 0 ? GDI_ERR_LAYER : (u32)h;
}

static u32 h_create_layer_ex(mre_runtime *rt, const u32 *a)
{
    const s32 h = mre_gfx_create_layer(rt, S32(a[0]), S32(a[1]), S32(a[2]), S32(a[3]),
                                       (s32)mre_arg(rt, 4), mre_arg(rt, 5), mre_arg(rt, 6));
    return h < 0 ? GDI_ERR_LAYER : (u32)h;
}

static u32 h_delete_layer(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_delete_layer(rt, (s32)a[0]) == 0 ? GDI_OK : GDI_FAILED;
}

static u32 h_active_layer(mre_runtime *rt, const u32 *a)
{
    if (!mre_gfx_layer_exists(rt, (s32)a[0])) {
        return GDI_FAILED;
    }
    rt->gfx.active_layer = (s32)a[0];
    return GDI_OK;
}

static u32 h_get_layer_buffer(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_get_layer_buffer(rt, a[0]);
}

static u32 h_flush_layer(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_flush(rt, a[0], a[1]) == 0 ? GDI_OK : GDI_FAILED;
}

static u32 h_clear_layer_bg(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_clear_layer(rt, (s32)a[0]) == 0 ? GDI_OK : GDI_FAILED;
}

static u32 h_layer_trans(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_layer_set_trans(rt, (s32)a[0], (s32)a[1]) == 0 ? GDI_OK : GDI_FAILED;
}

static u32 h_translate_layer(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_translate_layer(rt, (s32)a[0], S32(a[1]), S32(a[2])) == 0 ? GDI_OK : GDI_FAILED;
}

static u32 h_layer_ok(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_layer_exists(rt, (s32)a[0]) ? GDI_OK : GDI_FAILED;
}

static u32 h_get_buffer(mre_runtime *rt, const u32 *a)
{
    (void)a;
    return rt->gfx.screen != MOS_NULL ? MRE_FB_BASE : 0u;
}

static u32 h_blt_layer_count(mre_runtime *rt, const u32 *a)
{
    (void)rt; (void)a;
    return 4u;      /* vmgraph.h MAX_FLATTEN_LAYER */
}

/* ------------------------------------------------- drawing on a layer -- */

static int target_layer(mre_runtime *rt, u32 handle, mre_surf *s)
{
    return mre_gfx_layer_surf(rt, (s32)handle, s);
}

static u32 h_fill_rect_ex(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_fill(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)), rt->gfx.color);
    }
    return 0;
}

static u32 h_rect_ex(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_frame(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)), rt->gfx.color);
    }
    return 0;
}

static u32 h_line_ex(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_line(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)), rt->gfx.color);
    }
    return 0;
}

static u32 h_set_pixel_ex(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_pixel(rt, &s, S32(a[1]), S32(a[2]), rt->gfx.color);
    }
    return 0;
}

static u32 h_roundrect_ex(mre_runtime *rt, const u32 *a, int fill)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_roundrect(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                          S32(mre_arg(rt, 5)), rt->gfx.color, fill);
    }
    return 0;
}
static u32 h_fill_roundrect_ex(mre_runtime *rt, const u32 *a) { return h_roundrect_ex(rt, a, 1); }
static u32 h_draw_roundrect_ex(mre_runtime *rt, const u32 *a) { return h_roundrect_ex(rt, a, 0); }

static u32 h_ellipse_ex(mre_runtime *rt, const u32 *a, int fill)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_ellipse(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                        rt->gfx.color, fill);
    }
    return 0;
}
static u32 h_fill_ellipse_ex(mre_runtime *rt, const u32 *a) { return h_ellipse_ex(rt, a, 1); }
static u32 h_draw_ellipse_ex(mre_runtime *rt, const u32 *a) { return h_ellipse_ex(rt, a, 0); }

static u32 h_polygon(mre_runtime *rt, const u32 *a, int fill)
{
    mre_surf s;
    if (target_layer(rt, a[0], &s)) {
        mre_gfx_polygon(rt, &s, a[1], S32(a[2]), rt->gfx.color, fill);
    }
    return 0;
}
static u32 h_fill_polygon(mre_runtime *rt, const u32 *a) { return h_polygon(rt, a, 1); }
static u32 h_draw_polygon(mre_runtime *rt, const u32 *a) { return h_polygon(rt, a, 0); }

static u32 h_textout_to_layer(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (!target_layer(rt, a[0], &s)) {
        return GDI_FAILED;
    }
    mre_text_draw(rt, &s, a[3], mre_arg(rt, 4), S32(a[1]), S32(a[2]), rt->gfx.color);
    return GDI_OK;
}

static u32 h_textout_to_layer_bl(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    const int baseline = S32(mre_arg(rt, 5));
    if (!target_layer(rt, a[0], &s)) {
        return GDI_FAILED;
    }
    mre_text_draw(rt, &s, a[3], mre_arg(rt, 4), S32(a[1]),
                  S32(a[2]) + baseline - (int)mre_text_baseline(rt), rt->gfx.color);
    return GDI_OK;
}

/* void vm_graphic_drawtext(x, y, s, length, color): onto the active layer. */
static u32 h_drawtext(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, (u32)rt->gfx.active_layer, &s)) {
        mre_text_draw(rt, &s, a[2], a[3], S32(a[0]), S32(a[1]), (u16)mre_arg(rt, 4));
    }
    return 0;
}

/* void vm_graphic_setpixel(x, y, color): onto the active layer. */
static u32 h_setpixel(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (target_layer(rt, (u32)rt->gfx.active_layer, &s)) {
        mre_gfx_pixel(rt, &s, S32(a[0]), S32(a[1]), (u16)a[2]);
    }
    return 0;
}

/* ------------------------------------------------ drawing on a buffer -- */

static u32 h_fill_rect_buf(mre_runtime *rt, const u32 *a)
{
    /* (buf, x, y, w, h, line_color, back_color): back fill, 1 px line frame */
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        const int w = S32(a[3]), h = S32(mre_arg(rt, 4));
        mre_gfx_fill(rt, &s, S32(a[1]), S32(a[2]), w, h, (u16)mre_arg(rt, 6));
        mre_gfx_frame(rt, &s, S32(a[1]), S32(a[2]), w, h, (u16)mre_arg(rt, 5));
    }
    return 0;
}

static u32 h_rect_buf(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_gfx_frame(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                      (u16)mre_arg(rt, 5));
    }
    return 0;
}

static u32 h_line_buf(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_gfx_line(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                     (u16)mre_arg(rt, 5));
    }
    return 0;
}

static u32 h_set_pixel_buf(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_gfx_pixel(rt, &s, S32(a[1]), S32(a[2]), (u16)a[3]);
    }
    return 0;
}

static u32 h_get_pixel_buf(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    const int x = S32(a[1]), y = S32(a[2]);
    if (mre_gfx_buf_surf(rt, a[0], &s) && x >= 0 && y >= 0 && x < s.w && y < s.h) {
        return s.px[y * s.w + x];
    }
    return 0;
}

static u32 h_roundrect_buf(mre_runtime *rt, const u32 *a, int fill)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_gfx_roundrect(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                          S32(mre_arg(rt, 5)), (u16)mre_arg(rt, 6), fill);
    }
    return 0;
}
static u32 h_fill_roundrect_buf(mre_runtime *rt, const u32 *a) { return h_roundrect_buf(rt, a, 1); }
static u32 h_draw_roundrect_buf(mre_runtime *rt, const u32 *a) { return h_roundrect_buf(rt, a, 0); }

static u32 h_ellipse_buf(mre_runtime *rt, const u32 *a, int fill)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_gfx_ellipse(rt, &s, S32(a[1]), S32(a[2]), S32(a[3]), S32(mre_arg(rt, 4)),
                        (u16)mre_arg(rt, 5), fill);
    }
    return 0;
}
static u32 h_fill_ellipse_buf(mre_runtime *rt, const u32 *a) { return h_ellipse_buf(rt, a, 1); }
static u32 h_draw_ellipse_buf(mre_runtime *rt, const u32 *a) { return h_ellipse_buf(rt, a, 0); }

static u32 h_textout_buf(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_text_draw(rt, &s, a[3], mre_arg(rt, 4), S32(a[1]), S32(a[2]), (u16)mre_arg(rt, 5));
    }
    return 0;
}

static u32 h_textout_buf_bl(mre_runtime *rt, const u32 *a)
{
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        mre_text_draw(rt, &s, a[3], mre_arg(rt, 4), S32(a[1]),
                      S32(a[2]) + S32(mre_arg(rt, 6)) - (int)mre_text_baseline(rt),
                      (u16)mre_arg(rt, 5));
    }
    return 0;
}

/* ---------------------------------------------------------------- blits -- */

static u32 h_blt(mre_runtime *rt, const u32 *a)
{
    /* (dst, xd, yd, src, xs, ys, w, h, frame_index) */
    mre_gfx_blt(rt, a[0], S32(a[1]), S32(a[2]), a[3], S32(mre_arg(rt, 4)),
                S32(mre_arg(rt, 5)), S32(mre_arg(rt, 6)), S32(mre_arg(rt, 7)), 255u, 0);
    return 0;
}

static u32 h_blt_ex(mre_runtime *rt, const u32 *a)
{
    /* (dst, xd, yd, src, xs, ys, w, h, frame_index, alpha) */
    mre_gfx_blt(rt, a[0], S32(a[1]), S32(a[2]), a[3], S32(mre_arg(rt, 4)),
                S32(mre_arg(rt, 5)), S32(mre_arg(rt, 6)), S32(mre_arg(rt, 7)),
                mre_arg(rt, 9), 0);
    return 0;
}

static u32 whole_blt(mre_runtime *rt, const u32 *a, int transform)
{
    mre_surf src;
    if (!mre_gfx_buf_surf(rt, a[3], &src)) {
        return 0;
    }
    mre_gfx_blt(rt, a[0], S32(a[1]), S32(a[2]), a[3], 0, 0, src.w, src.h, 255u, transform);
    return 0;
}

static u32 h_rotate(mre_runtime *rt, const u32 *a)
{
    /* (buf, x, y, src_buf, frame_index, degrees 90/180/270 clockwise) */
    const u32 deg = mre_arg(rt, 5);
    return whole_blt(rt, a, (deg == 90u || deg == 180u || deg == 270u) ? (int)deg : 0);
}

static u32 h_mirror(mre_runtime *rt, const u32 *a)
{
    /* (buf, x, y, src_buf, frame_index, direction): VM_MIRROR_X 0 flips
     * left-right, VM_MIRROR_Y 1 flips top-bottom (INFERRED from the names). */
    return whole_blt(rt, a, mre_arg(rt, 5) == 1u ? 2 : 1);
}

/* -------------------------------------------------------------- canvas -- */

static u32 h_create_canvas(mre_runtime *rt, const u32 *a)
{
    const u32 c = mre_gfx_create_canvas(rt, a[0], a[1]);
    return c != 0 ? c : GDI_ERR_CANVAS;
}

static u32 h_release_canvas(mre_runtime *rt, const u32 *a)
{
    mre_gfx_release_canvas(rt, a[0]);
    return GDI_OK;
}

static u32 h_canvas_buffer(mre_runtime *rt, const u32 *a)
{
    mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    return c != MOS_NULL ? mre_gfx_canvas_pixels(c) : 0u;
}

static u32 h_canvas_buffer_size(mre_runtime *rt, const u32 *a)
{
    mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    return c != MOS_NULL ? c->w * c->h * 2u : 0u;
}

static u32 h_img_property(mre_runtime *rt, const u32 *a)
{
    mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    return c != MOS_NULL ? c->base + MRE_CANVAS_PROP : 0u;
}

static u32 h_frame_number(mre_runtime *rt, const u32 *a)
{
    return mre_gfx_canvas_by_handle(rt, a[0]) != MOS_NULL ? 1u : 0u;
}

static u32 h_canvas_trans(mre_runtime *rt, const u32 *a)
{
    mre_canvas *c = mre_gfx_canvas_by_handle(rt, a[0]);
    if (c == MOS_NULL) {
        return GDI_FAILED;
    }
    mre_gfx_canvas_set_trans(rt, c, (s32)a[1]);
    return GDI_OK;
}

static u32 h_load_image(mre_runtime *rt, const u32 *a)
{
    const u32 c = mre_img_load_canvas(rt, a[0], a[1], 0, 0);
    return c != 0 ? c : GDI_ERR_IMAGE;
}

/* vmgfxold.h, the SDK 2.x "direct draw" names. Each is the vm_graphic_* call
 * the header pairs it with (vmgfxold.h defines vm_graph_load_image as
 * vm_dd_load_image; the old canvas is the same block, frame_prop at +8). */
static u32 h_dd_load_image(mre_runtime *rt, const u32 *a)
{
    /* VMUINT8* (img, len): NULL on failure, not an error code */
    return mre_img_load_canvas(rt, a[0], a[1], 0, 0);
}

static u32 h_dd_clean(mre_runtime *rt, const u32 *a)
{
    /* void (buf, color16): the whole buffer in one colour */
    mre_surf s;
    if (mre_gfx_buf_surf(rt, a[0], &s)) {
        const int was = s.clipped;
        s.clipped = 0;
        mre_gfx_fill(rt, &s, 0, 0, s.w, s.h, (u16)a[1]);
        s.clipped = was;
    }
    return 0;
}

static u32 h_bits_per_pixel(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    (void)a;
    return 2u;      /* vmgraph.h: "the byte number of one pixel" (RGB565) */
}

static u32 h_load_image_resized(mre_runtime *rt, const u32 *a)
{
    const u32 c = mre_img_load_canvas(rt, a[0], a[1], a[2], a[3]);
    return c != 0 ? c : GDI_ERR_IMAGE;
}

static u32 h_draw_image(mre_runtime *rt, const u32 *a)
{
    /* (layer, x, y, data, length) */
    mre_surf s;
    if (!target_layer(rt, a[0], &s)) {
        return GDI_FAILED;
    }
    return mre_img_draw_to(rt, &s, a[3], mre_arg(rt, 4), S32(a[1]), S32(a[2]), 0, 0) == MCR_OK
           ? GDI_OK : GDI_ERR_IMAGE;
}

static u32 h_draw_image_resized(mre_runtime *rt, const u32 *a)
{
    /* (layer, x, y, resized_w, resized_h, data, length) */
    mre_surf s;
    if (!target_layer(rt, a[0], &s)) {
        return GDI_FAILED;
    }
    return mre_img_draw_to(rt, &s, mre_arg(rt, 5), mre_arg(rt, 6), S32(a[1]), S32(a[2]),
                           a[3], mre_arg(rt, 4)) == MCR_OK ? GDI_OK : GDI_ERR_IMAGE;
}

static u32 h_img_property_ex(mre_runtime *rt, const u32 *a)
{
    /* (data, length, vm_graphic_imgprop* {width, height}) */
    u32 w = 0, h = 0;
    if (!mre_img_size(rt, a[0], a[1], &w, &h)) {
        return GDI_ERR_IMAGE;
    }
    mcr_arm_write_u32(&rt->cpu, a[2], w);
    mcr_arm_write_u32(&rt->cpu, a[2] + 4u, h);
    return GDI_OK;
}

/* ---------------------------------------------------------------- fonts -- */

static u32 h_text_width(mre_runtime *rt, const u32 *a) { return mre_text_measure(rt, a[0]); }
static u32 h_text_height(mre_runtime *rt, const u32 *a) { (void)a; return mre_text_height(rt); }
static u32 h_char_width(mre_runtime *rt, const u32 *a) { return mre_text_char_width(rt, a[0] & 0xFFFFu); }
static u32 h_baseline(mre_runtime *rt, const u32 *a) { (void)a; return mre_text_baseline(rt); }

static u32 h_char_info(mre_runtime *rt, const u32 *a)
{
    /* (VMWCHAR c, vm_graphic_char_info *): {dwidth, width, height, ascent,
     * descent} */
    const u32 adv = mre_text_char_width(rt, a[0] & 0xFFFFu);
    mcr_arm_write_u32(&rt->cpu, a[1], adv);
    mcr_arm_write_u32(&rt->cpu, a[1] + 4u, adv);
    mcr_arm_write_u32(&rt->cpu, a[1] + 8u, mre_text_height(rt));
    mcr_arm_write_u32(&rt->cpu, a[1] + 12u, mre_text_baseline(rt));
    mcr_arm_write_u32(&rt->cpu, a[1] + 16u, mre_text_height(rt) - mre_text_baseline(rt));
    return 0;
}

static u32 h_set_font(mre_runtime *rt, const u32 *a)
{
    /* font_size_t: SMALL 0, MEDIUM 1, LARGE 2; anything else is medium */
    rt->gfx.font_id = a[0] <= 2u ? a[0] : 1u;
    return 0;
}

#define G MRE_SUB_GRAPHICS
#define C MRE_EV_CONFIRMED
#define S MRE_EV_STRONGLY_SUPPORTED
#define I MRE_EV_INFERRED

const mre_row mre_rows_gfx[] = {
    MRE_ROW("vm_graphic_get_screen_width", G, C, h_screen_width, "vmgraph.h: VMINT (void); 240"),
    MRE_ROW("vm_graphic_get_screen_height", G, C, h_screen_height, "vmgraph.h: VMINT (void); 320"),
    MRE_ROW("vm_graphic_setcolor", G, C, h_setcolor, "vmgraph.h: (vm_graphic_color*) {u32 565, u32 888}; 888 wins when non-zero"),
    MRE_ROW("vm_graphic_getcolor", G, C, h_getcolor, "vmgraph.h: struct returned through the hidden pointer in r0"),
    MRE_ROW("vm_graphic_set_clip", G, C, h_set_clip, "vmgraph.h: (x1, y1, x2, y2) inclusive; limits drawing into layers"),
    MRE_ROW("vm_graphic_reset_clip", G, C, h_reset_clip, "vmgraph.h: void (void); whole screen"),
    MRE_ROW("vm_graphic_set_layer_clip", G, I, h_layer_clip, "vmgraph.h signature; applied as the global clip (one clip kept)"),
    MRE_ROW("vm_dd_set_clip", G, I, h_zero, "vmgraph.h: dd (direct draw) clip; direct draw not modelled, no effect"),
    MRE_ROW("vm_dd_initialize_clip_rect", G, C, h_reset_clip, "vmgfxold.h: void (void); clip back to the full screen"),
    MRE_ROW("vm_dd_reset_clip", G, C, h_reset_clip, "vmgfxold.h: void (void); clip back to the full screen"),
    MRE_ROW("vm_dd_load_image", G, S, h_dd_load_image, "vmgfxold.h: (img, len) -> decoded canvas, NULL on failure"),
    MRE_ROW("vm_dd_get_img_property", G, S, h_img_property, "vmgfxold.h: (img, frame) -> struct frame_prop*"),
    MRE_ROW("vm_dd_get_frame_number", G, S, h_frame_number, "vmgfxold.h: (img) -> frames (1, first frame only)"),
    MRE_ROW("vm_dd_clean", G, C, h_dd_clean, "vmgfxold.h: (buf, color16) whole buffer"),
    MRE_ROW("vm_dd_copy", G, I, h_blt, "vmgfxold.h: vm_graphic_blt args + direction; mirroring not applied"),
    MRE_ROW("vm_dd_active_layer", G, C, h_active_layer, "vmgfxold.h: (handle)"),
    MRE_ROW("vm_graph_release_surface", G, S, h_release_canvas, "vmgfxold.h: (buffer) free a decoded image"),
    MRE_ROW("vm_graphic_get_bits_per_pixel", G, C, h_bits_per_pixel, "vmgraph.h: bytes per pixel: 2"),

    MRE_ROW("vm_graphic_create_layer", G, C, h_create_layer, "vmgraph.h: (x, y, w, h, trans); RGB565 buffer in guest heap, handles 0, 1, ..."),
    MRE_ROW("vm_graphic_create_layer_ex", G, C, h_create_layer_ex, "vmgraph.h: (x, y, w, h, trans, mode, buf); VM_BUF uses buf, VM_CREATE_CANVAS makes a canvas"),
    MRE_ROW("vm_graphic_delete_layer", G, C, h_delete_layer, "vmgraph.h: frees the layer; 0 / -1"),
    MRE_ROW("vm_graphic_active_layer", G, C, h_active_layer, "vmgraph.h: VM_GDI_SUCCEED 0 / FAILED -1; target of setpixel/drawtext"),
    MRE_ROW("vm_graphic_get_layer_count", G, C, mre_h_layer_count, "vmgraph.h: layers in use"),
    MRE_ROW("vm_graphic_get_layer_buffer", G, C, h_get_layer_buffer, "vmgraph.h: guest pointer to the layer's RGB565 pixels"),
    MRE_ROW("vm_graphic_flush_layer", G, C, h_flush_layer, "vmgraph.h: (VMINT* handles, count); composites in order, skipping each layer's trans colour"),
    MRE_ROW("vm_graphic_clear_layer_bg", G, C, h_clear_layer_bg, "vmgraph.h: fills the layer with its transparent colour (black if none)"),
    MRE_ROW("vm_graphic_layer_set_trans_color", G, C, h_layer_trans, "vmgraph.h: (handle, trans_color)"),
    MRE_ROW("vm_graphic_translate_layer", G, C, h_translate_layer, "vmgraph.h: (handle, x, y) moves the layer on screen"),
    MRE_ROW("vm_graphic_set_layer_opacity", G, I, h_layer_ok, "vmgraph.h signature; opacity not modelled, layers stay opaque"),
    MRE_ROW("vm_graphic_set_alpha_blending_layer", G, I, h_layer_ok, "vmgraph.h signature; alpha layer not modelled"),
    MRE_ROW("vm_graphic_get_blt_layer_count", G, I, h_blt_layer_count, "returns MAX_FLATTEN_LAYER (4) from vmgraph.h"),
    MRE_ROW("vm_graphic_get_buffer", G, I, h_get_buffer, "vmgraph.h: VMUINT8* (void); the display buffer"),
    MRE_ROW("vm_graphic_flush_screen", G, I, h_zero, "vmgraph.h: void (void); the display is already current"),
    MRE_ROW("vm_graphic_flush_buffer", G, I, h_zero, "vmgraph.h: void (void); no effect"),
    MRE_ROW("vm_initialize_screen_buffer", G, I, h_zero, "vmgraph.h: void (void); no effect"),
    MRE_ROW("vm_finalize_screen_buffer", G, I, h_zero, "vmgraph.h: void (void); no effect"),
    MRE_ROW("vm_graphic_show_theme_background", G, I, h_zero, "vmgraph.h: void (void); no theme in this OS"),

    MRE_ROW("vm_graphic_fill_rect_ex", G, C, h_fill_rect_ex, "vmgraph.h: (layer, x, y, w, h) current colour"),
    MRE_ROW("vm_graphic_rect_ex", G, C, h_rect_ex, "vmgraph.h: (layer, x, y, w, h) 1 px outline"),
    MRE_ROW("vm_graphic_line_ex", G, C, h_line_ex, "vmgraph.h: (layer, x1, y1, x2, y2)"),
    MRE_ROW("vm_graphic_set_pixel_ex", G, C, h_set_pixel_ex, "vmgraph.h: (layer, x, y)"),
    MRE_ROW("vm_graphic_fill_roundrect_ex", G, C, h_fill_roundrect_ex, "vmgraph.h: (layer, x, y, w, h, corner)"),
    MRE_ROW("vm_graphic_roundrect_ex", G, C, h_draw_roundrect_ex, "vmgraph.h: (layer, x, y, w, h, corner)"),
    MRE_ROW("vm_graphic_fill_ellipse_ex", G, C, h_fill_ellipse_ex, "vmgraph.h: (layer, x, y, w, h)"),
    MRE_ROW("vm_graphic_ellipse_ex", G, C, h_draw_ellipse_ex, "vmgraph.h: (layer, x, y, w, h)"),
    MRE_ROW("vm_graphic_fill_polygon", G, C, h_fill_polygon, "vmgraph.h: (layer, vm_graphic_point* {s16 x, y}, n); even-odd fill"),
    MRE_ROW("vm_graphic_polygon", G, C, h_draw_polygon, "vmgraph.h: (layer, points, n) outline"),
    MRE_ROW("vm_graphic_textout_to_layer", G, C, h_textout_to_layer, "vmgraph.h: (layer, x, y, VMWSTR, length); OS 5x7 font"),
    MRE_ROW("vm_graphic_textout_to_layer_by_baseline", G, C, h_textout_to_layer_bl, "vmgraph.h: (+ baseline); OS 5x7 font"),
    MRE_ROW("vm_graphic_drawtext", G, I, h_drawtext, "vmgraph.h: (x, y, s, length, color); onto the active layer"),
    MRE_ROW("vm_graphic_setpixel", G, I, h_setpixel, "vmgraph.h: (x, y, color); onto the active layer"),

    MRE_ROW("vm_graphic_fill_rect", G, C, h_fill_rect_buf, "vmgraph.h: (buf, x, y, w, h, line_color, back_color)"),
    MRE_ROW("vm_graphic_rect", G, C, h_rect_buf, "vmgraph.h: (buf, x, y, w, h, color)"),
    MRE_ROW("vm_graphic_line", G, C, h_line_buf, "vmgraph.h: (buf, x0, y0, x1, y1, color)"),
    MRE_ROW("vm_graphic_set_pixel", G, C, h_set_pixel_buf, "vmgraph.h: (buf, x, y, color)"),
    MRE_ROW("vm_graphic_get_pixel", G, C, h_get_pixel_buf, "vmgraph.h: VMUINT16 (buf, x, y)"),
    MRE_ROW("vm_graphic_fill_roundrect", G, C, h_fill_roundrect_buf, "vmgraph.h: (buf, x, y, w, h, corner, color)"),
    MRE_ROW("vm_graphic_roundrect", G, C, h_draw_roundrect_buf, "vmgraph.h: (buf, x, y, w, h, corner, color)"),
    MRE_ROW("vm_graphic_fill_ellipse", G, C, h_fill_ellipse_buf, "vmgraph.h: (buf, x, y, w, h, color)"),
    MRE_ROW("vm_graphic_ellipse", G, C, h_draw_ellipse_buf, "vmgraph.h: (buf, x, y, w, h, color)"),
    MRE_ROW("vm_graphic_textout", G, C, h_textout_buf, "vmgraph.h: (buf, x, y, s, length, color); OS 5x7 font"),
    MRE_ROW("vm_graphic_textout_by_baseline", G, C, h_textout_buf_bl, "vmgraph.h: (+ baseline); OS 5x7 font"),

    MRE_ROW("vm_graphic_blt", G, C, h_blt, "vmgraph.h: (dst, xd, yd, src, xs, ys, w, h, frame); skips a source canvas's trans colour (INFERRED)"),
    MRE_ROW("vm_graphic_blt_ex", G, C, h_blt_ex, "vmgraph.h: (+ alpha 0..255) blend"),
    MRE_ROW("vm_graphic_rotate", G, C, h_rotate, "vmgraph.h: (buf, x, y, src, frame, 90/180/270 clockwise)"),
    MRE_ROW("vm_graphic_mirror", G, I, h_mirror, "vmgraph.h: (buf, x, y, src, frame, dir); X = left-right, Y = top-bottom (from the names)"),

    MRE_ROW("vm_graphic_create_canvas", G, C, h_create_canvas, "vmgraph.h: handle = guest address; pixels at +32"),
    MRE_ROW("vm_graphic_release_canvas", G, C, h_release_canvas, "vmgraph.h: frees the canvas memory"),
    MRE_ROW("vm_graphic_release_canvas_ex", G, C, h_release_canvas, "vmgraph.h: same, returns VM_GDI_SUCCEED"),
    MRE_ROW("vm_graphic_get_canvas_buffer", G, C, h_canvas_buffer, "vmgraph.h: pixels = handle + 32"),
    MRE_ROW("vm_graphic_get_canvas_buffer_size", G, C, h_canvas_buffer_size, "vmgraph.h: w * h * 2"),
    MRE_ROW("vm_graphic_get_img_property", G, C, h_img_property, "vmgraph.h: struct frame_prop* at handle + 8 (one frame)"),
    MRE_ROW("vm_graphic_get_img_buffer", G, C, h_canvas_buffer, "vmgraph.h: frame pixels (frame 0 only)"),
    MRE_ROW("vm_graphic_get_frame_number", G, C, h_frame_number, "vmgraph.h: 1 (first frame of a GIF only)"),
    MRE_ROW("vm_graphic_canvas_set_trans_color", G, C, h_canvas_trans, "vmgraph.h: (hcanvas, trans); used by blt"),
    MRE_ROW("vm_graphic_load_image", G, C, h_load_image, "vmgraph.h: (img, len) -> canvas; PNG, GIF (first frame), BMP"),
    MRE_ROW("vm_graphic_load_image_resized", G, C, h_load_image_resized, "vmgraph.h: (img, len, w, h) nearest-neighbour"),
    MRE_ROW("vm_graphic_draw_image_from_memory", G, C, h_draw_image, "vmgraph.h: (layer, x, y, data, len); 0 on success"),
    MRE_ROW("vm_graphic_draw_resized_image_from_memory", G, C, h_draw_image_resized, "vmgraph.h: (layer, x, y, w, h, data, len)"),
    MRE_ROW("vm_graphic_get_img_property_ex", G, C, h_img_property_ex, "vmgraph.h: (data, len, vm_graphic_imgprop*)"),

    MRE_ROW("vm_graphic_get_string_width", G, C, h_text_width, "vmgraph.h: (VMWSTR); 6 px per char (OS font)"),
    MRE_ROW("vm_graphic_get_string_height", G, C, h_text_height, "vmgraph.h: (VMWSTR); line height of the set font: 14/18/24"),
    MRE_ROW("vm_graphic_get_character_height", G, C, h_text_height, "vmgraph.h: line height of the set font: 14/18/24"),
    MRE_ROW("vm_graphic_get_character_width", G, C, h_char_width, "vmgraph.h: (VMWCHAR); 6 px (OS font)"),
    MRE_ROW("vm_graphic_get_string_baseline", G, C, h_baseline, "vmgraph.h: 7 (OS font)"),
    MRE_ROW("vm_graphic_get_character_info", G, C, h_char_info, "vmgraph.h: {dwidth, width, height, ascent, descent} of the OS font"),
    MRE_ROW("vm_graphic_set_font", G, C, h_set_font, "vmgraph.h: (font_size_t) small/medium/large -> OS Inter S/M/L"),
    MRE_ROW("vm_font_set_font_style", G, C, h_zero, "vmgraph.h: (bold, italic, underline); no styled font, SUCCEED"),
    MRE_ROW("vm_font_set_font_size", G, C, h_zero, "vmgraph.h: VM_GDI_RESULT (size); one OS font, returns SUCCEED"),
    MRE_ROW("vm_graphic_is_r2l_state", G, C, h_zero, "vmgraph.h: 0, left-to-right"),
    MRE_ROW("vm_graphic_is_use_vector_font", G, C, h_zero, "vmgraph.h: 0, bitmap font"),
};

const u16 mre_rows_gfx_count = (u16)(sizeof(mre_rows_gfx) / sizeof(mre_rows_gfx[0]));
