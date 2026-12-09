# MCR — Nghiên cứu nguồn (v0.1)

Mức tin cậy: **A** = đọc trực tiếp code/header trong repo hoặc file trong workspace,
**B** = đọc README/tài liệu công khai, **C** = suy luận (ghi rõ là suy luận).

## 1. Nguồn đã kiểm tra

| Nguồn | Mục đích | Ngôn ngữ | Đã lấy gì | Tin cậy |
|-------|----------|----------|-----------|---------|
| `gtrxAC/mre-makefile` | build system VXP thay SDK Windows | Make + Python + C header | Đường dẫn loader `/usr/lib/ld.so.1`, symbol `vm_entry`, tên section `.vm_res`, chữ ký 6 hàm `vm_*` trong `sdk/include/vmgraph.h`, `vmio.h` | A |
| `gtrxAC/peanut.vxp` | Game Boy emulator cho MRE | C | Danh sách máy chạy được (Nokia 215 bản 2G, MRE 2.5+); xác nhận VXP là ELF32 ARM | B |
| `gtrxAC/mtmine64` | Game MRE | C | Không lấy code; chỉ xác nhận mẫu VXP dùng chung bộ API đồ hoạ | B |
| `raspiduino/mre-sdk` | Archive SDK gốc | Tài liệu + release | Xác nhận SDK gốc đã bị gỡ khỏi web; repo không có mã nguồn runtime | B |
| `Xendale0/MediaTek-MRE` | Archive thông tin MRE/VRE | README | MRE là MAUI Runtime Environment; VRE (.axf) là tiền thân, **không tương thích ngược** với MRE | B |
| `RDZDX/*` (mẫu) | Ứng dụng MRE thực tế | C/C++ | Cách dùng `vm_graphic_*`, `vm_reg_keyboard_callback`, mã phím, quy ước file `E:\\...`; xác nhận 240×320 là độ phân giải phổ biến | B |
| `XimikBoda/MREmu`, `XimikBoda/CmakeMreTemplate`, `nectvety-software/VXPEngine` | Emulator/template | C/C++ | Chỉ đọc mô tả; **không** dùng code (xem `MCR_LICENSE_AUDIT.md`) | C |
| Tài liệu wiki (mobileuniverse, lpcwiki, gametechwiki) | Bối cảnh | — | MRE gắn với SoC MediaTek; wiki không có bảng section của VXP | C |
| Firmware TA-1272 (đã audit ở `docs/TA1272_*.md`) | Phần cứng đích | nhị phân | UMS9117, 240×320, GC9305, **không** thấy dấu vết MRE/MediaTek runtime | A |

## 2. Sự thật về định dạng VXP (đã kiểm chứng)

Lấy từ header + build script của `mre-makefile` và đối chiếu với file mẫu:

```
e_ident     7F 45 4C 46, class 1 (32-bit), data 1 (LSB), version 1
e_type      3 (ET_DYN)              <- shared object
e_machine   40 (EM_ARM)             <- có file ghi 0; không dùng làm điều kiện duy nhất
.interp     "/usr/lib/ld.so.1"      <- loader của MRE
.symtab     không bị strip
vm_entry    symbol export, loader lấy bằng vm_get_sym_entry_t
.vm_res     name\0 + u32 offset + u32 size, kết thúc bằng bản ghi "mre-2.0"
```

Hệ quả thiết kế (đã áp dụng trong code):

1. Nhận dạng VXP = **ELF32 + có section `.vm_res`**, không phải chỉ `e_machine`.
2. Bản ghi `mre-2.0` là **cờ kết thúc**, không phải tài nguyên (size = 0). Validator
   từ chối bản ghi size 0, nên parser đặt `has_end_marker = 1` và bỏ qua bản ghi đó.
3. `st_value` lẻ ⇒ entry là Thumb; chẵn ⇒ ARM. Ghi vào `meta.arch`.

## 3. Điểm khác biệt với MasstelOS (quan trọng)

| MRE trên máy MediaTek | MasstelOS trên TA-1272 |
|-----------------------|------------------------|
| Chạy trên SoC MediaTek, kernel MRE có sẵn | SoC **Unisoc UMS9117**, không có MRE kernel |
| VXP gọi thẳng dịch vụ hệ thống MediaTek | Không có dịch vụ đó; MCR phải cung cấp lại API |
| Framebuffer do MRE quản lý | Framebuffer do `mos_fb` quản lý (RGB565) |
| Bàn phím qua MRE input | Bàn phím qua `mos_plat->key_poll` (`MOS_KEY_*`) |
| RAM theo máy (thường ≥ 32 MB cho app) | 64 MB tổng, MCR chỉ được một phần |

Vì vậy: **file VXP đọc được, nhưng mã bên trong không chạy được trên TA-1272** nếu
không có interpreter ARM + lớp giả lập lời gọi MRE. Đây là lý do `mre-elf-arm`
ở trạng thái BLOCKED chứ không phải "đang phát triển".

## 4. Nguồn chưa truy cập được

- SDK gốc của MediaTek: website đã bị gỡ (xác nhận qua README `raspiduino/mre-sdk`).
- `.lib`/`.dll` của MRE runtime trong máy: chỉ có trong firmware máy MediaTek, không có
  trong PAC của TA-1272.
- Bảng section đầy đủ của `vm_*.h` (toàn bộ API): chỉ có một phần header trong
  `mre-makefile`; các hàm như `vm_load_resource`, `vm_audio_play_bytes`,
  `vm_midi_play_by_bytes` **không tìm thấy header** ⇒ ghi `UNKNOWN_SIGNATURE`.

## 5. Kết luận dùng/không dùng

- **Dùng**: kiến thức định dạng file, chữ ký 6 hàm `vm_*`, mã phím số.
- **Tham khảo**: cách tổ chức app mẫu, quy ước đường dẫn `E:\`.
- **Không dùng**: mã nguồn của MREmu/VXPEngine (license chưa rõ ràng, và mục tiêu của
  chúng là chạy VXP trên host, khác MCR chạy trong firmware).
- **Không dùng**: bất kỳ binary nào tải từ archive (không rõ nguồn gốc, không chạy).
