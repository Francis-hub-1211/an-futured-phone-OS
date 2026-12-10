# MCR — Kiểm toán API MRE

Phạm vi: 59 tên `vm_*` đọc trực tiếp trong khối code của `Tank City 240x320.vxp`,
đối chiếu với bảng `g_api_table` của MCR (`src/mcr/api/mcr_api.c`).

## 1. Quy tắc

1. Một **tên** không phải một **chữ ký**. Không có header MRE 3.0 trong tay thì mọi
   prototype đều là phỏng đoán. Vì vậy tên chỉ có tên → `UNKNOWN_SIGNATURE`.
2. `IMPLEMENTED` chỉ khi MCR có hàm thật, chữ ký đã kiểm, và có test.
3. Thiếu header ghi là thiếu. Không tự đặt kiểu trả về, không tự đặt
   `__cdecl`/`__stdcall` — MRE trên ARM dùng AAPCS, nhưng đó là suy luận, không phải
   bằng chứng cho từng hàm.

## 2. Tổng hợp

| Trạng thái | Số mục | Nghĩa |
|---|---:|---|
| `IMPLEMENTED` | 6 | có hàm thật + test |
| `INTERFACE_ONLY` | 6 | MCR có khung (event loop, log, exit) nhưng chưa đúng ngữ nghĩa MRE |
| `NOT_IMPLEMENTED` | 6 | chữ ký đã biết, chưa viết |
| `BLOCKED` | 3 | `vm_calloc/realloc/free`: MCR dùng arena, không có malloc từng khối |
| `UNKNOWN_SIGNATURE` | 40 | chỉ thấy tên trong file thật, chưa có header |
| **Tổng bảng** | **61** | 59 tên của Tank City + `vm_file_read`, `vm_timer_create` |

(`vm_file_read`/`vm_timer_create` không xuất hiện trong Tank City nhưng đã có trong
MCR từ trước; giữ lại, không giả vờ chúng không tồn tại.)

## 3. Sáu hàm đã chạy thật (có test)

| Hàm | Ghi chú |
|---|---|
| `vm_graphic_get_screen_width` | trả `fb->width` |
| `vm_graphic_get_screen_height` | trả `fb->height` |
| `vm_graphic_create_layer` | layer lấy từ arena, có kiểm ngân sách pixel |
| `vm_graphic_delete_layer` | trả slot về pool |
| `vm_graphic_flush_layer` | nhận `VMINT*` + số phần tử |
| `vm_reg_keyboard_callback` | một handler, gỡ được |

## 4. Nhóm API theo file thật

| Nhóm | Tên | Trạng thái MCR |
|---|---|---|
| Vòng đời | `vm_main`, `vm_exit_app`, `vm_app_log`, `vm_reg_sysevt_callback`, `vm_reg_keyboard_callback`, `vm_reg_pen_callback` | 1 implemented, 4 interface-only, 1 unknown |
| Đồ hoạ (35) | canvas, layer, blt, ảnh, rect, line, pixel, clip, font, text, rotate, mirror | 5 implemented, 30 unknown |
| Tệp | `vm_file_open`, `vm_file_write`, `vm_file_commit` | not implemented |
| Thời gian | `vm_create_timer`, `vm_get_tick_count`, `vm_get_time` | unknown signature |
| Âm thanh | `vm_audio_play_bytes`, `vm_audio_stop`, `vm_midi_play_by_bytes`, `vm_midi_stop`, `vm_vibrator_once` | unknown signature; không có driver audio |
| Bộ nhớ | `vm_calloc`, `vm_realloc`, `vm_free`, `vm_get_malloc_stat` | blocked |
| Chuỗi/tài nguyên | `vm_load_resource`, `vm_ascii_to_ucs2`, `vm_font_set_font_style` | unknown / not implemented |
| Điểm vào | `vm_get_sym_entry` | interface-only (MREmu cho thấy loader phải cung cấp) |

## 5. Vì sao không viết thêm hàm ngay

Mỗi hàm đồ hoạ MRE nhận con trỏ tới `VMCanvas`/`VMLayer` và trả mã lỗi MRE, không phải
`int` kiểu MCR. Viết sai chữ ký sẽ làm app nhảy vào địa chỉ sai và chết ở chỗ khác —
loại lỗi đắt nhất khi debug trên máy. Cần một trong hai:

1. header `vmgraph.h`/`vmio.h` từ MRE SDK 3.0 (nguồn `raspiduino/mre-sdk` chưa đọc),
2. hoặc bảng symbol trong firmware Mocor (`vmcermng.c` mà RE.SE dẫn) để biết thứ tự
   tham số.

Điều kiện 1 rẻ hơn. Khi có, mỗi hàm chỉ còn là một lớp mỏng trên `mcr_gfx`/`mcr_fs`.

## 6. Điều tài liệu này **không** nói

- Không khẳng định thứ tự tham số của bất kỳ hàm nào.
- Không khẳng định quy ước gọi (AAPCS hay khác).
- Không khẳng định MCR đã "hỗ trợ MRE". 6 hàm trên 59 là 10%.
