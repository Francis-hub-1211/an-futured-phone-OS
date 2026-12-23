/* MasstelOS - MRE Runtime internal interfaces.
 *
 * Only the mre_*.c files of src/mcr/runtime/ include this. A caller of the
 * runtime uses mre_runtime.h and nothing else.
 */
#ifndef MRE_INTERNAL_H
#define MRE_INTERNAL_H

#include "mre_runtime.h"

/* mre_loader.c: container -> guest regions, entry registers, context block. */
mcr_status mre_loader_setup(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes);
void mre_loader_release(mre_runtime *rt);

/* mre_mem.c: first-fit allocator inside the guest heap. 0 means no room. */
u32 mre_mem_alloc(mre_runtime *rt, u32 bytes);
void mre_mem_free(mre_runtime *rt, u32 addr);
u32 mre_mem_realloc(mre_runtime *rt, u32 addr, u32 bytes);
u32 mre_mem_size(const mre_runtime *rt, u32 addr);
u32 mre_mem_free_bytes(const mre_runtime *rt);
void mre_mem_reset(mre_runtime *rt);

/* mre_gfx.c: a drawable RGB565 surface (display, layer or canvas). */
typedef struct {
    u16 *px;
    u32 addr;          /* guest address of the pixels */
    int w, h;
    int ox, oy;        /* position on screen (layers), for the clip */
    int clipped;       /* 1: vm_graphic_set_clip applies */
    s32 trans;         /* transparent colour, MRE_NO_TRANS when none */
} mre_surf;

void mre_gfx_reset(mre_runtime *rt);
void mre_gfx_set_color(mre_runtime *rt, const u8 *raw8);
void mre_gfx_set_clip(mre_runtime *rt, int x1, int y1, int x2, int y2);
void mre_gfx_reset_clip(mre_runtime *rt);
int mre_gfx_layer_surf(mre_runtime *rt, s32 handle, mre_surf *s);
int mre_gfx_buf_surf(mre_runtime *rt, u32 addr, mre_surf *s);
void mre_gfx_pixel(mre_runtime *rt, const mre_surf *s, int x, int y, u16 c);
void mre_gfx_blend(mre_runtime *rt, const mre_surf *s, int x, int y, u8 r, u8 g, u8 b, u8 a);
void mre_gfx_fill(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h, u16 c);
void mre_gfx_frame(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h, u16 c);
void mre_gfx_line(mre_runtime *rt, const mre_surf *s, int x0, int y0, int x1, int y1, u16 c);
void mre_gfx_ellipse(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h, u16 c, int fill);
void mre_gfx_roundrect(mre_runtime *rt, const mre_surf *s, int x, int y, int w, int h,
                       int corner, u16 c, int fill);
void mre_gfx_polygon(mre_runtime *rt, const mre_surf *s, u32 pts, int n, u16 c, int fill);
void mre_gfx_blit(mre_runtime *rt, const mre_surf *dst, int xd, int yd, const mre_surf *src,
                  int xs, int ys, int w, int h, u32 alpha, int transform);
void mre_gfx_blt(mre_runtime *rt, u32 dst, int xd, int yd, u32 src, int xs, int ys,
                 int w, int h, u32 alpha, int transform);
s32 mre_gfx_create_layer(mre_runtime *rt, int x, int y, int w, int h, s32 trans,
                         u32 mode, u32 buf);
s32 mre_gfx_delete_layer(mre_runtime *rt, s32 handle);
u32 mre_gfx_get_layer_buffer(mre_runtime *rt, u32 handle);
s32 mre_gfx_layer_set_trans(mre_runtime *rt, s32 handle, s32 trans);
s32 mre_gfx_translate_layer(mre_runtime *rt, s32 handle, int x, int y);
s32 mre_gfx_layer_exists(mre_runtime *rt, s32 handle);
s32 mre_gfx_flush(mre_runtime *rt, u32 handles_addr, u32 count);
s32 mre_gfx_clear_layer(mre_runtime *rt, s32 handle);
const u16 *mre_gfx_visible(const mre_runtime *rt);
u32 mre_gfx_create_canvas(mre_runtime *rt, u32 w, u32 h);
mre_canvas *mre_gfx_canvas_by_handle(mre_runtime *rt, u32 handle);
void mre_gfx_canvas_set_trans(mre_runtime *rt, mre_canvas *c, s32 trans);
void mre_gfx_release_canvas(mre_runtime *rt, u32 handle);
u32 mre_gfx_canvas_pixels(const mre_canvas *c);

