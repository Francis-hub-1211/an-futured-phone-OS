# MCR — Định dạng container của `Tank City 240x320.vxp`

Mức tin cậy: **A** cho mọi offset dưới đây (đo trực tiếp, đã kiểm bằng decoder C của
MCR: giải nén ra 231.244 byte, sha256 khớp bản Python). File gốc **không** bị sửa,
**không** chép vào repo.

```
Tên      D:\Downloads\Tank City 240x320.vxp
Kích     358.250 byte (0x5776A)
SHA-256  d0f3f6cc9338e0a3a9627fa0873d103121b5277eedef6cee4dd1039bb0c5ac2b
MD5      9484a60ad418bba2ead6005180fee427
```

## 1. Bản đồ tổng

```
0x00000 .. 0x1765A   zlib #1  in 95.834  -> out 231.244   read-only image (code+rodata)
0x1765A .. 0x17685   zlib #2  in     43  -> out      76   read-write image
0x17685 .. 0x179C0   resource directory (55 entry)
0x179C0              chuỗi rỗng kết thúc thư mục
0x179C1 .. 0x179C8   u32 0, u32 0
0x179C9 .. 0x574DC   dữ liệu resource (PNG, map, wav)  261.719 byte
0x574DC .. 0x574DF   4 byte 0 (căn chỉnh)
0x574DC+4 .. 0x57500 info 36 byte (9 x u32)
0x57500              u32 = 36 (kích thước struct, kiểm tra bắt buộc)
0x57504 .. 0x57713   tags (20 mục, kết thúc bằng id 0)
0x57714 .. 0x57769   khối kết thúc 86 byte: B4 "VDE10" 01 00 00 00,
                     64 byte chữ ký, u32 tags_pos = 0x57504, 8 byte 0
```

Tổng khớp: 0x57769 + 1 = 0x5776A = 358.250. Không có byte lạ.

## 2. Hai stream zlib (A)

| | #1 | #2 |
|---|---:|---:|
| offset bắt đầu | 0 | 95.834 (0x1765A) |
| byte nén | 95.834 | 43 |
| byte giải nén | 231.244 | 76 |
| header | `78 DA` (mức nén cao nhất) | `78 DA` |
| adler32 | hợp lệ (MCR kiểm) | hợp lệ |
| nội dung | code + rodata ARM32 | dữ liệu khởi tạo 76 byte |

Kiểm độc lập: Python `zlib.decompress` và `mcr_inflate_zlib` cho cùng kết quả, cùng
sha256 `444f318c3ac9bbd7c7118dbb3af7d1a8a2ad4d3083c28336bc38514f57936b37`.

