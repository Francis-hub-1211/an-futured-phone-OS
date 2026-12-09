# MCR — Tối ưu hoá (v0.1)

Mọi con số ở đây là **đo được** trên máy phát triển bằng chính flag của payload
(`arm-freestanding-eabi`, `-O2`), trừ khi ghi rõ là ước lượng.

## 1. Số đo thật

### Kích thước code MCR cho ARM

```
objects=14 text=35876 rodata=464 data=0 bss=12
flash(.text+.rodata+.data)=36340 B      (~35,5 KiB)
static_ram(.data+.bss)=12 B
```

Từng module (`tools/mcr_size.py`):

| Object | text | rodata | bss |
|--------|-----:|-------:|----:|
| mcr_diag.o | 20.048 | 0 | 0 |
| mcr_app.o | 3.044 | 24 | 0 |
| mcr_gfx.o | 1.968 | 0 | 0 |
| mcr_parser.o | 1.724 | 0 | 0 |
| mcr_fs.o | 1.672 | 0 | 8 |
| mcr_res.o | 1.648 | 0 | 0 |
| mcr_mem.o | 1.192 | 0 | 0 |
| mcr_backend.o | 1.184 | 0 | 0 |
| mcr_time.o | 948 | 0 | 0 |
| mcr_api.o | 820 | 192 | 4 |
| mcr_input.o | 552 | 80 | 0 |
| mcr_audio.o | 484 | 0 | 0 |
| mcr_validate.o | 416 | 0 | 0 |
| mcr_core.o | 176 | 168 | 0 |

Nhận xét thẳng: `mcr_diag` chiếm **55 %** code MCR vì hàm báo cáo chèn rất nhiều chuỗi
khoá. Nó chỉ cần cho chẩn đoán; nếu cần bản nhỏ nhất, bỏ `mcr_diag.c` khỏi `MCR_SRC`
là giảm còn ~15,8 KiB. Đã ghi vào mục 5, chưa làm vì bản hiện tại vẫn nhỏ so với payload
50 KiB của cả hệ điều hành.

### Payload ARM

```
build/masstelos.bin   55.700 B
build/masstelos.dhtb  56.212 B
```

Hiện `arm_main` **chưa** gọi MCR, nên `--gc-sections` loại toàn bộ MCR khỏi payload:
build có MCR và build không có MCR cho ra `.bin` **giống nhau từng byte**
(sha256 trùng). Nói cách khác: chi phí thực tế lúc này là 0 B, và chi phí khi nối vào
sẽ là ~35,5 KiB như bảng trên.

## 2. RAM

| Kỹ thuật | Ở đâu | Lý do |
|----------|-------|-------|
| Không `malloc`, không libc | toàn bộ `src/mcr` | không phân mảnh, không phụ thuộc |
| Một khối backing duy nhất | `mcr_mem_init` | arena và pool nằm liền nhau: HAL chỉ đưa 1 vùng |
| Arena bump | `mcr_mem_alloc` | cấp phát O(1), không metadata mỗi block |
| Pool bitmap cố định | `mcr_mem_pool_get/put` | tái dùng buffer, không cấp lại |
| Reset một lần khi đóng app | `mcr_mem_arena_reset` | giải phóng O(1), không duyệt danh sách |
| Zero-copy ảnh VXP | `mcr_fs_source_from_memory` | MCR đọc thẳng buffer của người gọi, không copy |
| Không nạp cả file vào RAM | `mcr_res_read`, `mcr_res_chunk` | đọc theo nhu cầu, chunk 512/1024/4096 B |
| Cache 1 mục | `mcr_res` | profile 48MB tắt cache; 64MB bật 1 mục |
| Giới hạn pixel layer | `gfx_pixel_budget` | 76.800 px (48MB) = đúng 1 màn hình 240×320 |
| Giới hạn RAM mỗi app | `app_ram_cap` | 1 MiB (48MB) / 2 MiB (64MB), vượt → NO_MEM |
| Low memory flag | `mcr_mem_low` | app/UI biết để giảm tải trước khi hết |

## 3. CPU

| Kỹ thuật | Ở đâu | Độ phức tạp |
|----------|-------|-------------|
| Không vòng lặp nền | không có thread/task nào trong MCR | — |
| Event-driven: `mcr_input_poll` chỉ đọc khi HAL có phím | `mcr_input_poll` | O(số phím trong hàng đợi) |
| Timer so sánh tràn-số học một lần | `mcr_time_tick` | O(số timer) ≤ 8 |
| Parse 1 lần, nhớ trong slot | `mcr_app_open` | O(số section) khi mở, O(1) sau đó |
| Tìm resource: quét tuyến tính có biên | `mcr_meta_find` | O(256) xấu nhất, thực tế vài mục |
| Dirty rect gộp thay vì vẽ lại cả màn | `mcr_gfx_flush` | O(diện tích layer), không O(màn hình) |
| Không chuyển đổi màu | `mos_fb` đã là RGB565 | 0 phép biến đổi mỗi pixel |
| Không floating point | toàn bộ dùng `u32`/`int` | không gọi `__aeabi_f*` |
| Không copy khi flush khác vị trí | blit trực tiếp vào `fb->pixels` | 1 lần ghi/pixel |

## 4. Những gì **không** tối ưu (và vì sao)

- **Double buffering**: chỉ bật ở profile 64MB, và hiện chưa dùng để vẽ, vì 150 KB
  thêm cho một màn hình là 0,23 % RAM nhưng lợi ích chưa đo được trên máy thật.
- **Interpreter/bytecode**: không có backend nên không bàn tối ưu.
- **Cache nhiều mục**: 1 mục là đủ cho mẫu đọc resource tuần tự; nhiều mục cần thêm
  bảng và thời gian tra cứu, chưa có số đo để biện minh.
- **Nén tài nguyên**: chưa có bằng chứng định dạng nén trong VXP, nên chưa làm.

## 5. Việc tối ưu tiếp theo (có lý do, chưa làm)

1. Bỏ `mcr_diag.c` khỏi bản thiết bị → −20 KiB flash (đo được, chỉ là bước build).
2. `MCR_MAX_APPS` 4 → 1: `sizeof(mcr_runtime)` giảm từ 43.000 B còn ~11.900 B
   (mỗi slot 10.440 B, phần lớn là `mcr_meta` 10.324 B). Máy chỉ chạy 1 app/lần.
3. Nếu mở nhiều app: đổi `mcr_meta.res[256]` sang mảng nhỏ hơn (mẫu thực tế < 40 mục).
