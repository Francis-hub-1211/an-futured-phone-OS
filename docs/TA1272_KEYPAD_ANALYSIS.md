# TA-1272 — PHÂN TÍCH KEYPAD

Tài liệu nghiên cứu. Chỉ phân tích tĩnh. Không flash, không chạy mã, không sửa source MasstelOS.
Offset là **offset tương đối trong phân vùng**.

Quy ước: **A — đã xác minh**, **B — có căn cứ mạnh**, **C — chưa xác minh**.

---

## 1. Kết luận ngắn

| Câu hỏi | Trả lời | Mức |
|---|---|---|
| Firmware có dịch vụ bàn phím? | **Có.** `keypad.c` trong `KernelImg`, dịch vụ tên `KPD_SVR` | A |
| Sự kiện phím có phân biệt nhấn/nhả? | **Có.** `key press`, `key release`, `Virtual Key … is DOWN/UP` | A |
| Có phân biệt phím vật lý và phím logic? | **Có.** Chuỗi dùng đúng cụm `Virtual Key` | A |
| Có đường quét GPIO / ngắt ngoài? | **Có module**: `gpio_phy.c`, `gpio_prod.c`, `gpio_ext_drv.c`, `eic_phy.c`, `eica_phy.c` | B |
| Có bảng ánh xạ phím đọc được? | **Chưa.** Không có mảng tên phím; mã phím là số | C |
| Hàng/cột matrix, số chân, debounce? | **Chưa xác định** | C |

---

## 2. Bằng chứng trong `KernelImg` (A)

`KernelImg` size `0xC3F684`, không có ELF/symbol. Chuỗi quanh `keypad.c` (`+0x2BAEFC`):

| Offset | Chuỗi |
|---|---|
| `+0x2BAEFC` | `keypad.c` |
| `+0x2BAF08` | `SCI_NULL != key_sig_ptr` |
| `+0x2BAF2C` | `KPD_SVR: Invalid Key: 0x%x` |
| `+0x2BAF48` | `KPD_SVR: Virtual Key: 0x%x is DOWN` |
| `+0x2BAF70` | `KPD_SVR: Virtual Key: 0x%x is UP` |
| `+0x2BAF94` | `key press` |
| `+0x2BAFA0` | `key release` |

Đọc được từ chuỗi:

1. Có **dịch vụ bàn phím** (`KPD_SVR`) tách khỏi driver phần cứng, giao tiếp bằng signal
   (`key_sig_ptr`).
2. Mã phím là **số** (`0x%x`) và có kiểm tra hợp lệ (`Invalid Key`) — nghĩa là có bảng ánh xạ
   từ mã phần cứng sang mã logic ở đâu đó, nhưng **nội dung bảng không nằm trong chuỗi**.
3. Có hai lớp: phần cứng báo **DOWN/UP**, lớp trên phát `key press`/`key release` dạng sự kiện
   có thời lượng. Đây là mô hình chuẩn để tách "phím vật lý" khỏi "phím logic".

## 3. Đường phần cứng: GPIO và EIC (B)

| File nguồn | Offset trong `KernelImg` | Vai trò |
|---|---|---|
| `gpio_phy.c` | `+0x102BD4` | truy cập thanh ghi GPIO |
| `gpio_prod.c` | `+0x130970` | cấu hình GPIO theo sản phẩm |
| `gpio_ext_drv.c` | `+0x101784` | driver GPIO mở rộng |
| `eic_phy.c` | `+0x2DCBD4` | ngắt ngoài (External Interrupt Controller) |
| `eica_phy.c` | `+0x1234D8` | EIC loại A (biến thể) |
| `keypad.c` | `+0x2BAEFC` | dịch vụ bàn phím |

Có đủ ba khả năng quét phím (GPIO matrix, GPIO mở rộng, ngắt ngoài). **Không xác định được**
bản dựng này dùng cách nào: cần địa chỉ thanh ghi và bảng cấu hình (C). Không được chọn một
trong ba theo cảm tính.

## 4. Autotest bàn phím trong `UserImg` (A)

Đây là bằng chứng rõ nhất rằng bàn phím **có thể đọc được từ phần mềm** mà không cần tháo máy.

`UserImg` size `0xBD1F44`. Vùng chuỗi autotest:

