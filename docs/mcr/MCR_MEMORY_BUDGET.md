# MCR — Ngân sách bộ nhớ

Mức tin cậy: **A** cho kích thước struct/chính sách (đo bằng `sizeof` và hằng số trong
code), **C** cho tổng RAM của máy và phần dành cho kernel/HAL (chưa có datasheet).

## 1. Nguyên tắc

MCR **không** lấy 48 MB hay 64 MB. Máy cần RAM cho kernel, HAL, driver, framebuffer,
ứng dụng hệ thống. MCR chỉ nhận **một khối backing** do `arm_main`/board cấp, và khối
đó chứa cả arena và pool:

```
backing = arena_bytes + pool_slots * pool_slot_bytes
```

`mcr_mem_init` từ chối (NO_MEM) nếu khối nhỏ hơn con số này — không tự mở rộng.

## 2. Ba profile (số thật từ `mcr_profile_get`)

| | 48MB | 64MB | HOST |
|---|---:|---:|---:|
| arena | 524.288 B (512 KiB) | 1.048.576 B (1 MiB) | 4.194.304 B (4 MiB) |
| pool slot | 16.384 B | 24.576 B | 65.536 B |
| số slot | 24 | 32 | 48 |
| pool tổng | 393.216 B | 786.432 B | 3.145.728 B |
| **backing cần** | **917.504 B (896 KiB)** | **1.835.008 B (1,75 MiB)** | **7.340.032 B (7 MiB)** |
| layer tối đa | 2 | 3 | 4 |
| ngân sách pixel | 76.800 px (= 153.600 B) | 153.600 px (= 307.200 B) | 230.400 px |
| chunk resource | 512 B | 1.024 B | 4.096 B |
| RAM/app | 1 MiB | 2 MiB | 8 MiB |
| double buffer | tắt | bật | bật |
| cache resource | tắt | 1 mục | 1 mục |
| log | 1 (lỗi) | 2 (info) | 3 (debug) |

Ngân sách pixel 48MB đúng bằng **một màn hình** 240×320: app chỉ có một layer toàn màn
hình, hoặc nhiều layer nhỏ tổng ≤ 76.800 px.

## 3. RAM tĩnh của MCR (đo bằng `sizeof`)

| Struct | Bytes | Ghi chú |
|--------|------:|---------|
| `mcr_runtime` | 43.000 | 4 slot × 10.440 + bridges + con trỏ |
| `mcr_app_slot` | 10.440 | phần lớn là `mcr_meta` (10.324) |
| `mcr_meta` | 10.324 | 256 mục resource × ~40 B |
| `mcr_mem` | 112 | arena + pool bitmap |
| `mcr_gfx` | 224 | 4 layer descriptor |
| `mcr_res` | 120 | 1 cache + chunk |
| `mcr_fs` | 136 | 4 handle |
| `mcr_api` | 32 | con trỏ + đếm |
| `mcr_diag_snapshot` | 184 | chỉ khi gọi chẩn đoán |
| `.bss` của code MCR | 12 | gần như không có biến toàn cục |

Tổng RAM tĩnh khi dùng MCR (một `mcr_runtime` + backing):

- profile 48MB: 43.000 + 917.504 ≈ **938 KiB**
- profile 64MB: 43.000 + 1.835.008 ≈ **1,79 MiB**

So với 64 MB: 1,79 MiB ≈ **2,8 %**. So với 48 MB: 938 KiB ≈ **1,9 %**.
Đây là mức trần MCR đặt ra cho chính nó; phần còn lại phải đủ cho hệ điều hành.

## 4. Phần RAM khác phải trừ (chưa đo được trên máy)

| Thành phần | Ước lượng | Tin cậy |
|------------|-----------|---------|
| Framebuffer 240×320 RGB565 | 150.000 B (146 KiB) | A (toán học) |
| Kernel + HAL + driver UMS9117 | chưa biết | C |
| Ứng dụng hệ thống (launcher, settings, shell) | chưa biết | C |
| J2ME VM (nếu bật) | chưa biết | C |
| Đệm UART/log | vài KiB | C |

Vì chưa có datasheet/đo thật, tài liệu này **không** đưa ra con số "RAM còn trống".
Muốn biết, phải chạy `mcr_diag_report` trên máy và đọc `mem.*` qua UART.

## 5. Khi thiếu RAM

1. `mcr_mem_alloc` trả `NULL` và tăng `stats.failures` — không abort, không panic.
2. `mcr_mem_low()` bật khi vùng dùng vượt 85 % arena.
3. `mcr_gfx_create_layer` từ chối layer vượt `gfx_pixel_budget` → `-MCR_ERR_NO_MEM`.
4. `mcr_app_open` từ chối slot thứ 5 → `-MCR_ERR_LIMIT`.
5. App lỗi chỉ chuyển slot sang `FAILED`; runtime và OS vẫn sống (có test).

## 6. Ghi chú cho người dùng 48MB

Profile 48MB tắt cache và double buffer, chunk 512 B. Đổi lại: mở app chậm hơn một chút
khi đọc nhiều resource, nhưng RAM đỉnh thấp hơn ~918 KiB so với 64MB.
