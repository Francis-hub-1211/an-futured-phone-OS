# MCR — Trạng thái triển khai (2026-12-12)

Cập nhật sau đợt tách MRE Runtime thành 10 module (`src/mcr/runtime/`).
Số liệu dưới đây đo trên máy, không phải ước lượng, trừ chỗ ghi rõ.

## 1. Module

| Module | File | Trạng thái | Bằng chứng |
|---|---|---|---|
| Parser ELF-VXP | `parser/mcr_parser.c` | **IMPLEMENTED** | 505 check cũ + test mới |
| Validator | `parser/mcr_validate.c` | **IMPLEMENTED** | test |
| Inflate (zlib/DEFLATE) | `container/mcr_inflate.c` | **IMPLEMENTED** | 45 check; giải nén file thật, sha256 khớp |
| Container packed-VXP | `container/mcr_container.c` | **IMPLEMENTED** | parse file thật: 55 resource, 20 tag, info khớp 9/9 |
| Memory (arena+pool) | `memory/mcr_mem.c` | **IMPLEMENTED** | test |
| App lifecycle | `loader/mcr_app.c` | **IMPLEMENTED** | test |
| Graphics | `graphics/mcr_gfx.c` | **PARTIAL** | layer + flush; thiếu blt/font/ảnh |
| Input | `input/mcr_input.c` | **PARTIAL** | 1 keyboard handler |
| FS | `filesystem/mcr_fs.c` | **PARTIAL** | bảng handle; chưa đọc file thật |
| Resources | `resources/mcr_res.c` | **PARTIAL** | cache 1 mục; chưa giải mã ảnh |
| API | `api/mcr_api.c` | **PARTIAL** | 6/61 hàm |
| Backend | `backend/mcr_backend.c` | **BLOCKED** | `mre-elf-arm` trả UNSUPPORTED |
| Relocation loader | — | **NOT_IMPLEMENTED** | đặc tả PARTIAL |
| Executor ARM + Thumb | `exec/mcr_arm.c`, `exec/mcr_thumb.c` | **IMPLEMENTED** (ARMv5TE + Thumb ARMv5T; chưa Thumb-2) | UNIT TESTED: 16 + 12 + 6 test tay, 3 chương trình C biên dịch thật × 3 bộ input; xem `MCR_THUMB_INTERWORKING_REPORT.md` |
| MRE Runtime (10 module) | `runtime/mre_*.c` | **PARTIAL** | chạy thật 4211 lệnh; xem `MRE_RUNTIME_ARCHITECTURE.md` |
| API registry MRE | `runtime/mre_api.c` | **PARTIAL** | 23 dòng, 19 có thân hàm; xem `MRE_API_MATRIX.md` |
| Resource decoder (PNG) | — | **NOT_IMPLEMENTED** | — |

## 2. Test

| Bộ | Số check | Kết quả |
|---|---:|---|
| `build/mostest` (OS) | 576 | 0 failure |
| `build/mcrtest` (MCR) | 738 | 0 failure |
| `build/mcrpacktest` (inflate + container) | 45 | 0 failure |
| **Tổng** | **1.359** | **0 failure** |

`mcrpacktest` kiểm:
- 3 kiểu block DEFLATE (stored, fixed, dynamic) + measure mode + buffer hẹp + header
  sai + stream cụt + adler sai,
- parse container dựng sẵn: resource, tag, info, tên app, giải nén RO/RW, chặn buffer
  hẹp, chặn input quá ngắn, ELF không bị coi là container.

## 3. Chạy trên file thật

`build/mcrprobe "D:/Downloads/Tank City 240x320.vxp" --dump-ro build/tank_ro.bin`:

```
container       : OK, packed-vxp (zipped ADS)
ro              : 95.834 -> 231.244 byte, sha256 444f318c…936b37
rw              : 43 -> 76 byte
zi              : 5.360
resources       : 55, size 261.719
tags            : 20, chữ ký có mặt
name/developer  : qvm.tank.qv / GMobi, RAM 800 KB, filetype 5, zipped 1
kết quả         : file hiểu đúng; chưa chạy được code
```

## 4. Chi phí đo được

| Khoản | Số | Cách đo |
|---|---:|---|
| Flash cho inflate + container | **7.423 B** (text 7.168, rodata 255) | `tools/mcr_size.py`, `-mcpu=cortex_a7 -O2` |
| RAM tĩnh | **0 B** | `.data + .bss` = 0 |
| `sizeof(mcr_container)` | 3.624 B | khi caller giữ một bản |
| Tốc độ inflate (host) | 40–57 MB/s ra | 20 lần giải nén 231.244 B, `clock()` |
| Parse container (host) | < 0,5 ms/20 lần | dưới độ phân giải `clock()` |
| Tốc độ trên A7 | **chưa đo** | — |

Toàn bộ MCR (16 object ARM): **44.327 B flash, 12 B static RAM** (text 43.044 +
rodata 1.283). Trước đợt này là 36.340 B; tăng 7.987 B, trong đó 7.423 B là inflate +
container và phần còn lại là 47 tên API thêm vào bảng.

## 5. Đã tối ưu

- Không malloc: output buffer do caller cấp; lịch sử LZ dùng chính buffer ra, không
  có cửa sổ 32 KiB riêng.
- Không cấp phát khi parse: mọi thứ là offset, `mcr_container` là struct thuần.
- Inflate có chế độ `measure` (không ghi) để đo kích thước mà không cần bộ đệm.
- Bảng Huffman nằm trên stack (~700 B) rồi biến mất; không có bảng toàn cục.
- Decoder dừng ngay khi output đầy (`MCR_ERR_LIMIT`), không ghi quá.

## 6. BLOCKED (có lý do cụ thể)

| Việc | Vì sao |
|---|---|
| Chạy hết code VXP | executor chạy được 4211 lệnh rồi app thoát; 55 hàm `vm_*` chưa có chữ ký |
| 55 hàm `vm_*` | không có header MRE 3.0; tên không phải chữ ký |
| Đọc VXP từ flash/thẻ | HAL `mos_plat` không có API đọc file |
| Âm thanh | không có driver audio |
| Đo RAM/CPU trên máy | không có máy hoặc datasheet |
| Xác minh chữ ký VXP | không có khóa công khai |

## 7. Bước tiếp theo rẻ nhất

1. Đọc `MREmu/MREngine/Bridge.cpp` để biết thanh ghi lúc vào app (r9, sp, alignment).
2. Giải mã 30 lệnh đầu bằng Capstone để chốt relocation.
3. Kiểm trong 231 KB có `SVC` thật hay không → quyết định native hay interpreter.
4. Xin header MRE SDK 3.0 để có chữ ký 59 hàm.