| Offset trong `UserImg` | Chuỗi |
|---|---|
| `+0x9DF1C0` | `AutoTest_key_code_count  keypadcode 1 = 0x%x` |
| `+0x9DF1F0` | `AutoTest_key_code_count  key_temp 1 = 0x%x` |
| `+0x9DF21C` | `AutoTest_key_code_count  keypadcode 2 = %d` |
| `+0x9DF24C` | `AutoTest_key_code_count down code[%d] = %d` |
| `+0x9DF278` | `AutoTest_key_code_count down status[%d] = %d` |
| `+0x9DF2A8` | `AutoTest_key_code_count up code[%d] = %d` |
| `+0x9DF2D4` | `AutoTest_key_code_count up status[%d] = %d` |
| `+0x9DF304` | `HandleKeypadAutotest:NQ2 KEYPAD_INIT` |
| `+0x9DF32C` | `HandleKeypadAutotest:NQ2 KEYPAD_ASK` |
| `+0x9DF354` | `HandleKeypadAutotest:NQ2 KEYPAD_DONE` |
| `+0x9DF3C4` | `Device Autotest: Register Cmd Routine` |

Suy ra (A): firmware có **giao thức autotest 3 bước** `KEYPAD_INIT` → `KEYPAD_ASK` → `KEYPAD_DONE`,
mỗi bước có log, và mỗi lần nhấn/nhả phím được ghi lại kèm **code** và **status**.

Giá trị thực tế của các bước này **chưa biết** (C): chưa có tài liệu giao thức, chưa chạy thử.
Không tự đặt tên lệnh hay mã phím.

## 5. Tài nguyên MMI

`MMIRes` có 9 chuỗi chứa `keypad` (nhãn/màn hình liên quan bàn phím). Đây là **tài nguyên hiển
thị**, không phải bảng ánh xạ phím. Không dùng chúng để suy ra keymap.

## 6. Những gì chưa có, và vì sao

| Dữ liệu cần | Trạng thái | Vì sao chưa có |
|---|---|---|
| Số hàng × số cột matrix | C | Không có chuỗi; cấu hình là số trong `.rodata`/NV, chưa quy được địa chỉ (xem `TA1272_LCD_GC9305_ANALYSIS.md` §6 về địa chỉ nạp) |
| Danh sách chân GPIO của hàng/cột | C | Tên chân là trường cấu hình đọc lúc chạy, không phải hằng số |
| Kênh EIC dùng cho phím | C | Như trên |
| Thời gian debounce | C | Là số trong mã, không phải chuỗi |
| Nội dung bảng ánh xạ (mã phần cứng → mã MMI) | C | Bảng số, không kèm tên; chưa disassemble được |
| Mã 12 phím cụ thể (1-9, *, 0, #, phím mềm, gọi, kết thúc) | C | Chưa có nguồn |

Ghi chú: số phím "12" và bố cục T9 là **thông tin thương mại** (sách hướng dẫn HMD), không phải
dữ liệu đọc từ PAC.

## 7. Đường lấy dữ liệu thật, an toàn

Thứ tự ưu tiên (không bước nào cần flash):

1. **Đọc qua autotest trên máy thật, qua USB.** Có sẵn driver USB Windows
   (`SPD_Driver_R4.20.4201.zip`, `VID_1782`, `sprdvcom.sys`) và firmware có sẵn lệnh autotest.
   Cách này cho **mã phím thật** khi nhấn từng phím — đúng dữ liệu cần cho keymap.
   Cần: cáp, máy TA-1272 thật, công cụ gửi lệnh diag. **Chưa làm** (cần người dùng đồng ý và
   thao tác trên máy).
2. **Bắt tín hiệu chân** bằng logic analyzer khi bấm phím. Cho số chân thật. Cần mở máy.
3. **Disassemble `keypad.c`** sau khi có địa chỉ nạp kernel (phương pháp ở tài liệu LCD §6.1).
   Cho bảng quét + debounce nhưng **không** cho mã phím logic một cách chắc chắn.

## 8. Ảnh hưởng tới MasstelOS

- Hôm nay `mos_platform.key_poll` là hook duy nhất UI dùng; trên ARM nó là stub
  (`src/platform/arm/arm_main.c`). Trạng thái đúng cho `MOS_DEV_KEYPAD`: `MOS_HW_DRIVER_MISSING`.
- Interface nên thiết kế theo đúng mô hình đọc được từ firmware: `down`/`up` + mã phím số +
  thời lượng. **Không** thiết kế theo "matrix 3×4" khi chưa có dữ liệu chân.
- Test trên PC: giữ bàn phím máy tính ánh xạ sang 12 mã logic như hiện tại; đó là mô phỏng,
  không phải bằng chứng phần cứng.