Stream #2 (76 byte) đọc theo u32: `0, 53, 0xFFFFFFFF, 0 (x5), 0xFFFFFFFF (x3), 1,
0xFFFFFFFF, 0xFFFFFFFE, 0xFFFFFFFD, 0xFFFFFFFC, 0xFFFFFFFB`. Trông như bảng hằng số
nhỏ; **chưa** biết app dùng làm gì.

## 3. Thư mục resource (A)

Bản ghi: `tên (NUL kết thúc) + u32 offset + u32 size`. Offset **tương đối** so với
đầu thư mục (`0x17685`). Entry đầu = 836 (0x344) → file offset `0x17685 + 0x344 =
0x179C9`, đúng chỗ bắt đầu dữ liệu; 4 byte đầu là `89 50 4E 47` (PNG).

- 55 entry: `1.dat` … `54.dat` và `_VREAppLogo30.img`.
- Tổng dữ liệu: 261.719 byte = `res_size` trong info.
- Các entry liền nhau, không có khoảng trống.
- `mre-2.0` **không** có trong thư mục này (khác với `.res` của TinyMRESDK). Thay vào
  đó, sau chuỗi rỗng là 8 byte 0.

Kích thước lớn nhất: `6.dat` = 50.946 byte (khả năng là ảnh 320x480 hoặc map).
Số resource: 55 < `MCR_PK_MAX_RES` (64) nên MCR giữ đủ.

## 4. Info 36 byte (A) — khớp `compress_ads_elf_info` của MREmu

| Offset | Trường | Giá trị |
|---|---|---|
| 0x574DC | ro_offset | 0 |
| 0x574E0 | ro_size | 95.834 |
| 0x574E4 | org_ro_size | 231.244 |
| 0x574E8 | rw_offset | 95.834 |
| 0x574EC | rw_size | 43 |
| 0x574F0 | org_rw_size | 76 |
| 0x574F4 | zi_size | 5.360 |
| 0x574F8 | res_offset | 95.877 |
| 0x574FC | res_size | 261.719 |
| 0x57500 | sizeof(info) | 36 |

`zi_size` 5.360 byte là vùng BSS phải zero trước khi chạy.

## 5. Tags (A)

Bản ghi `u32 id, u32 size, bytes`, kết thúc id 0. 20 mục:

| id | size | giá trị | nghĩa (theo PackApp) |
|---:|---:|---|---|
| 0x01 | 5 | `GMobi` | nhà phát triển |
| 0x02 | 4 | -1 | app id (cá nhân/IMSI) |
| 0x03 | 4 | 1 | cert id |
| 0x04 | 11 | `qvm.tank.qv` | tên app |
| 0x05 | 4 | 0x00040100 | phiên bản 4.1.0 |
| 0x06, 0x07 | 24 | 0x7DC, 9/11, 0x13 | chưa rõ (không có trong PackApp) |
| 0x0F | 4 | 800 | RAM yêu cầu (KB) |
| 0x10 | 4 | 0x00F00140 | độ phân giải |
| 0x11 | 4 | 0x00020100 | phiên bản MRE engine |
| 0x12 | 10 | `1234567890` | IMSI giả/placeholder |
| 0x13 | 176 | 22 cặp (5000+i, 1) | nhóm API cần |
| 0x17 | 7 | `content` | chưa rõ |
| 0x18 | 4 | 0 | chạy nền = không |
| 0x19 | 55 | tên 3 ngôn ngữ | tên hiển thị |
| 0x1C | 4 | 0 | không xoay |
| 0x21 | 4 | **5** | `svxp (ADS)` theo bảng PackApp |
| 0x22 | 4 | **1** | is_zipped = có |
| 0x25 | 4 | 0 | |

Hai tag cuối là bằng chứng quyết định: packer **tự khai** file là "zipped ADS".

## 6. Khối kết thúc (A)

```
B4 56 44 45 31 30 01 00 00 00   ; 0xB4 "VDE10" version 1
07 1E 57 AD 67 35 EE 79 ...     ; 64 byte chữ ký (có byte khác 0)
04 75 05 00                     ; tags_pos = 0x57504
00 00 00 00 00 00 00 00         ; 8 byte 0
```

Bố cục trùng từng byte với `add_end()` của TinyMRESDK. Chữ ký **có mặt** nhưng MCR
**không xác minh** (không có khóa công khai, và Tank City là app bên thứ ba).

## 7. MCR đọc file này thế nào

`mcr_container_parse` (đã implement, test):

1. Nhận dạng `78 01/5E/9C/DA` và `(CMF<<8+FLG) % 31 == 0`.
2. Quét ngược tìm `B4 "VDE10"`, đọc `tags_pos` ở +74.
3. Đọc `u32` ngay trước tags; phải bằng 36; đọc info.
4. Kiểm mọi offset/kích thước nằm trong file; kích thước giải nén ≤ 8 MiB.
5. Đọc tags, đọc thư mục resource, giải mã các tag MCR dùng.
6. `mcr_container_read_ro/read_rw` giải nén từng khối vào bộ đệm của người gọi.

Kết quả thật trên file này (in từ `build/mcrprobe`):

```
parsed : OK, packed-vxp (zipped ADS)
ro     : off=0x0 size=95834 -> 231244 bytes
rw     : off=0x1765a size=43 -> 76 bytes
zi     : 5360
res    : off=0x17685 size=261719 count=55
tags   : off=0x57504 count=20, signature=present
name   : qvm.tank.qv   developer: GMobi   RAM: 800 KB
dump   : 231244 bytes, sha256 khớp bản Python
```

## 8. Chưa xác minh

- Ý nghĩa tag 0x06, 0x07, 0x17.
- Chữ ký có hợp lệ với khóa của GMobi hay không (không có khóa).
- 76 byte của stream #2 dùng làm gì.
- Tên logic `1.dat` ↔ `/1.map` trong code: chưa đối chiếu từng cái.
