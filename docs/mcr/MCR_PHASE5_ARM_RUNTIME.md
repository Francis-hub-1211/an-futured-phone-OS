# MCR Phase 5 — ARM runtime in the OS

Ngày: 2026-12-12. Máy chạy: Windows, `mosemu.exe` (32-bit) trong `build/`.
File thử: `Tank City 240x320.vxp` (không sửa file game).

## 1. Việc đã làm

| Việc | File | Nhãn bằng chứng |
|---|---|---|
| Trình thông dịch ARM (data processing, LDR/STR, LDRH/STRH, LDM/STM, B/BL, BX, BLX, MUL/MLA, SWP, SVC) | `src/mcr/exec/mcr_arm.c`, `src/include/mcr_arm.h` | CONFIRMED (16 test + chạy thật) |
| Ghép container → vùng nhớ guest, xử lý SVC `0x700001` / `0x800000\|idx` | `src/mcr/exec/mcr_mre.c`, `src/include/mcr_mre.h` | CONFIRMED (2 import được gọi) |
| Cờ `--vxp <file>` + `--vxp-insns N` trong emulator | `src/platform/win32/win32_main.c` | CONFIRMED (chạy được) |

Bố cục vùng nhớ lấy từ `tools/mcr_host/mcr_host.py`:

| Vùng | Địa chỉ |
|---|---|
| image (ro+rw+zi) | `0x00100000` |
| stub SVC + bảng import | `0x00200000` |
| idle (`b .`) | `0x002F0000` |
| data / con trỏ `sl` | `0x02000000` |
| stack | `0x02100000` |
| heap | `0x04000000` |

## 2. Lỗi giải mã đã sửa

Ba lỗi này làm lệnh đi sai nhánh; mỗi lỗi có test riêng.

1. **Thiếu BLX thanh ghi** (`0xE12FFF3x`). Startup gọi `blx r1` để vào stub tìm symbol, nên
   trước khi sửa, PC chạy tiếp tuần tự vào vùng dữ liệu. Nay `blx` đặt `lr = pc+4` rồi nhảy.
2. **Chọn nhóm lệnh theo bit 27-25** (sai). Phải theo bit 27-26; nếu không, `strb r2,[sl,r1]`
   (`0xE7CA2001`) bị hiểu thành nhóm halfword.
3. **Nhóm halfword nhận cả lệnh dịch bit** (`insn & 0x60 == 0x20`). Vì vậy
   `sub r0, r0, r0, lsr #2` (`0xE0400120`) bị chạy như `strh` và ghi vào địa chỉ 5.

## 3. Kết quả chạy thật (CONFIRMED)

```
$ ./build/mosemu.exe --vxp "D:/Downloads/Tank City 240x320.vxp" --vxp-insns 3000000
mre: qvm.tank.qv by GMobi, 55 resource(s), ro 231244 rw 76 zi 5360
mre: stop pc=0x00000000 opcode=0xe8bd81f0 svc=0x00000000 at 0x00000000
mre: app entry point returned after 4211 instructions, 2 api call(s), 2 import(s), 0 pixel(s)
mre:   vm_get_time                        1
mre:   vm_app_log                         1
```

Đọc được chuỗi app ghi qua `vm_app_log` (chụp stack của guest):

```
vm_main\r\n
0-00-00 00:00:00\t5\tqvm.tank.qv.c:20\t
```

Nghĩa là: container giải nén đúng, start-up của ADS chạy, app gọi 2 hàm MRE, ghi log,
rồi `vm_main` trả về. Không có pixel nào được vẽ.

## 4. Vì sao dừng ở đây

| Việc | Trạng thái |
|---|---|
| `vm_get_time` trả 0 | INFERRED: app in ra mốc `0-00-00 00:00:00` nên giá trị trả về là 0 |
| Vì sao `vm_main` trả ngay | UNKNOWN: cần chữ ký và ngữ nghĩa của các hàm `vm_*` còn lại |
| 53 hàm `vm_*` khác | UNKNOWN: không có header MRE 3.0, không được đoán |

So sánh với harness Python (`tools/mcr_host`, Unicorn): harness chạy 171009 lệnh, 21 API.
Hai bên lệch nhau từ lệnh 1762 vì harness đổ stack bằng `0xAB` còn OS đổ 0; app đọc biến
chưa khởi tạo. Đây là khác biệt đầu vào, không phải lỗi thông dịch — 1761 lệnh đầu khớp
từng địa chỉ và từng mã lệnh.

## 5. Việc còn lại

1. Xác định vì sao `vm_main` trả về sớm (cần log thêm tham số các hàm `vm_*`).
2. Bổ sung chữ ký `vm_*` có bằng chứng; hiện chỉ 10 hàm có phỏng đoán.
3. Thêm Thumb nếu app thật dùng (hiện mọi điểm vào đều ở ARM state).
