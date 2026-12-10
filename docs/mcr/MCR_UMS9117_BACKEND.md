# MCR — Backend UMS9117 (trạng thái: BLOCKED)

Tài liệu này tách hai câu hỏi dễ bị gộp: **máy chạy được code ARM32 không** và
**MCR có chạy được VXP không**. Câu đầu: có. Câu sau: chưa.

## 1. Máy (mức B, từ tài liệu công khai + mã build của repo)

| Thuộc tính | Giá trị | Nguồn |
|---|---|---|
| SoC | Unisoc UMS9117 | nhãn PAC `UMS9117` |
| CPU | Cortex-A7, ARMv7-A | `build.sh` dùng `-mcpu=cortex_a7` |
| Endianness | little | ARMv7-A cấu hình LE |
| Chế độ lệnh | ARM và Thumb-2 | ARMv7-A |
| FPU | VFPv4 (có) | kiến trúc A7 |
| RAM | 64 MB theo nhãn firmware | `64MB` trong tên PAC |
| Màn hình | 240x320 | PAC `240X320BAR` |

Chưa có datasheet: tốc độ xung, lượng DRAM còn trống sau bootloader, map ngoại vi.
Những chỗ đó **không** được dùng để thiết kế backend.

## 2. Code của game (mức A)

| Thuộc tính | Giá trị |
|---|---|
| ISA | ARM32, ARM state (không Thumb) |
| ABI | RVCT/ADS PIC; thanh ghi `r9` là static base, `r11 = r8 - 1` |
| Định dạng | khối phẳng, không ELF, không section |
| Relocation | tự sửa khi khởi động (xem `MCR_RELOCATION_SPEC.md`) |
| API | 59 tên `vm_*`, lấy qua `vm_get_sym_entry` |

ARMv7-A chạy được ARMv5/ARMv6 ARM-state code — đây là điểm **tương thích cao**, và
`-mcpu=cortex_a7 -marm` chỉ ảnh hưởng code MCR tự sinh, không ảnh hưởng code của app.
Chưa kiểm bằng cách chạy thật.

## 3. Ba việc backend phải làm

```
1. nạp    : inflate RO -> base+0, inflate RW -> base+ro_out, zero BSS
2. nối    : cung cấp vm_get_sym_entry(name) trả con trỏ tới 59 hàm MCR
3. chạy   : nhảy vào base, cấp stack, nhận sự kiện, gọi vm_* đúng lúc
```

Bước 1 và 2 MCR đã có nguyên liệu:

- `mcr_container_read_ro/read_rw`: xong (test + chạy trên file thật).
- `mcr_api`: 6 hàm thật, 55 hàm còn lại chưa. **Thiếu một hàm là app dừng.**

Bước 3 **chưa có gì**. Hai lựa chọn:

### 3a. Native (chạy trực tiếp)

Ưu: nhanh, không tốn RAM cho interpreter.
Nhược: phải có relocation đúng (chưa hiểu hết), phải ánh xạ `vm_*` đúng ABI, và app
có thể gọi `SVC` — trên máy thật SVC vào kernel Mocor, không vào MCR. Nếu app dùng
SVC, native là bất khả thi mà không có kernel riêng.

### 3b. Interpreter

Ưu: kiểm soát được mọi lệnh, chặn SVC, đếm lệnh.
Nhược: ARM32 + Thumb-2 đầy đủ là hàng nghìn dòng; chậm 10–50×; Tank City 231 KB code
sẽ cần thêm 150–250 KB RAM cho bảng decode. Với 64 MB thì RAM không phải vấn đề, CPU
thì có.

Chưa chọn. Quyết định cần dữ liệu: có `SVC` trong code hay không. Đếm bitmask thô
không đủ tin cậy (dữ liệu trùng mẫu) — phải giải mã lệnh thật.

## 4. Ranh giới phần cứng

Backend **không** được chứa địa chỉ thanh ghi. Mọi hiệu ứng phần cứng đi qua
`mos_plat` (framebuffer, keypad, millis). Thiếu hook thì hàm MRE trả lỗi, app không
được làm hỏng OS.

## 5. Ngân sách RAM/CPU (ước tính, chưa đo trên máy)

| Khoản | Byte |
|---|---:|
| RO + RW + ZI của game | 236.680 |
| Stack cho app | 3.072 (theo MREmu) |
| Heap app (arena) | 1 MiB profile 64MB |
| MCR backing | 1.835.008 (profile 64MB) |
| **Tổng** | **~3,1 MB** |

Host benchmark cho phần MCR đã có: inflate 231 KB mất 0,08 s cho 20 lần (≈56 MB/s ra)
trên CPU desktop. Trên A7 chưa đo; **không** suy ra số cho máy.

## 6. Trạng thái

| Hạng mục | Trạng thái |
|---|---|
| Nhận dạng container | **IMPLEMENTED** |
| Giải nén RO/RW | **IMPLEMENTED** (test + file thật) |
| Đọc resource | **IMPLEMENTED** (chỉ số, chưa giải mã ảnh) |
| Relocation | **PARTIAL** (đo được, chưa hiểu hết) |
| Executor ARM | **NOT_IMPLEMENTED** |
| 59 hàm `vm_*` | 6/59 |
| Chạy Tank City | **BLOCKED** |

Điều kiện để mở BLOCKED: hiểu relocation + có header để viết đủ 59 hàm + chọn
native/interpreter dựa trên việc có `SVC` hay không.
