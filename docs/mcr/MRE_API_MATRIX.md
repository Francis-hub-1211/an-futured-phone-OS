# MRE API matrix

Nguồn: bảng `g_rows[]` trong `src/mcr/runtime/mre_api.c`. Tài liệu và code cùng một
nguồn, nên một dòng sai sẽ hiện ở cả hai chỗ.

Nhãn: **CONFIRMED** (header SDK hoặc hai lần chạy khớp), **STRONGLY_SUPPORTED**
(tham số + tác dụng khớp trong code guest), **INFERRED** (chỉ đọc từ code guest),
**UNKNOWN** (chỉ có tên). Nguồn header tham chiếu: `vmgraph.h`, `vmio.h`, `vmsys.h`
trong `gtrxAC/mre-makefile` (chỉ đọc để đối chiếu chữ ký, không chép code).

## 1. Bảng

| Import | Subsystem | Bằng chứng | Có thân hàm | Ghi chú |
|---|---|---|---|---|
| `vm_get_time` | system | INFERRED | không | guest passes a 6-field date/time structure and formats it; the fields are not verified, so nothing is written and 0 is returned |
| `vm_app_log` | system | CONFIRMED | có | message pointer in r0; both runs print the same text; returns 0 |
| `vm_get_tick_count` | system | STRONGLY_SUPPORTED | có | returns ms since the host loop started; the guest compares it against its own animation deadlines |
| `vm_graphic_get_screen_width` | graphics | CONFIRMED | có | SDK header: VMINT vm_graphic_get_screen_width(void) |
| `vm_graphic_get_screen_height` | graphics | CONFIRMED | có | SDK header: VMINT vm_graphic_get_screen_height(void) |
| `vm_graphic_setcolor` | graphics | CONFIRMED | có | SDK vmgraph.h: {u32 word565; u32 word888}; uses word888 when non-zero, else expands word565 |
| `vm_graphic_set_clip` | graphics | CONFIRMED | có | SDK: (x1, y1, x2, y2) inclusive corners; normalized and clipped to the screen |
| `vm_graphic_active_layer` | graphics | INFERRED | có | handle 0 is the screen (SUCCEED = 1); other handles fail |
| `vm_graphic_get_layer_buffer` | graphics | CONFIRMED | có | SDK: VMUINT8* (handle); handle 0 returns the guest-mapped screen |
| `vm_graphic_blt` | graphics | CONFIRMED | có | SDK: (dst, xd, yd, src, xs, ys, w, h, frame); raw RGB565 copy between screen and canvas |
| `vm_graphic_load_image` | graphics | CONFIRMED | có | SDK: (img, len); PNG decoded into a guest RGB565 canvas, returns its handle |
| `vm_graphic_get_canvas_buffer` | graphics | CONFIRMED | có | SDK: (hcanvas); guest pointer of the canvas RGB565 pixels |
| `vm_graphic_get_img_property` | graphics | CONFIRMED | có | SDK: (hcanvas, frame); guest pointer of frame_prop {w,h} |
| `vm_graphic_release_canvas` | graphics | CONFIRMED | có | SDK: void (hcanvas); drops the handle (heap is not freed) |
| `vm_graphic_create_layer` | graphics | CONFIRMED | có | SDK header signature; returns a placeholder handle, contents not modelled |
| `vm_graphic_create_canvas` | graphics | INFERRED | có | same shape as create_layer; placeholder handle |
| `vm_graphic_delete_layer` | graphics | CONFIRMED | có | SDK header signature; returns 0 |
| `vm_graphic_flush_layer` | graphics | CONFIRMED | có | SDK header signature; the single screen needs no flush |
| `vm_graphic_fill_rect_ex` | graphics | INFERRED | có | (layer, x, y, w, h) fills with the current colour |
| `vm_graphic_rect_ex` | graphics | INFERRED | có | (layer, x, y, w, h) draws a one-pixel outline |
| `vm_graphic_draw_image_from_memory` | graphics | STRONGLY_SUPPORTED | có | (handle, x, y, data, length); PNG decoded into the screen; other formats refuse with a named error |
| `vm_graphic_textout_to_layer` | graphics | STRONGLY_SUPPORTED | có | (layer, x, y, wstr, len); UTF-16LE, drawn with the OS 5x7 font |
| `vm_graphic_get_string_width` | graphics | CONFIRMED | có | SDK: (VMWSTR str); scans UTF-16 to NUL, chars * 6 px for the 5x7 cell |
| `vm_graphic_get_character_height` | graphics | INFERRED | có | 8 px cell height |
| `vm_graphic_get_character_width` | graphics | INFERRED | có | 6 px cell width |
| `vm_graphic_get_string_baseline` | graphics | INFERRED | có | row 7 of the cell |
| `vm_graphic_set_font` | graphics | INFERRED | có | font id in r0; recorded, the OS font is used for every id |
| `vm_font_set_font_style` | graphics | INFERRED | có | style in r0; recorded, no styled font in this OS yet |
| `vm_calloc` | memory | STRONGLY_SUPPORTED | có | size in r0; 8-byte aligned guest pointer from the bump heap |
| `vm_realloc` | memory | STRONGLY_SUPPORTED | có | new size in r1; allocates only, the old bytes are NOT copied |
| `vm_free` | memory | STRONGLY_SUPPORTED | có | no-op; the heap is reset as one block when the app closes |
| `vm_load_resource` | resource | STRONGLY_SUPPORTED | có | (name, size_out); copies the resource into guest heap memory |
| `vm_create_timer` | timer | STRONGLY_SUPPORTED | có | (interval_ms, callback); recorded, first timer returns 1 |
| `vm_create_timer_ex` | timer | INFERRED | có | same shape as vm_create_timer |
| `vm_reg_sysevt_callback` | event | STRONGLY_SUPPORTED | có | r0 = callback; called with (event, param); event numbers read from the app's own switch: 2 start, 3 pause, 4 resume, 6 exit |
| `vm_reg_keyboard_callback` | event | STRONGLY_SUPPORTED | có | r0 = callback; called with (event, key); vmio.h event 1 up, 2 down, 4 repeat |