/* mre_text.c: UTF-16 text with the OS 5x7 font. */
void mre_text_draw(mre_runtime *rt, const mre_surf *s, u32 addr, u32 len, int x, int y,
                   u16 color);
u32 mre_text_measure(mre_runtime *rt, u32 addr);
/* Metrics of the font chosen with vm_graphic_set_font (mre_text.c). */
u32 mre_text_char_width(mre_runtime *rt, u32 ch);
u32 mre_text_height(mre_runtime *rt);
u32 mre_text_baseline(mre_runtime *rt);

/* mre_img.c: PNG/GIF/BMP held in guest memory. */
int mre_img_size(mre_runtime *rt, u32 addr, u32 len, u32 *w, u32 *h);
mcr_status mre_img_draw_to(mre_runtime *rt, const mre_surf *s, u32 addr, u32 len,
                           int x, int y, u32 dw, u32 dh);
u32 mre_img_load_canvas(mre_runtime *rt, u32 addr, u32 len, u32 dw, u32 dh);

/* mre_fs.c: RAM file system behind vm_file_* (paths are UCS-2 in guest memory). */
void mre_fs_reset(mre_runtime *rt);
s32 mre_fs_open(mre_runtime *rt, u32 wpath, u32 mode, u32 binary);
s32 mre_fs_close(mre_runtime *rt, s32 h);
s32 mre_fs_read(mre_runtime *rt, s32 h, u32 dst, u32 size, u32 nread_ptr);
s32 mre_fs_write(mre_runtime *rt, s32 h, u32 src, u32 size, u32 nwritten_ptr);
s32 mre_fs_seek(mre_runtime *rt, s32 h, s32 offset, u32 base);
s32 mre_fs_tell(mre_runtime *rt, s32 h);
s32 mre_fs_eof(mre_runtime *rt, s32 h);
s32 mre_fs_size(mre_runtime *rt, s32 h, u32 size_ptr);
s32 mre_fs_delete(mre_runtime *rt, u32 wpath);
s32 mre_fs_rename(mre_runtime *rt, u32 wold, u32 wnew);
s32 mre_fs_mkdir(mre_runtime *rt, u32 wpath);
s32 mre_fs_rmdir(mre_runtime *rt, u32 wpath);
s32 mre_fs_get_attr(mre_runtime *rt, u32 wpath);
s32 mre_fs_set_attr(mre_runtime *rt, u32 wpath, u32 attr);
s32 mre_fs_find_first(mre_runtime *rt, u32 wpattern, u32 info_ptr, int ext);
s32 mre_fs_find_next(mre_runtime *rt, u32 info_ptr, int ext);
/* A guest path as the file system keeps it (out: MRE_FS_NAME bytes), and where
 * the bytes of such a file are now. 0 when there is none. */
int mre_fs_path(mre_runtime *rt, u32 wpath, char *out);
int mre_fs_lookup(mre_runtime *rt, const char *name, u32 *addr, u32 *size);

/* mre_res.c: loads one named resource into guest memory. 0 when absent. */
u32 mre_res_load(mre_runtime *rt, u32 name_addr, u32 size_addr);

/* mre_event.c: records one callback registration, returns the callback value. */
void mre_event_register(mre_runtime *rt, const char *name, u32 cb);
void mre_event_reset(mre_runtime *rt);

/* mre_timer.c: records one timer, returns the id the guest sees. */
u32 mre_timer_create(mre_runtime *rt, u32 interval_ms, u32 cb);
s32 mre_timer_delete(mre_runtime *rt, u32 id);
void mre_timer_reset(mre_runtime *rt);

/* mre_input.c: key queue for the guest (queued only, never delivered yet). */
void mre_input_reset(mre_runtime *rt);
void mre_input_push(mre_runtime *rt, int key);
u32 mre_input_pending(const mre_runtime *rt);
int mre_input_pop(mre_runtime *rt);

/* mre_event.c: enter one guest callback with its own stack frame. */
mcr_status mre_event_call(mre_runtime *rt, u32 addr, u32 a0, u32 a1, u32 a2,
                          u32 budget);
/* The same, and what the callback returned (0 when it did not finish). */
mcr_status mre_event_call_ret(mre_runtime *rt, u32 addr, u32 a0, u32 a1, u32 a2,
                              u32 budget, u32 *ret);

