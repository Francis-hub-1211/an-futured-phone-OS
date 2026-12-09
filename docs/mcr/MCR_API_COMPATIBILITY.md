# MCR — Tương thích API MRE (v0.1)

Mức tin cậy: **A** cho các dòng IMPLEMENTED (có code + test), **B** cho dòng
NOT_IMPLEMENTED/BLOCKED (đã có chữ ký, chưa có thân hàm), **C** cho UNKNOWN_SIGNATURE.

## 1. Bảng trạng thái (14 mục, `mcr_api_table()`)

| Tên | Trạng thái | Ghi chú |
|-----|-----------|---------|
| `vm_graphic_get_screen_width` | IMPLEMENTED | trả `fb->width` (240) |
| `vm_graphic_get_screen_height` | IMPLEMENTED | trả `fb->height` (320) |
| `vm_graphic_create_layer` | IMPLEMENTED | layer từ arena, kiểm biên + ngân sách pixel |
| `vm_graphic_delete_layer` | IMPLEMENTED | trả pixel về arena, xoá dirty rect |
| `vm_graphic_flush_layer` | IMPLEMENTED | blit RGB565 + xuyên màu, gộp dirty rect |
| `vm_reg_keyboard_callback` | IMPLEMENTED | một handler, ghi đè handler cũ |
| `vm_file_open` | NOT_IMPLEMENTED | chữ ký đã biết; thiếu ánh xạ UCS-2 → đường dẫn |
| `vm_file_read` | NOT_IMPLEMENTED | cần bảng file của app |
| `vm_file_write` | BLOCKED | HAL chưa có store ghi được |
| `vm_load_resource` | UNKNOWN_SIGNATURE | chỉ thấy tên trong import của VXP |
| `vm_audio_play_bytes` | UNKNOWN_SIGNATURE | như trên |
| `vm_midi_play_by_bytes` | UNKNOWN_SIGNATURE | như trên |
| `vm_timer_create` | UNKNOWN_SIGNATURE | như trên |
| `vm_reg_sysevt_callback` | INTERFACE_ONLY | có event loop, chưa xác minh tập message |

Đếm: 6 IMPLEMENTED / 14. Hàm `mcr_api_implemented_count()` trả 6 và có test.

## 2. Chữ ký đã xác minh (nguồn: `mre-makefile/sdk/include/vmgraph.h`, `vmio.h`)

```c
int  vm_graphic_get_screen_width(void);
int  vm_graphic_get_screen_height(void);
int  vm_graphic_create_layer(int x, int y, int w, int h, int trans);
int  vm_graphic_delete_layer(int handle);
int  vm_graphic_flush_layer(int *handles, int count);
void vm_reg_keyboard_callback(mcr_key_handler handler);
int  vm_file_open(const VMWSTR name, unsigned mode, unsigned binary);
```

MCR export đúng tên và đúng kiểu. Khi chưa bind (`mcr_api_bind`) các hàm trả
`-MCR_ERR_STATE` (âm), không trả handle giả.

## 3. Mã phím (đã xác minh, dùng trong `mcr_input`)

```
VM_KEY_UP -1   DOWN -2   LEFT -3   RIGHT -4   OK -5
LEFT_SOFTKEY -6   RIGHT_SOFTKEY -7   BACK -8
NUM0..NUM9 48..57   STAR 42   POUND 35
Event: UP=1 DOWN=2 LONG_PRESS=3 REPEAT=4
```

## 4. Vì sao không implement thêm

- Mỗi API chưa xác minh chữ ký mà vẫn export sẽ khiến VXP gọi vào một hàm có ABI
  sai ⇒ hỏng stack. Đây là lý do tuyệt đối không "làm cho đủ bảng".
- `vm_load_resource` chỉ thấy **tên** trong import; kiểu tham số (chuỗi UCS-2? ID số?)
  chưa có header. MCR đọc tài nguyên qua `mcr_res_*` (dùng bảng `.vm_res` đã kiểm chứng)
  và để `vm_load_resource` ở UNKNOWN_SIGNATURE cho tới khi có header.

## 5. Đường đi của một lời gọi (khi đã có backend)

```
VXP -> vm_graphic_flush_layer(h, 1)
    -> mcr_api_bound()->gfx
    -> mcr_gfx_flush()  (blit RGB565 + dirty rect)
    -> mos_fb  (MasstelOS HAL)
```

Hiện tại khối "VXP ->" không tồn tại vì chưa có interpreter (xem
`MCR_IMPLEMENTATION_STATUS.md`). Phần còn lại đã chạy và có test.
