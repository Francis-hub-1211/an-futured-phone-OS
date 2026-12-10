# MCR — Phân tích TinyMRESDK

Nguồn: `https://github.com/XimikBoda/TinyMRESDK`, nhánh `main`, cây tại
`aa53f475a1571de8290bd0cf5d6e41173659f67b`. Đã đọc **toàn bộ** `PackApp/main.cpp`
(13.351 byte) và `PackRes/main.cpp` (4.318 byte), cùng danh sách file của repo.
License: MIT theo README; file `LICENSE` 1.066 byte (mức B, chưa đọc toàn văn).

## 1. Cây file (thực tế)

```
CMakeLists.txt
PackApp/main.cpp            13.351 B   đóng gói .axf/.dll + .res -> .vxp
PackRes/main.cpp             4.318 B   đóng gói file -> .res
include/cmdparser.hpp       14.657 B
include/elfio/*             ~200 KB    thư viện ELFIO (đọc/ghi ELF)
dependencies/openssl-cmake  CMake cho OpenSSL (MD5 + RSA để ký)
LICENSE                     MIT
README.md                   540 B
```

Không có source runtime MRE, không có interpreter, không có tài liệu API. Repo này
**chỉ là công cụ đóng gói**. Điều đó quan trọng: nó không trả lời được câu "chạy
VXP thế nào".

## 2. PackApp làm gì (A — đọc từng dòng)

Đầu vào bắt buộc: `-a <axf|dll>`, `-r <res>`, `-o <out>`, `-tdn`, `-tn`.
Tuỳ chọn: `-crt` (chứng chỉ RSA), `-ti` (IMSI), `-tapi` (danh sách API),
`-ty` (vxp/vso/vsm/svxp), `-tc` (GCC/RVCT/ADS), `-tv`, `-tr` (RAM KB), `-tb`,
`-tai`, `-tci`.

Hai nhánh:

1. **`.axf`** (ELF): dùng ELFIO mở file, thêm section `.vm_res` chứa nguyên file
   `.res`, `reader.save()` ra bộ đệm, rồi `fix_res_offsets()` cộng vị trí section
   vào từng offset resource.
2. **`.dll`**: đọc file thô, nối chuỗi `".vm_res"`, nối `.res`, nối `u32` offset
   của `.vm_res`, rồi `fix_res_offsets()`.

Sau đó ghi tags theo thứ tự cố định, kết thúc bằng `id = 0`, rồi `add_end()`:

```
B4 56 44 45 31 30 01 00 00 00      ; 0xB4 + "VDE10" + version 1
<64 byte chữ ký>                   ; RSA PKCS#1 của MD5(MD5(ro)||MD5(tags)) nếu có cert
<u32 tags_pos>
<8 byte 0>
```

Chữ ký: nếu `appid != -1 && certid != 1` thì băm `MD5(bytes[0..tags_pos))` và
`MD5(bytes[tags_pos..end))`, ghép 32 byte, băm MD5 lần nữa lấy 16 byte, rồi
`RSA_private_encrypt(..., RSA_PKCS1_PADDING)` ra 64 byte. Đây là toàn bộ cơ chế ký
mà công cụ này biết.

Không có zlib, không có nén, không có đóng gói nhị phân. Vì vậy:

**Kết luận:** Tank City **không** do PackApp tạo ra. Nó dùng cùng *định dạng tag và
khối kết thúc* (khớp từng byte) nhưng thêm hai stream zlib và info 36 byte — tức một
packer khác, cùng họ định dạng.

## 3. PackRes làm gì (A)

Định dạng `.res` theo comment ngay trong source:

```
C-String "AppLogo.img" + u32 offset + u32 size
C-String name2        + u32 offset + u32 size
...
C-String "mre-2.0"    + u32 offset + u32 size
byte 0x00                       ; chuỗi rỗng kết thúc
u32 offset của "mre-2.0"        ; lặp lại
u32 số resource
resource 1
resource 2
...
```

Offset là **tuyệt đối trong file .res** (PackApp cộng thêm vị trí section). Tank City
dùng đúng khuôn này nhưng offset **tương đối so với đầu thư mục** (đo được: entry đầu
= 836, đúng bằng độ dài thư mục 827 + 1 + 8). Khác biệt này đã được xử lý trong
`mcr_container.c` bằng cách cộng `res_off`.

`PackRes` còn tạo `AppLogo.img` rỗng và `mre-2.0` rỗng (8 byte `FF FF FF FF 00 00 00
00`) khi được yêu cầu. Tank City có `_VREAppLogo30.img` (tên khác) và `mre-2.0`;
resource `mre-2.0` trong Tank City nằm ở entry cuối, đúng vị trí.

## 4. Cái gì dùng được cho MCR

| Thông tin | Dùng vào đâu |
|---|---|
| Bố cục tag `id,size,data` + id 0 kết thúc | `mcr_container_parse`: đã implement, test |
| Khối kết thúc 86 byte, `B4 "VDE10"` | tìm bằng quét ngược, đã implement |
| `tags_pos` tại offset +74 | đọc được, đã implement |
| 64 byte chữ ký sau marker | chỉ báo "có/không", **không** xác minh (không có khóa) |
| Bố cục `.res` | đã implement với base = đầu thư mục |
| Cách ký RSA+MD5 | ghi nhận, **không** implement (MCR không có RSA, không cần để chạy) |
| Danh sách API id 5000+i | chỉ là nhóm API, không phải prototype |

## 5. Cái gì **không** lấy

- Không chép ELFIO (thư viện C++ ~200 KB, không hợp freestanding).
- Không chép OpenSSL.
- Không chép code PackApp. MCR chỉ đọc định dạng; việc đóng gói không thuộc phạm vi.

## 6. Điều chưa xác minh

- File `LICENSE` có đúng MIT không (chưa đọc toàn văn) — mức B.
- Ý nghĩa tag 0x17 (`"content"` trong Tank City) và 0x06/0x07 (24 byte) — chưa có
  trong PackApp, chỉ đo được giá trị.
- Cách packer gốc tạo hai stream zlib và info 36 byte: không có source. MCR dựa vào
  MREmu để hiểu, không dựa vào TinyMRESDK.
