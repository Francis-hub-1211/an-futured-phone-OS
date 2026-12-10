# MCR — Phân tích khối thực thi của Tank City

Phạm vi: 231.244 byte giải nén từ stream #1. Chỉ phân tích tĩnh: đọc byte, giải mã
lệnh bằng tay. **Không** chạy code, **không** sửa file.

## 1. Định dạng (A)

| Kiểm tra | Kết quả |
|---|---|
| `7f 45 4c 46` ở bất kỳ đâu | **không có** |
| ELF class/endian/machine | không áp dụng |
| 4 byte đầu | `c8 80 8f e2` = `e28f80c8` |
| Kiến trúc | ARM32, **ARM state** (word đầu là `add`, không phải Thumb) |
| Entry | offset 0 (MREmu đặt `entry = base`) |
| Bảng section/program header | không có |
| Symbol table kiểu ELF | không có |
| Dynamic/relocation section | không có |

Vì vậy đây **không** phải ELF. Nó là khối mã ARM phẳng do packer tạo, được MRE
loader nạp vào RAM rồi nhảy vào offset 0.

## 2. Đoạn khởi động (A — giải mã tay)

```asm
0000  e28f80c8   add  r8, pc, #0xc8      ; r8 = 0xd0 (bảng tham chiếu)
0004  e8980003   ldm  r8, {r0, r1}       ; r0 = 0x38640, r1 = 0x38664
0008  e0800008   add  r0, r0, r8          ; r0 = 0x38710
000c  e0811008   add  r1, r1, r8          ; r1 = 0x38734
0010  e240b001   sub  r11, r0, #1
0014  e1500001   cmp  r0, r1
0018  0a000013   beq  +0x7c
001c  e8b00070   ldmia r0!, {r4, r5, r6}
0020  e1540005   cmp  r4, r5
0024  0afffffa   beq  0x1c
0028  e3140001   tst  r4, #1
002c  1084400b   addne r4, r4, r11
0030  e3150001   tst  r5, #1
0034  1085500b   addne r5, r5, r11
0038  e3150002   tst  r5, #2
003c  10855009   addne r5, r5, r9
0040  e3c55003   bic  r5, r5, #3
0044  e2566010   subs r6, r6, #16
...
```

Đọc được: code tự sửa con trỏ của chính nó khi khởi động. Dùng `r8` làm base, `r11 =
r8 - 1`, `r9` là một base khác do loader đặt. Mọi chi tiết ở
`MCR_RELOCATION_SPEC.md`. Trạng thái hiểu: **PARTIAL**.

## 3. Bảng tên `vm_*` (A)

Trong 231.244 byte có **59** tên API MRE duy nhất, dạng chuỗi ASCII NUL-kết thúc:

```
Vòng đời   vm_main, vm_reg_sysevt_callback, vm_reg_keyboard_callback,
           vm_reg_pen_callback, vm_exit_app, vm_app_log
Đồ hoạ 32  vm_graphic_create_canvas, _create_layer, _create_layer_ex,
           _delete_layer, _active_layer, _flush_layer, _get_canvas_buffer,
           _get_layer_buffer, _release_canvas, _blt, _draw_image_from_memory,
           _load_image, _get_img_property, _get_img_property_ex, _fill_rect_ex,
           _fill_roundrect_ex, _rect_ex, _roundrect_ex, _line_ex,
           _set_pixel, _set_pixel_ex, _get_pixel, _setcolor, _set_clip,
           _set_font, _textout_to_layer, _get_string_width,
           _get_string_baseline, _get_character_width, _get_character_height,
           _get_screen_width, _get_screen_height, _canvas_set_trans_color,
           _mirror, _rotate
Tệp        vm_file_open, vm_file_write, vm_file_commit
Thời gian  vm_create_timer, vm_get_tick_count, vm_get_time
Âm thanh   vm_audio_play_bytes, vm_audio_stop, vm_midi_play_by_bytes,
           vm_midi_stop, vm_vibrator_once
Bộ nhớ     vm_calloc, vm_realloc, vm_free, vm_get_malloc_stat
Khác       vm_load_resource, vm_ascii_to_ucs2, vm_font_set_font_style
```

Ghi chú: một tài liệu trước đây ghi 59 tên nhưng chia "32 hàm đồ hoạ"; danh sách thật
ở trên có **35** mục đồ hoạ (đếm lại từ chuỗi trong blob). Con số đúng là 59 tên tổng,
phân nhóm theo bảng này.

Mỗi tên xuất hiện **một lần** trong vùng rodata. App dùng chúng bằng cách gọi
`vm_get_sym_entry(name)` rồi lưu con trỏ trả về vào vùng RW — xem đoạn code sau.

## 4. Cách app lấy hàm (B — suy ra từ lệnh)

```asm
00e0  e92d4010   push {r4, lr}
00e4  eb00cfd6   bl   ...
00e8  e59f1030   ldr  r1, [pc, #0x30]
00ec  e0811009   add  r1, r1, r9
00f0  e5810000   str  r0, [r1]
00f4  eb00cfd6   bl   ...
...
```

Lặp lại: gọi một hàm (rất có thể `vm_get_sym_entry` với tham số là địa chỉ tên), cộng
`r9` vào offset, lưu con trỏ. Đây là mẫu chuẩn của RVCT/ADS: mọi lời gọi `vm_*` sau đó
đi qua vùng con trỏ này. Mức B vì chưa xác minh tham số của `bl`.

## 5. Chuỗi nhận dạng nguồn gốc (A)

```
c:\[GMobi]\SharedProjects\qvm\qvm.tank.qv\qvm.tank.qv.c
app.TankMIDlet  app.TankCanvas  app.Hero  app.Enemy  app.EnemyPool
app.Bullet  app.Bonus  app.Point
Illegal instruction  Illegal address  Divide By Zero  Out of heap memory
```

Kết luận (B): game gốc là MIDlet J2ME, được công cụ **GMobi QVM** chuyển thành C rồi
biên dịch PIC ARM. Runtime Java nằm ngay trong khối này (không cần Flint). Dù vậy nó
vẫn cần đủ 59 hàm `vm_*` — "không cần J2ME" **không** bằng "chạy được".

## 6. Kích thước và bộ nhớ cần

| Khoản | Byte | Cơ sở |
|---|---:|---|
| RO image | 231.244 | info |
| RW image | 76 | info |
| ZI (BSS) | 5.360 | info |
| **Tổng image** | **236.680** | cộng |
| Heap/stack MREmu cấp thêm | 5.120 | hằng số MREmu (2 KiB heap + 3 KiB stack) |
| RAM app tối thiểu (MREmu) | 1.048.576 | `max(1 MiB, 800 KB)` |
| 1 layer 240x320 RGB565 | 153.600 | toán học |

Không có gì trong khối này đòi hỏi bộ nhớ lớn hơn 1 MiB. Điều đó khớp profile 64MB
của MCR (arena 1 MiB).

## 7. Trạng thái hiểu

| Câu hỏi | Trả lời | Mức |
|---|---|---|
| Có phải ELF? | Không | A |
| Kiến trúc/state? | ARM32 ARM state | A |
| Entry? | offset 0 | A |
| Cần API gì? | 59 tên, đã liệt kê | A |
| Lấy API thế nào? | qua `vm_get_sym_entry` | B |
| Relocation? | tự sửa con trỏ ở offset 0 | PARTIAL |
| Chạy được chưa? | **chưa** — thiếu backend | A |
