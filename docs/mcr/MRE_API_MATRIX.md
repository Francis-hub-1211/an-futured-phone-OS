# MRE API matrix

Sinh tự động bởi `tools/gen_api_matrix.py` từ các bảng `MRE_ROW` trong
`src/mcr/runtime/mre_api_gfx.c` và `mre_api_sys.c`. Đừng sửa tay.

Nhãn: **CONFIRMED** (chữ ký và ý nghĩa từ header SDK), **STRONGLY_SUPPORTED**
(header + hành vi game khớp), **INFERRED** (header cho hình dạng, ý nghĩa đọc từ
game hoặc OS này chưa làm được: không SIM, không mạng),
**UNKNOWN** (không có header; chỉ biết tên và cách game gọi, nên trả lời trung
tính và ghi lại khoảng trống thay vì đoán).
Header tham chiếu: `gtrxAC/mre-makefile/sdk/include` (chỉ đọc chữ ký, không chép code).

Import không có trong bảng: trả 0 và được đếm là *unanswered*.

Tổng: 237 hàm.

| Import | Nhóm | Bằng chứng | Ghi chú |
|---|---|---|---|
| `vm_graphic_get_screen_width` | graphics | CONFIRMED | vmgraph.h: VMINT (void); 240 |
| `vm_graphic_get_screen_height` | graphics | CONFIRMED | vmgraph.h: VMINT (void); 320 |
| `vm_graphic_setcolor` | graphics | CONFIRMED | vmgraph.h: (vm_graphic_color*) {u32 565, u32 888}; 888 wins when non-zero |
| `vm_graphic_getcolor` | graphics | CONFIRMED | vmgraph.h: struct returned through the hidden pointer in r0 |
| `vm_graphic_set_clip` | graphics | CONFIRMED | vmgraph.h: (x1, y1, x2, y2) inclusive; limits drawing into layers |
| `vm_graphic_reset_clip` | graphics | CONFIRMED | vmgraph.h: void (void); whole screen |
| `vm_graphic_set_layer_clip` | graphics | INFERRED | vmgraph.h signature; applied as the global clip (one clip kept) |
| `vm_dd_set_clip` | graphics | INFERRED | vmgraph.h: dd (direct draw) clip; direct draw not modelled, no effect |
| `vm_dd_initialize_clip_rect` | graphics | CONFIRMED | vmgfxold.h: void (void); clip back to the full screen |
| `vm_dd_reset_clip` | graphics | CONFIRMED | vmgfxold.h: void (void); clip back to the full screen |
| `vm_dd_load_image` | graphics | STRONGLY_SUPPORTED | vmgfxold.h: (img, len) -> decoded canvas, NULL on failure |
| `vm_dd_get_img_property` | graphics | STRONGLY_SUPPORTED | vmgfxold.h: (img, frame) -> struct frame_prop* |
| `vm_dd_get_frame_number` | graphics | STRONGLY_SUPPORTED | vmgfxold.h: (img) -> frames (1, first frame only) |
| `vm_dd_clean` | graphics | CONFIRMED | vmgfxold.h: (buf, color16) whole buffer |
| `vm_dd_copy` | graphics | INFERRED | vmgfxold.h: vm_graphic_blt args + direction; mirroring not applied |
| `vm_dd_active_layer` | graphics | CONFIRMED | vmgfxold.h: (handle) |
| `vm_graph_release_surface` | graphics | STRONGLY_SUPPORTED | vmgfxold.h: (buffer) free a decoded image |
| `vm_graphic_get_bits_per_pixel` | graphics | CONFIRMED | vmgraph.h: bytes per pixel: 2 |
| `vm_graphic_create_layer` | graphics | CONFIRMED | vmgraph.h: (x, y, w, h, trans); RGB565 buffer in guest heap, handles 0, 1, ... |
| `vm_graphic_create_layer_ex` | graphics | CONFIRMED | vmgraph.h: (x, y, w, h, trans, mode, buf); VM_BUF uses buf, VM_CREATE_CANVAS makes a canvas |
| `vm_graphic_delete_layer` | graphics | CONFIRMED | vmgraph.h: frees the layer; 0 / -1 |
| `vm_graphic_active_layer` | graphics | CONFIRMED | vmgraph.h: VM_GDI_SUCCEED 0 / FAILED -1; target of setpixel/drawtext |
| `vm_graphic_get_layer_count` | graphics | CONFIRMED | vmgraph.h: layers in use |
| `vm_graphic_get_layer_buffer` | graphics | CONFIRMED | vmgraph.h: guest pointer to the layer's RGB565 pixels |
| `vm_graphic_flush_layer` | graphics | CONFIRMED | vmgraph.h: (VMINT* handles, count); composites in order, skipping each layer's trans colour |
| `vm_graphic_clear_layer_bg` | graphics | CONFIRMED | vmgraph.h: fills the layer with its transparent colour (black if none) |
| `vm_graphic_layer_set_trans_color` | graphics | CONFIRMED | vmgraph.h: (handle, trans_color) |
| `vm_graphic_translate_layer` | graphics | CONFIRMED | vmgraph.h: (handle, x, y) moves the layer on screen |
| `vm_graphic_set_layer_opacity` | graphics | INFERRED | vmgraph.h signature; opacity not modelled, layers stay opaque |
| `vm_graphic_set_alpha_blending_layer` | graphics | INFERRED | vmgraph.h signature; alpha layer not modelled |
| `vm_graphic_get_blt_layer_count` | graphics | INFERRED | returns MAX_FLATTEN_LAYER (4) from vmgraph.h |
| `vm_graphic_get_buffer` | graphics | INFERRED | vmgraph.h: VMUINT8* (void); the display buffer |
| `vm_graphic_flush_screen` | graphics | INFERRED | vmgraph.h: void (void); the display is already current |
| `vm_graphic_flush_buffer` | graphics | INFERRED | vmgraph.h: void (void); no effect |
| `vm_initialize_screen_buffer` | graphics | INFERRED | vmgraph.h: void (void); no effect |
| `vm_finalize_screen_buffer` | graphics | INFERRED | vmgraph.h: void (void); no effect |
| `vm_graphic_show_theme_background` | graphics | INFERRED | vmgraph.h: void (void); no theme in this OS |
| `vm_graphic_fill_rect_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h) current colour |
| `vm_graphic_rect_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h) 1 px outline |
| `vm_graphic_line_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x1, y1, x2, y2) |
| `vm_graphic_set_pixel_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y) |
| `vm_graphic_fill_roundrect_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h, corner) |
| `vm_graphic_roundrect_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h, corner) |
| `vm_graphic_fill_ellipse_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h) |
| `vm_graphic_ellipse_ex` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h) |
| `vm_graphic_fill_polygon` | graphics | CONFIRMED | vmgraph.h: (layer, vm_graphic_point* {s16 x, y}, n); even-odd fill |
| `vm_graphic_polygon` | graphics | CONFIRMED | vmgraph.h: (layer, points, n) outline |
| `vm_graphic_textout_to_layer` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, VMWSTR, length); OS 5x7 font |
| `vm_graphic_textout_to_layer_by_baseline` | graphics | CONFIRMED | vmgraph.h: (+ baseline); OS 5x7 font |
| `vm_graphic_drawtext` | graphics | INFERRED | vmgraph.h: (x, y, s, length, color); onto the active layer |
| `vm_graphic_setpixel` | graphics | INFERRED | vmgraph.h: (x, y, color); onto the active layer |
| `vm_graphic_fill_rect` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, line_color, back_color) |
| `vm_graphic_rect` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, color) |
| `vm_graphic_line` | graphics | CONFIRMED | vmgraph.h: (buf, x0, y0, x1, y1, color) |
| `vm_graphic_set_pixel` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, color) |
| `vm_graphic_get_pixel` | graphics | CONFIRMED | vmgraph.h: VMUINT16 (buf, x, y) |
| `vm_graphic_fill_roundrect` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, corner, color) |
| `vm_graphic_roundrect` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, corner, color) |
| `vm_graphic_fill_ellipse` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, color) |
| `vm_graphic_ellipse` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, w, h, color) |
| `vm_graphic_textout` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, s, length, color); OS 5x7 font |
| `vm_graphic_textout_by_baseline` | graphics | CONFIRMED | vmgraph.h: (+ baseline); OS 5x7 font |
| `vm_graphic_blt` | graphics | CONFIRMED | vmgraph.h: (dst, xd, yd, src, xs, ys, w, h, frame); skips a source canvas's trans colour (INFERRED) |
| `vm_graphic_blt_ex` | graphics | CONFIRMED | vmgraph.h: (+ alpha 0..255) blend |
| `vm_graphic_rotate` | graphics | CONFIRMED | vmgraph.h: (buf, x, y, src, frame, 90/180/270 clockwise) |
| `vm_graphic_mirror` | graphics | INFERRED | vmgraph.h: (buf, x, y, src, frame, dir); X = left-right, Y = top-bottom (from the names) |
| `vm_graphic_create_canvas` | graphics | CONFIRMED | vmgraph.h: handle = guest address; pixels at +32 |
| `vm_graphic_release_canvas` | graphics | CONFIRMED | vmgraph.h: frees the canvas memory |
| `vm_graphic_release_canvas_ex` | graphics | CONFIRMED | vmgraph.h: same, returns VM_GDI_SUCCEED |
| `vm_graphic_get_canvas_buffer` | graphics | CONFIRMED | vmgraph.h: pixels = handle + 32 |
| `vm_graphic_get_canvas_buffer_size` | graphics | CONFIRMED | vmgraph.h: w * h * 2 |
| `vm_graphic_get_img_property` | graphics | CONFIRMED | vmgraph.h: struct frame_prop* at handle + 8 (one frame) |
| `vm_graphic_get_img_buffer` | graphics | CONFIRMED | vmgraph.h: frame pixels (frame 0 only) |
| `vm_graphic_get_frame_number` | graphics | CONFIRMED | vmgraph.h: 1 (first frame of a GIF only) |
| `vm_graphic_canvas_set_trans_color` | graphics | CONFIRMED | vmgraph.h: (hcanvas, trans); used by blt |
| `vm_graphic_load_image` | graphics | CONFIRMED | vmgraph.h: (img, len) -> canvas; PNG, GIF (first frame), BMP |
| `vm_graphic_load_image_resized` | graphics | CONFIRMED | vmgraph.h: (img, len, w, h) nearest-neighbour |
| `vm_graphic_draw_image_from_memory` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, data, len); 0 on success |
| `vm_graphic_draw_resized_image_from_memory` | graphics | CONFIRMED | vmgraph.h: (layer, x, y, w, h, data, len) |
| `vm_graphic_get_img_property_ex` | graphics | CONFIRMED | vmgraph.h: (data, len, vm_graphic_imgprop*) |
| `vm_graphic_get_string_width` | graphics | CONFIRMED | vmgraph.h: (VMWSTR); 6 px per char (OS font) |
| `vm_graphic_get_string_height` | graphics | CONFIRMED | vmgraph.h: (VMWSTR); line height of the set font: 14/18/24 |
| `vm_graphic_get_character_height` | graphics | CONFIRMED | vmgraph.h: line height of the set font: 14/18/24 |
| `vm_graphic_get_character_width` | graphics | CONFIRMED | vmgraph.h: (VMWCHAR); 6 px (OS font) |
| `vm_graphic_get_string_baseline` | graphics | CONFIRMED | vmgraph.h: 7 (OS font) |
| `vm_graphic_get_character_info` | graphics | CONFIRMED | vmgraph.h: {dwidth, width, height, ascent, descent} of the OS font |
| `vm_graphic_set_font` | graphics | CONFIRMED | vmgraph.h: (font_size_t) small/medium/large -> OS Inter S/M/L |
| `vm_font_set_font_style` | graphics | CONFIRMED | vmgraph.h: (bold, italic, underline); no styled font, SUCCEED |
| `vm_font_set_font_size` | graphics | CONFIRMED | vmgraph.h: VM_GDI_RESULT (size); one OS font, returns SUCCEED |
| `vm_graphic_is_r2l_state` | graphics | CONFIRMED | vmgraph.h: 0, left-to-right |
| `vm_graphic_is_use_vector_font` | graphics | CONFIRMED | vmgraph.h: 0, bitmap font |
| `vm_malloc` | memory | CONFIRMED | vmstdlib.h: void* (int size); first-fit guest heap, zeroed |
| `vm_calloc` | memory | CONFIRMED | vmstdlib.h: void* (int size); zeroed |
| `vm_realloc` | memory | CONFIRMED | vmstdlib.h: (p, size); copies min(old, new) bytes |
| `vm_free` | memory | CONFIRMED | vmstdlib.h: frees the block; unknown pointers are ignored |
| `vm_global_malloc` | memory | INFERRED | same heap as vm_malloc |
| `vm_global_free` | memory | INFERRED | same heap as vm_free |
| `vm_get_malloc_stat` | memory | CONFIRMED | vmsys.h: malloc_stat_t* {malloc_count, free_count, current, peak, fail_times} |
| `vm_get_mre_total_mem_size` | memory | CONFIRMED | vmsys.h: VMUINT; the guest heap size |
| `vm_memcpy` | memory | CONFIRMED | vmstdlib.h: (dst, src, count) |
| `vm_get_time` | system | CONFIRMED | vmsys.h: vm_time_t {year, mon, day, hour, min, sec}; host clock + run time; 0 |
| `vm_get_tick_count` | system | CONFIRMED | vmsys.h: ms since the app started |
| `vm_exit_app` | system | CONFIRMED | vmsys.h: void (void); stops the app after the current call |
| `vm_get_imei` | system | INFERRED | vmsys.h: VMSTR; a fixed placeholder, this OS has no modem |
| `vm_get_imsi` | system | INFERRED | vmsys.h: VMSTR; a fixed placeholder (no SIM) |
| `vm_get_exec_filename` | system | INFERRED | vmio.h: (VMWSTR out); \"e:\\app.vxp\" |
| `vm_get_vm_tag` | system | CONFIRMED | vmgettag.h: (file, tag, buf, int* size); this app's own container tags; 1 / -1 / -3 |
| `vm_resource_get_data` | resource | STRONGLY_SUPPORTED | vmres.h: (data, offset, size); offset from the resource block (Real Football); 0 on success |
| `vm_resource_get_data_from_file` | resource | INFERRED | vmres.h: (file, data, offset, size); the app's own file, offset as vm_resource_get_data |
| `vm_get_resource_offset` | resource | STRONGLY_SUPPORTED | vmres.h: (res_name) absolute offset in the app file, 0 if absent |
| `vm_get_resource_offset_from_file` | resource | STRONGLY_SUPPORTED | vmres.h: (file, res_name); absolute: the Mtone games vm_file_read the app file there |
| `vm_load_resource` | resource | STRONGLY_SUPPORTED | vmres.h: (name, int* size); copy in guest heap |
| `vm_get_language` | system | CONFIRMED | vmchset.h vm_language_t: ENGLISH (2) |
| `vm_get_system_driver` | system | CONFIRMED | vmio.h: drive letter 'C' |
| `vm_get_removeable_driver` | system | CONFIRMED | vmio.h: drive letter 'E' (memory card) |
| `vm_get_disk_free_space` | system | CONFIRMED | vmio.h: (VMWSTR drive); 32 MiB on C and E |
| `vm_switch_power_saving_mode` | system | CONFIRMED | vmsys.h: 0 |
| `vm_is_support_pen_touch` | system | CONFIRMED | vmsys.h: 0, keypad phone |
| `vm_is_support_wifi` | system | CONFIRMED | 0, no Wi-Fi |
| `vm_wifi_is_connected` | system | CONFIRMED | 0 |
| `vm_has_sim_card` | system | CONFIRMED | vmsim.h: 0, this OS runs without the modem |
| `vm_get_sim_card_status` | system | CONFIRMED | vmsim.h: VM_SIM_STATE_VACANT (0) |
| `vm_get_apn_info` | system | INFERRED | no network: -1 |
| `vm_get_sys_scene` | system | INFERRED | vmsys.h: 0 |
| `vm_pmng_get_current_handle` | system | INFERRED | vmpromng.h: process handle 1 |
| `vm_pmng_state` | system | CONFIRMED | vmpromng.h: VM_PMNG_FOREGROUND (1) |
| `vm_pmng_set_event_filter` | system | INFERRED | VM_PMNG_OP_OK (0) |
| `vm_pmng_restore_default_event_filter` | system | INFERRED | VM_PMNG_OP_OK (0) |
| `vm_pmng_send_app_sys_event` | system | INFERRED | VM_PMNG_OP_OK (0) |
| `vm_sm_load` | system | INFERRED | vmsm.h: no shared modules on this OS: -1 |
| `vm_sm_get_func_entry` | system | INFERRED | no shared modules: 0 |
| `vm_sm_unload` | system | INFERRED | 0 |
| `vm_kbd_set_mode` | system | INFERRED | 0 |
| `vm_set_key_tone_state` | system | INFERRED | 0 |
| `vm_vibrator_once` | system | INFERRED | no vibrator driver: no effect |
| `vm_app_log` | system | CONFIRMED | message stays in guest memory; the log hook shows the call |
| `vm_create_timer` | timer | CONFIRMED | vmtimer.h: (ms, proc); id 1.., -1 when full |
| `vm_create_timer_ex` | timer | CONFIRMED | vmtimer.h: same shape as vm_create_timer |
| `vm_delete_timer` | timer | CONFIRMED | vmtimer.h: 0 / -1; slot reused |
| `vm_delete_timer_ex` | timer | CONFIRMED | vmtimer.h: 0 / -1 |
| `vm_wstrlen` | system | CONFIRMED | vmstdlib.h: UCS-2 units to NUL |
| `vm_wstrcpy` | system | CONFIRMED | vmstdlib.h: returns units copied |
| `vm_wstrncpy` | system | CONFIRMED | vmstdlib.h: (dst, src, length) |
| `vm_wstrcat` | system | CONFIRMED | vmstdlib.h: returns units copied |
| `vm_wstrcmp` | system | CONFIRMED | vmstdlib.h: <0, 0, >0 |
| `vm_wstarts_with` | system | CONFIRMED | vmstdlib.h: 0 when a starts with b |
| `vm_ends_with` | system | CONFIRMED | vmstdlib.h: 0 when s1 ends with s2 |
| `vm_lower_case` | system | CONFIRMED | vmstdlib.h: (dst, src) ASCII |
| `vm_ascii_to_ucs2` | system | CONFIRMED | vmchset.h: (dst, size_bytes, src); 0 / -1 |
| `vm_ucs2_to_ascii` | system | CONFIRMED | vmchset.h: (dst, size, src); non-ASCII -> '?' |
| `vm_ucs2_string` | system | STRONGLY_SUPPORTED | vmio.h example + G-FLY: ASCII -> UCS-2 copy, 2 runtime slots |
| `vm_is_support_keyborad` | system | CONFIRMED | vmio.h: VMINT (void); TRUE, the phone has a keypad |
| `vm_get_gmobi_language` | system | INFERRED | no header; Gangnam Puzzle reads a 2-letter code: \"en\" |
| `vm_get_sysconf` | system | UNKNOWN | no header; buffer layout unknown: untouched, 0 |
| `vm_get_app_state_list` | system | UNKNOWN | no header; buffer layout unknown: untouched, 0 |
| `vm_gb2312_to_ucs2` | system | INFERRED | vmchset.h signature; ASCII kept, GB2312 characters -> '?' (no table yet) |
| `vm_chset_convert` | system | INFERRED | vmchset.h: ASCII/UTF-8/GB2312 <-> UCS-2 for 7-bit text only |
| `vm_file_open` | file | CONFIRMED | vmio.h: RAM file system; handle > 0 or -2 |
| `vm_file_close` | file | CONFIRMED | vmio.h |
| `vm_file_read` | file | CONFIRMED | vmio.h: (h, data, len, *nread); bytes read |
| `vm_file_write` | file | CONFIRMED | vmio.h: (h, data, len, *written); bytes written |
| `vm_file_commit` | file | CONFIRMED | vmio.h: RAM files are always committed: 0 |
| `vm_file_seek` | file | CONFIRMED | vmio.h: BASE_BEGIN 1, CURR 2, END 3 |
| `vm_file_tell` | file | CONFIRMED | vmio.h |
| `vm_file_is_eof` | file | CONFIRMED | vmio.h: 1 at the end |
| `vm_file_getfilesize` | file | CONFIRMED | vmio.h: (h, VMUINT*); 0 |
| `vm_file_delete` | file | CONFIRMED | vmio.h: 0 / -1 |
| `vm_file_rename` | file | CONFIRMED | vmio.h: 0 / -1 |
| `vm_file_mkdir` | file | CONFIRMED | vmio.h: 0, non-zero when it exists |
| `vm_file_rmdir` | file | CONFIRMED | vmio.h: 0 / -1 |
| `vm_file_get_attributes` | file | CONFIRMED | vmio.h: -1 or VM_FS_ATTR_* (DIR 0x10, ARCHIVE 0x20) |
| `vm_file_set_attributes` | file | CONFIRMED | vmio.h: 0 / -1 |
| `vm_find_first` | file | CONFIRMED | vmio.h: (pattern, vm_fileinfo_t*); handle or -1 |
| `vm_find_next` | file | CONFIRMED | vmio.h: (handle, vm_fileinfo_t*); 0 or -1 |
| `vm_find_close` | file | CONFIRMED | vmio.h |
| `vm_find_first_ext` | file | CONFIRMED | vmio.h: (pattern, vm_fileinfo_ext*) |
| `vm_find_next_ext` | file | CONFIRMED | vmio.h |
| `vm_find_close_ext` | file | CONFIRMED | vmio.h |
| `vm_get_filename` | system | CONFIRMED | vmstdlib.h: (path, out) UCS-2, part after the last \ or / |
| `vm_selector_run` | file | CONFIRMED | vmio.h: no system file selector yet: VM_SELECTOR_ERR_NOT_SUPPORT (-2) |
| `vm_input_text` | system | CONFIRMED | vmio.h: no editor screen yet: <0 (failed to open) |
| `vm_input_text2` | system | CONFIRMED | vmio.h: no editor screen yet: <0 |
| `vm_input_text3` | system | CONFIRMED | vmio.h: no editor screen yet: <0 |
| `vm_input_set_editor_title` | system | CONFIRMED | vmio.h: FALSE, no editor screen |
| `vm_sim_card_count` | system | CONFIRMED | vmsim.h: VM_SIM_NO (0), no SIM stack |
| `vm_sms_get_box_size` | system | CONFIRMED | vmsms.h: 0 messages, no SMS store |
| `vm_pmng_set_bg` | system | CONFIRMED | vmpromng.h: one foreground app: VM_PMNG_NO_OP_IN_STATUS (-2) |
| `vm_pmng_get_process_property` | system | CONFIRMED | vmpromng.h: VM_PMNG_PROCESS_NO_EXISTS (-1) |
| `vm_start_app` | system | CONFIRMED | vmpromng.h: void; a second app is not started |
| `vm_start_native_browser` | system | CONFIRMED | vmio.h: -2 not supported, no browser |
| `vm_create_camera_instance` | system | CONFIRMED | vmcamera.h: no camera: VM_CAM_ERR_UNSUPPORT_OPERATION (-5) |
| `vm_camera_register_notify` | system | CONFIRMED | vmcamera.h: VM_CAM_ERR_INVALID_CAM_HANDLE (-4) |
| `vm_camera_get_support_preview_size` | system | CONFIRMED | vmcamera.h: -4, no handle |
| `vm_camera_set_preview_size` | system | CONFIRMED | vmcamera.h: -4, no handle |
| `vm_camera_preview_start` | system | CONFIRMED | vmcamera.h: -4, no handle |
| `vm_camera_preview_stop` | system | CONFIRMED | vmcamera.h: -4, no handle |
| `vm_release_camera_instance` | system | CONFIRMED | vmcamera.h: -4, no handle |
| `vm_editor_create` | system | CONFIRMED | vmeditor.h: NULL, no native editor yet |
| `vm_editor_activate` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_set_IME` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_set_margin` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_set_softkey` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_set_bg_border_style` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_set_multiline_text_font` | system | CONFIRMED | vmeditor.h: void, NULL handle |
| `vm_editor_get_softkey_height` | system | CONFIRMED | vmeditor.h: 0, no editor soft-key bar |
| `vm_sprintf` | system | CONFIRMED | vmstdlib.h: (buf, fmt, ...) integer printf, %f from IEEE bits |
| `vm_vsprintf` | system | CONFIRMED | vmstdlib.h: (buf, fmt, va_list) AAPCS va_list = arg pointer |
| `vm_mul_lang_set_lang` | system | CONFIRMED | vmmullang.h: 1..3 accepted (ENG/CHS/CHT), else 0 |
| `vm_mul_lang_get_lang` | system | CONFIRMED | vmmullang.h: last set, VM_LANG_ENG (1) by default |
| `vm_set_volume` | sound | INFERRED | vmmm.h: 0..6, the game's own volume; 3 (default) and above are full |
| `vm_get_volume` | sound | INFERRED | vmmm.h: the volume set, 3 by default |
| `vm_midi_play_by_bytes` | sound | STRONGLY_SUPPORTED | vmmm.h: (buf, len, repeat, cb); handle >= 1, cb(handle, 2) at the end |
| `vm_midi_play_by_bytes_ex` | sound | INFERRED | vmmm.h: (buf, len, start, repeat, path, cb); the start time is not used |
| `vm_midi_play` | sound | STRONGLY_SUPPORTED | vmmm.h: (resid, repeat, cb); the file comes from vm_reg_res_provider |
| `vm_midi_play_ex` | sound | INFERRED | vmmm.h: (resid, start, repeat, path, cb); the start time is not used |
| `vm_midi_stop` | sound | INFERRED | vmmm.h: stops that handle |
| `vm_midi_stop_all` | sound | INFERRED | vmmm.h: stops MIDI |
| `vm_midi_pause` | sound | INFERRED | vmmm.h: 0, -1 for a handle that is not playing |
| `vm_midi_resume` | sound | INFERRED | vmmm.h: 0, -1 for a handle that is not playing |
| `vm_midi_get_time` | sound | INFERRED | vmmm.h: (handle, *ms) writes ms played |
| `vm_audio_play_bytes` | sound | STRONGLY_SUPPORTED | vmmm.h: (data, len, format, start, path, cb); MP3, PCM WAV, MIDI by content; cb(5) at the end; other formats 0, silent |
| `vm_audio_play_bytes_no_block` | sound | INFERRED | vmmm.h: (data, len, format, path, cb) |
| `vm_audio_play_file` | sound | INFERRED | vmmm.h: (UCS-2 name, cb), a file of vm_file_*; -1 when missing |
| `vm_audio_play_file_ex` | sound | INFERRED | vmmm.h: (name, start, path, cb) |
| `vm_audio_stop` | sound | INFERRED | vmmm.h: (cb); 0, cb(1) in the next tick |
| `vm_audio_stop_all` | sound | INFERRED | vmmm.h: 0 |
| `vm_audio_pause` | sound | INFERRED | vmmm.h: (cb); 0, cb(2) in the next tick |
| `vm_audio_resume` | sound | INFERRED | vmmm.h: (cb); 0, cb(3) in the next tick |
| `vm_audio_get_time` | sound | INFERRED | vmmm.h: play time; ms INFERRED |
| `vm_audio_bytes_duration` | sound | INFERRED | vmmm.h: (data, len, format); ms INFERRED, -1 when not playable |
| `vm_audio_duration` | sound | INFERRED | vmmm.h: (UCS-2 name); ms INFERRED, -1 when not playable |
| `vm_audio_play_beep` | sound | INFERRED | vmmm.h: a short note |
| `vm_audio_is_app_playing` | sound | INFERRED | vmmm.h: FALSE, no other app plays |
| `vm_audio_is_calling` | sound | INFERRED | vmmm.h: FALSE, no calls |
| `vm_audio_terminate_background_play` | sound | INFERRED | vmmm.h: void, nothing plays in the background |
| `vm_audio_suspend_bg_play` | sound | INFERRED | vmmm.h: no effect |
| `vm_audio_resume_bg_play` | sound | INFERRED | vmmm.h: no effect |