/* mre_timer.c: call every timer whose due time has passed. */
mcr_status mre_timer_tick(mre_runtime *rt, u32 now_ms, u32 budget);

/* API tables. Each mre_api_*.c file owns the rows of its subsystem; mre_api.c
 * looks names up across all of them and dispatches. */
typedef u32 (*mre_handler)(mre_runtime *rt, const u32 *a);
typedef struct {
    mre_api_desc desc;
    mre_handler fn;
} mre_row;
#define MRE_ROW(n, sub, ev, fn, note) { { n, sub, ev, 1, note }, fn }
#define MRE_ROW_NONE(n, sub, ev, note) { { n, sub, ev, 0, note }, MOS_NULL }
extern const mre_row mre_rows_gfx[];
extern const u16 mre_rows_gfx_count;
extern const mre_row mre_rows_sys[];
extern const u16 mre_rows_sys_count;
/* mre_sound.c: vm_audio_*, vm_midi_*, volume. */
void mre_sound_reset(mre_runtime *rt);
mcr_status mre_sound_tick(mre_runtime *rt, u32 budget);
u32 mre_h_midi_play_bytes(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_play_bytes_ex(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_play(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_play_ex(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_stop(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_stop_all(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_pause(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_resume(mre_runtime *rt, const u32 *a);
u32 mre_h_midi_get_time(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_play_bytes(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_play_bytes_nb(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_play_file(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_play_file_ex(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_stop(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_stop_all(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_pause(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_resume(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_get_time(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_bytes_duration(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_duration(mre_runtime *rt, const u32 *a);
u32 mre_h_audio_beep(mre_runtime *rt, const u32 *a);
u32 mre_h_set_volume(mre_runtime *rt, const u32 *a);
u32 mre_h_get_volume(mre_runtime *rt, const u32 *a);
/* mre_api_dev.c: phone services the OS lacks, answered per the SDK headers. */
u32 mre_h_get_filename(mre_runtime *rt, const u32 *a);
u32 mre_h_layer_count(mre_runtime *rt, const u32 *a);
u32 mre_h_selector_run(mre_runtime *rt, const u32 *a);
u32 mre_h_input_text(mre_runtime *rt, const u32 *a);
u32 mre_h_editor_title(mre_runtime *rt, const u32 *a);
u32 mre_h_sim_count(mre_runtime *rt, const u32 *a);
u32 mre_h_sms_box_size(mre_runtime *rt, const u32 *a);
u32 mre_h_pmng_set_bg(mre_runtime *rt, const u32 *a);
u32 mre_h_pmng_property(mre_runtime *rt, const u32 *a);
u32 mre_h_start_app(mre_runtime *rt, const u32 *a);
u32 mre_h_browser(mre_runtime *rt, const u32 *a);
u32 mre_h_cam_create(mre_runtime *rt, const u32 *a);
u32 mre_h_cam_other(mre_runtime *rt, const u32 *a);
u32 mre_h_editor_create(mre_runtime *rt, const u32 *a);
u32 mre_h_editor_void(mre_runtime *rt, const u32 *a);
/* mre_fmt.c: vm_sprintf / vm_vsprintf / vm_mul_lang_* handlers. */
u32 mre_h_sprintf(mre_runtime *rt, const u32 *a);
u32 mre_h_vsprintf(mre_runtime *rt, const u32 *a);
u32 mre_h_lang_set(mre_runtime *rt, const u32 *a);
u32 mre_h_lang_get(mre_runtime *rt, const u32 *a);
/* Argument n of the current import call (AAPCS: r0-r3, then the stack). */
u32 mre_arg(mre_runtime *rt, int n);

/* mre_api.c: name -> trampoline address; dispatch of `svc 0x800000|index`. */
u32 mre_api_resolve(mre_runtime *rt, const char *name);
u32 mre_api_dispatch(mre_runtime *rt, u16 index);
void mre_api_reset(mre_runtime *rt);

/* mre_lifecycle.c: state transitions with a reason string. */
void mre_lifecycle_set(mre_runtime *rt, mre_state state, const char *reason);

/* Small helpers shared by the modules above. */
u32 mre_rd32(const u8 *p);
void mre_wr32(u8 *p, u32 v);
int mre_streq(const char *a, const char *b);
int mre_strprefix(const char *s, const char *prefix);

#endif /* MRE_INTERNAL_H */