Tổng: **36 dòng**, 35 dòng có thân hàm, 1 dòng không.

## 2. Hàm Tank City thật sự gọi

Lần chạy runtime sau khi nối màn hình vào bộ nhớ guest (mô phỏng 17 giây, có phím):

- Trước khi bấm phím: intro (splash 5.dat, tiêu đề 44.dat, dòng chữ "Enemy is coming......").
- OK lần 1: bỏ intro, vào menu chính (banner 49.dat + START / SELECT LEVEL / INSTRUCTION / EXIT).
- OK lần 2: hiện "LEVEL 1", rồi vẽ bàn chơi từ tile và sprite, quân địch di chuyển.
- Phím mũi tên (giữ 150 ms) làm xe tăng người chơi dịch chuyển; OK bắn đạn.

Các import đã gặp trong lần chạy đó: `vm_get_time` (chưa có thân, 100 lần),
`vm_app_log`, `vm_calloc`, `vm_free`, `vm_load_resource`, `vm_reg_sysevt_callback`,
`vm_reg_keyboard_callback`, `vm_reg_pen_callback`, `vm_get_tick_count`,
`vm_create_timer`, `vm_graphic_get_screen_width/height`, `vm_graphic_set_font`,
`vm_font_set_font_style`, `vm_graphic_get_character_height`,
`vm_graphic_get_character_width`, `vm_graphic_get_string_width`,
`vm_graphic_get_string_baseline`, `vm_graphic_textout_to_layer`,
`vm_graphic_active_layer`, `vm_graphic_set_clip`, `vm_graphic_setcolor`,
`vm_graphic_fill_rect_ex`, `vm_graphic_draw_image_from_memory`,
`vm_graphic_load_image`, `vm_graphic_get_canvas_buffer`,
`vm_graphic_get_layer_buffer`, `vm_graphic_blt`, `vm_graphic_release_canvas`.

Mọi import ở trên đều có thân hàm trừ `vm_get_time` (không ghi cấu trúc ngày giờ
vì chưa xác minh bố cục trường). Tên nào không có trong bảng thì là **UNKNOWN**:
runtime ghi tên, trả 0, và tăng bộ đếm `unanswered`.

## 3. Mã phím và sự kiện (vmio.h)

- Bàn phím: `vm_key_handler_t(VMINT event, VMINT keycode)`.
  Event: UP=1, DOWN=2, LONG_PRESS=3, REPEAT=4.
- Key code: UP=-1, DOWN=-2, LEFT=-3, RIGHT=-4, OK=-5, LEFT_SOFTKEY=-6,
  RIGHT_SOFTKEY=-7, CLEAR=-8, BACK=-9, số '0'..'9', POUND=35, STAR=42.
- Đồ họa: `vm_graphic_set_clip(x1, y1, x2, y2)` là hai góc bao gồm (inclusive).
- `vm_graphic_blt` tôn trọng vùng clip hiện tại khi đích là màn hình (Tank City
  đặt clip ngay trước mỗi lần blt để tạo hiệu ứng).

## 4. Điều kiện để nâng một dòng

- `UNKNOWN → INFERRED`: đọc được tham số từ code guest (giá trị `r0..r3` + cách dùng).
- `INFERRED → STRONGLY_SUPPORTED`: hai nguồn độc lập khớp (guest + harness, hoặc guest + header).
- `STRONGLY_SUPPORTED → CONFIRMED`: header SDK nêu prototype, hoặc có test chứng minh hành vi.

Không nâng nhãn khi chỉ "thấy hợp lý".

## 5. Kiểm tra sau khi sửa runtime

- `./build.sh`: 0 lỗi. Host tests 576 checks, MCR tests 814 checks, pack tests 45 checks.
- Mô phỏng 60 giây có 27 lần bấm phím (menu, level 1, di chuyển, bắn):
  62.385 API call, 0 fault, 0 unknown SVC, 0 crash. `unanswered` = 116, tất cả là
  `vm_get_time`. Game đi từ intro qua menu, level 1, rồi tới màn tổng kết level.
- `build/mosemu.exe --vxp` (app thật, 32-bit): chạy 10,4 giây với 10 sự kiện phím
  (OK, mũi tên, OK), 823 lần timer, 14.639.465 pixel, đóng cửa sổ bình thường,
  0 crash. Ảnh runtime: `docs/mcr/screenshots/tank_city_menu.png`,
  `tank_city_level1.png`, `tank_city_gameplay.png`.
