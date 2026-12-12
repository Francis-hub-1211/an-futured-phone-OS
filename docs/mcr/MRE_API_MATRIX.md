# MRE API matrix

Nguồn: bảng `g_rows[]` trong `src/mcr/runtime/mre_api.c`. Tài liệu và code cùng một
nguồn, nên một dòng sai sẽ hiện ở cả hai chỗ.

Nhãn: **CONFIRMED** (header SDK hoặc hai lần chạy khớp), **STRONGLY_SUPPORTED**
(tham số + tác dụng khớp trong code guest), **INFERRED** (chỉ đọc từ code guest),
**UNKNOWN** (chỉ có tên).

## 1. Bảng

| Import | Subsystem | Bằng chứng | Có thân hàm | Ghi chú |
|---|---|---|---|---|
| `vm_get_time` | system | INFERRED | không | guest truyền con trỏ tới cấu trúc 6 trường ngày/giờ; trường chưa xác minh → không ghi gì, trả 0 |
| `vm_app_log` | system | CONFIRMED | có | chuỗi ở `r0`; hai lần chạy in cùng nội dung; trả 0 |
| `vm_get_tick_count` | system | INFERRED | không | cần nguồn tick đã xác minh; chưa nối `mos_plat` |
| `vm_graphic_get_screen_width` | graphics | CONFIRMED | có | header SDK: `VMINT vm_graphic_get_screen_width(void)` |
| `vm_graphic_get_screen_height` | graphics | CONFIRMED | có | header SDK |
| `vm_graphic_setcolor` | graphics | INFERRED | có | đọc half-word RGB565 ở đầu cấu trúc màu |
| `vm_graphic_set_clip` | graphics | INFERRED | có | `(layer, x, y, w, h)` |
| `vm_graphic_active_layer` | graphics | INFERRED | có | trả 0; luôn vẽ vào màn hình chính |
| `vm_graphic_create_layer` | graphics | CONFIRMED | có | chữ ký SDK; handle là giả, nội dung layer không mô phỏng |
| `vm_graphic_create_canvas` | graphics | INFERRED | có | như `create_layer` |
| `vm_graphic_delete_layer` | graphics | CONFIRMED | có | chữ ký SDK; trả 0 |
| `vm_graphic_flush_layer` | graphics | CONFIRMED | có | một màn hình nên không cần flush |
| `vm_graphic_fill_rect_ex` | graphics | INFERRED | có | `(layer, x, y, w, h)` tô màu hiện tại |
| `vm_graphic_rect_ex` | graphics | INFERRED | có | viền 1 pixel |
| `vm_calloc` | memory | STRONGLY_SUPPORTED | có | size ở `r0`; con trỏ guest align 8 từ heap bump |
| `vm_realloc` | memory | STRONGLY_SUPPORTED | có | size mới ở `r1`; **không copy** dữ liệu cũ |
| `vm_free` | memory | STRONGLY_SUPPORTED | có | no-op; heap reset một lần khi đóng app |
| `vm_load_resource` | resource | STRONGLY_SUPPORTED | có | `(tên, size_out)`; copy resource vào heap guest |
| `vm_create_timer` | timer | STRONGLY_SUPPORTED | có | `(interval_ms, callback)`; timer đầu trả 1 |
| `vm_create_timer_ex` | timer | INFERRED | có | như `vm_create_timer` |
| `vm_reg_sysevt_callback` | event | STRONGLY_SUPPORTED | có (chỉ ghi) | địa chỉ callback ở `r0`; không gọi |
| `vm_reg_keyboard_callback` | event | STRONGLY_SUPPORTED | có (chỉ ghi) | địa chỉ callback ở `r0`; không gọi |
| `vm_reg_pen_callback` | event | STRONGLY_SUPPORTED | có (chỉ ghi) | địa chỉ callback ở `r0`; không gọi |

Tổng: **23 dòng**, 19 dòng có thân hàm, 4 dòng không.

## 2. Hàm Tank City thật sự gọi

Lần chạy OS (commit này): 2 import, 2 lần gọi — `vm_get_time` 1, `vm_app_log` 1.
Lần chạy harness tham chiếu (stack `0xAB`, 171.009 lệnh): 21 tên khác nhau —
`vm_get_time`, `vm_app_log`, `vm_calloc`, `vm_reg_sysevt_callback`,
`vm_reg_keyboard_callback`, `vm_reg_pen_callback`, `vm_graphic_get_screen_width`,
`vm_graphic_get_screen_height`, `vm_graphic_set_font`, `vm_font_set_font_style`,
`vm_graphic_get_string_baseline`, `vm_graphic_get_character_height`,
`vm_graphic_get_character_width`, `vm_graphic_active_layer`, `vm_graphic_set_clip`,
`vm_graphic_setcolor`, `vm_graphic_fill_rect_ex`, `vm_graphic_draw_image_from_memory`,
`vm_load_resource`, `vm_get_tick_count`, `vm_create_timer`.

Container có 55 resource và nhiều tên `vm_*` trong chuỗi RO. Tên nào không có trong
bảng trên thì là **UNKNOWN**: runtime ghi tên, trả 0, và tăng bộ đếm `unanswered`.

## 3. Điều kiện để nâng một dòng

- `UNKNOWN → INFERRED`: đọc được tham số từ code guest (giá trị `r0..r3` + cách dùng).
- `INFERRED → STRONGLY_SUPPORTED`: hai nguồn độc lập khớp (guest + harness, hoặc guest + header).
- `STRONGLY_SUPPORTED → CONFIRMED`: header SDK nêu prototype, hoặc có test chứng minh hành vi.

Không nâng nhãn khi chỉ "thấy hợp lý".
