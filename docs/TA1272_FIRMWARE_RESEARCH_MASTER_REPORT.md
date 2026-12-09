# TA-1272 — BÁO CÁO TỔNG: FIRMWARE NOKIA 215 4G VÀ LỘ TRÌNH KHAI THÁC DRIVER CHO MASSTELOS

Tài liệu nghiên cứu. **Không sửa source MasstelOS. Không flash. Không ghi phân vùng. Không sửa
bootloader/partition table. Không chạy binary lạ. Không đoán địa chỉ thanh ghi, chân GPIO hay
tham số SPI.**

Bốn tài liệu chi tiết đi kèm:

| Tài liệu | Nội dung |
|---|---|
| `docs/TA1272_PAC_PARTITION_ANALYSIS.md` | cấu trúc container, 29 bản ghi, 16 ảnh, định dạng, vai trò |
| `docs/TA1272_LCD_GC9305_ANALYSIS.md` | LCD, GC9305, SPI, vì sao chưa có init table |
| `docs/TA1272_KEYPAD_ANALYSIS.md` | dịch vụ bàn phím, autotest, phần còn thiếu |
| `docs/TA1272_PERIPHERAL_ANALYSIS.md` | đèn nền, RTC, pin, audio, lưu trữ, timer, UART, BT |

Quy ước: **A — đã xác minh** (dữ liệu trực tiếp trong PAC), **B — có căn cứ mạnh**, **C — chưa
xác minh**.

---

## 0. Dữ liệu gốc

| Mục | Giá trị |
|---|---|
| PAC | `17.00.17.00_UMS9117_ums9117_240X320BAR_64MB_NQ2_BD_SEC_EI_23QEN72RU00.pac`, 40.458.330 byte |
| SHA-256 PAC | `3813f3f6b431afcffebef9c63c56de1e460ce13ef3e3a6d4a5a1e2b8ac5dee1b` |
| SHA-256 zip | `1a6c92cd998955f73b86a6729c388628ff7c732e771789a1075c1053002fe159` |
| Header PAC | `BP_R1.0.0`, module `UMS9117`, nhãn bản dựng `TA-1172_17.00.17.00_EI` |
| Bản sao phân tích | `%TEMP%\fw_ta1272\fw.pac`, ảnh trích xuất ở `%TEMP%\ta1272_research\part\` |
| Bản gốc | **không bị sửa**; không có file firmware nào được chép vào repo |

---

## 1. PAC này có phù hợp với Nokia 215 4G TA-1272 không?

**Trả lời: Có — mức A cho nhận diện, kèm một giới hạn phải nói rõ.**

Bằng chứng trực tiếp trong PAC:

| Bằng chứng | Vị trí | Nội dung |
|---|---|---|
| Bảng mã TA trong mã máy | `UserImg +0x5031E8` | `TA-1272` `TA-1284` `TA-1278` `TDERROR` `TA version has no matching Board ID` |
| File nguồn của bảng | `UserImg +0x503158` | `device_info.c`, `HWID`, `HW1.0`…`HW4.0` |
| Chuỗi định danh nền tảng | `KernelImg +0xB91DD7` | `Platform Version: MOCOR_20A_MP_NQ2_W21.51.1_Release. Software Version: 17.00.17.00. HW Version: UMS9117` |
| Tên ảnh | header PAC, tên file | `240X320BAR`, `64MB`, `NQ2`, `UMS9117`, `17.00.17.00` |
| Tài nguyên màn hình | `MMIRes` | tên file `mmi_res_240X320_EI.bin`, magic `sres0001` |

`TA-1272`, `TA-1284`, `TA-1278` đều là mã model của **Nokia 215 4G** (sách hướng dẫn HMD liệt kê
`TA-1272, TA-1264, TA-1284, TA-1281, TA-1278, TA-1280`). Vậy ảnh này **thuộc đúng họ máy** và
**có nhánh mã cho TA-1272** (A).

Giới hạn phải nói rõ: đây là **một ảnh dùng chung cho nhiều mã máy trong họ**, không phải ảnh
riêng cho từng máy. Máy chọn cấu hình đúng lúc chạy qua bảng TA → Board ID. Bảng đó nằm ngay
sau các chuỗi trên nhưng **nội dung số chưa đọc được** (C — xem §6). Vì vậy:

- A: PAC là firmware của họ Nokia 215 4G, có TA-1272 trong bảng.
- C: chưa chứng minh được **từng byte** của cấu hình được chọn khi máy TA-1272 khởi động.
- A: chưa có bằng chứng nào cho thấy PAC thuộc một máy khác hẳn (khác độ phân giải, khác dung
  lượng RAM, khác platform).

## 2. `TA-1172` có ý nghĩa gì trong firmware?

**Trả lời: Đó là nhãn bản dựng nội bộ trong header PAC, không phải mã model của máy. Mức B.**

| Sự kiện | Chi tiết | Mức |
|---|---|---|
| Xuất hiện ở đâu | Đúng **một** chỗ: header PAC, offset `0x234`, chuỗi UTF-16 `TA-1172_17.00.17.00_EI` | A |
| Có trong mã máy không | **Không.** Quét toàn bộ 40,4 MB: `TA-1172` = 0 lần ở dạng ASCII, 0 lần ở dạng UTF-16 ngoài header | A |
| Các mã TA khác trong mã máy | `TA-1272` (1), `TA-1284` (1), `TA-1278` (1), và trong JSON FOTA `TA-1155`, `TA-1282` | A |
| `TA-1172` là máy nào (nguồn ngoài) | Nokia X71 (máy Android), theo danh mục model của HMD | B (nguồn web, không phải PAC) |

Suy ra: nhãn `TA-1172` **không được dùng để chọn cấu hình phần cứng** trong mã; nó là tên dự án
hoặc tên nhánh mà nhà sản xuất firmware đặt cho gói này. **Không** được kết luận "TA-1172 là tên
nội bộ của TA-1272" — không có bằng chứng cho câu đó. Cũng **không** được kết luận "vì có chữ
TA-1172 nên gói này không liên quan TA-1272" — điều đó trái với bằng chứng ở §1.

Việc cần làm để đóng câu hỏi này (C → A): đọc bảng TA→Board ID sau khi có địa chỉ nạp kernel
(§6), hoặc so sánh với một PAC khác cùng họ có nhãn khác.

## 3. `NQ2` liên quan thế nào tới TA-1272?

**Trả lời: `NQ2` là tên nền tảng/branch phần mềm của họ máy này. Mức B.**

| Bằng chứng | Vị trí | Nội dung |
|---|---|---|
| Chuỗi version | `KernelImg +0xB91DD7` | `MOCOR_20A_MP_NQ2_W21.51.1_Release` |
| Chuỗi BASE | `KernelImg +0xB91E51` | `FM_BASE_20A_THIN_MODEM_NQ2_W21.51.1`, `HW Version: UMS9117` |
| Log MMI | `KernelImg +0xBE1339` | `MMI … MS9117 … RH77 … Platform Version: …_NQ2_…` |
| NV item | `KernelImg +0x12018` | `NVITEM_NQ2_OTA_Upate` |
| Mã biến thể FOTA | `UserImg +0x490E63` | `{"TACode":"TA-1282","SWVersion":"11.00.11.01","VariantCode":"23QEN82CO01",…}` |
| Tên gói | header + tên file | `1080…_NQ2_BD_SEC_EI_23QEN72RU00` |

`NQ2` xuất hiện trong **tên nền tảng**, tên NV item, và tên gói — không xuất hiện như một mã model.
Mã biến thể `23QEN72RU00` trong tên gói cùng họ với `23QEN82CO01` trong JSON (mã biến thể theo
model). Mức B: `NQ2` là nhánh phần mềm dùng chung; nó không tự nói máy là TA-1272.

## 4. Có xác nhận được GC9305 không?

**Trả lời: Có, ở mức A — trong firmware. Chưa đo trên máy thật.**

- `GC9305_Init` tại `KernelImg +0xAC1D94`; lần thứ hai tại `+0xBF7110` (vùng test `tf_lcd.c`).
- 7 chuỗi chẩn đoán riêng của GC9305: `EnterSleep`, `mainlcd_id`, `Close`, `ReadID SPI`,
  `LCD_GC9305C_ESD_Init_check_0/1`.
- `GC9305` xuất hiện **24 lần** trong `KernelImg`; `GC9306`, `ST7789`, `ST7796`, `ILI9341`,
  `ILI9488`, `NT35510` = **0 lần**. Bản dựng này chỉ có một driver panel.
- Driver nằm ở tầng kernel Mocor (`lcdc_drv_ums9117.c`, `lcd_if_spi.c`, `lcm_prod.c`,
  `spi_hal.c`, `spi_phy_v5.c`); GUI ở tầng MMI (`UserImg +0x346CE8` = `guilcd.c`).

Đính chính tài liệu cũ: `docs/hardware/MASSTELOS_HARDWARE_REPORT.md` ghi "GC9305 chỉ xác nhận trên
TA-1278". Nay đã có bằng chứng trong chính firmware của họ 215 4G, nên câu đó **không còn đúng**.
Nhưng vẫn phải giữ trạng thái "chưa đo trên máy": phần cứng có thể khác giữa các lô.

## 5. Có tìm được bảng khởi tạo LCD không?

**Trả lời: Không. Mức C. Lý do cụ thể, không phải "khó".**

Ba điều kiện cần và trạng thái thật:

| Điều kiện | Trạng thái | Bằng chứng |
|---|---|---|
| Địa chỉ nạp của `KernelImg` | Thiếu | Header DHTB chỉ có magic + version + `payload size` (`+0x30` = `0xC3F1D0`); không có trường địa chỉ |
| ELF/symbol | Không có | `KernelImg` và `UserImg` **không** chứa magic `7F 45 4C 46` ở bất kỳ đâu |
| Ánh xạ offset ↔ VA | Không tìm được | Thử 10 base; đếm số địa chỉ chuỗi `.c` xuất hiện dạng literal: cao nhất **4/400** (base `0x80000000`), base 0 được 14/400 (trùng ngẫu nhiên) |
| Disassembler ARM/Thumb | Không có sẵn | `mingw32` (x86) + `zig cc`; thiếu `arm-none-eabi-objdump`; Python thiếu `capstone` |
| Kiểm chứng chuỗi byte | Không thể | Không có cách phân biệt bảng init với 12,8 MB dữ liệu khác nếu chỉ so mẫu |

**Không viết ra bảng init nào.** Bất kỳ bảng nào lấy từ mẫu GC9305 quen thuộc sẽ là kiến thức
chung, không phải dữ liệu của máy này — đúng điều nhiệm vụ cấm.

Phương pháp tiếp theo (chi tiết ở `TA1272_LCD_GC9305_ANALYSIS.md` §6.1):
(1) tìm địa chỉ nạp kernel từ `BOOT1` hoặc log UART lúc boot; (2) cài `capstone` /
`arm-none-eabi-binutils` (chỉ đọc); (3) tìm hàm từ literal trỏ tới chuỗi `GC9305_Init`;
(4) đọc bảng, kiểm tra mọi `cmd` thuộc tập lệnh GC9305 và độ dài entry khớp; (5) chỉ ghi khi
bước 4 qua.

## 6. Có xác định được SPI không?

**Trả lời: Giao tiếp SPI: có (A). Bus/chân/tần số: chưa (C).**

A: `lcd_if_spi.c` (`KernelImg +0x1213E0`), assert `_lcm_spec_info_t.cs_pin != _lcm_spec_info_t.cd_pin`
(`+0x1213F0`), log `SPI_HAL_Open(): SUCCESS!` (`+0x1213C2`), `GC9305_ReadID SPI` (`+0xAC1E18`).
Có `spi_hal.c` (`+0x137920`) và `spi_phy_v5.c` (`+0xAC35F0`).

C: số chân CS/CD/RESET, chỉ số SPI (SPI0/1), CPOL/CPHA, tốc độ, địa chỉ base khối SPI.
Lý do: `cs_pin`/`cd_pin` là **trường cấu hình đọc lúc chạy**, không phải hằng số. Viết số ra bây
giờ là bịa.

## 7. Có xác định được sơ đồ keypad không?

**Trả lời: Cơ chế: có (A). Sơ đồ chân/keymap: chưa (C).**

A: `keypad.c` (`KernelImg +0x2BAEFC`) với `KPD_SVR`, `Virtual Key: 0x%x is DOWN/UP`,
`key press`, `key release`, `Invalid Key: 0x%x`. Autotest ở `UserImg +0x9DF304`:
`HandleKeypadAutotest:NQ2 KEYPAD_INIT` / `KEYPAD_ASK` / `KEYPAD_DONE`, và log
`AutoTest_key_code_count down code[%d]`, `up code[%d]`, `down status[%d]`.

B: có đủ module cho ba cách quét: `gpio_phy.c`, `gpio_prod.c`, `gpio_ext_drv.c`, `eic_phy.c`,
`eica_phy.c`.

C: số hàng/cột, chân, kênh EIC, thời gian debounce, nội dung bảng mã phím, mã 12 phím cụ thể.

## 8. Có xác định được backlight không?

**Trả lời: Có cơ chế (A). Loại và tham số thật: chưa (C).**

`lcd_backlight.c` (`KernelImg +0x132DA0`): `brightness <= 100`,
`s_lcd_bl_info.type < LCD_BACKLIGHT_TYPE_MAX`,
`LCD_SetBackLightBrightness: BackLight type %d, Brightness %d`,
`_LCD_GetBackLightType: addr 0x%x`, `_LCD_GetBackLightType: type %d, param %d`.

Nghĩa: nhiều loại đèn nền, thang 0–100, **địa chỉ là dữ liệu cấu hình** (log in ra `addr`). Chưa
biết loại của TA-1272, địa chỉ, tần số PWM, mức mặc định. Đèn nền bàn phím: không tìm thấy module
riêng (C).

## 9. Phần cứng nào đã đủ dữ liệu để thiết kế driver?

**Trả lời: Không có phần cứng nào đủ để viết driver thật. Đủ để thiết kế _interface_ cho cả 7 nhóm.**

| Nhóm | Đủ dữ liệu để… | Thiếu gì để chạy thật |
|---|---|---|
| LCD | thiết kế interface (init/sleep/close/read_id/set_window) | chân, bus, init table, pixel format, địa chỉ FB |
| Keypad | thiết kế interface (down/up + mã số) | matrix, chân, debounce, keymap |
| Backlight | interface (độ sáng 0–100) | loại + tham số + addr |
| RTC | interface (get/set, cờ updating) | thanh ghi, nguồn xung |
| Pin | interface (mV, %, trạng thái sạc) | kênh ADC, hệ số, bảng % |
| Audio | interface (mở/đóng, mức, đường ra) | chip amp, chân, mức |
| Lưu trữ | interface (block read/write, FAT) | địa chỉ NAND, block/page, ECC |

Nói cách khác: **thiết kế được, không triển khai được**. Đó là ranh giới tài liệu này giữ.

## 10. Phần nào vẫn cần nghiên cứu thêm?

1. Địa chỉ nạp kernel (mở khoá toàn bộ phân tích binary).
2. Bảng TA→Board ID trong `device_info.c` (đóng câu hỏi `TA-1172`/`TA-1272`).
3. Bảng panel `lcm_prod.c` (ngưỡng ADC, tên panel, `lcd_id`).
4. Init table GC9305.
5. Keymap + bảng quét phím.
6. Cấu hình backlight (loại + addr).
7. Tham số NAND (block/page/ECC) và bảng phân vùng thật trên chip.
8. Chân UART (để bắt log boot — đường nhanh nhất để có nhiều dữ liệu trên).
9. Có/không có rung, FM, camera trên bo TA-1272 (mã có trong ảnh không đủ).
10. Cơ chế kiểm chữ ký của `SEC` (đã thấy chuỗi `cert type invalid`, `compare hash fail`,
    `antiroll_back error` trong `FDL`, `FDL2`, `BOOT0`) — cần biết chính xác mỗi tầng kiểm gì.

## 11. MasstelOS nên triển khai module nào trước?

Thứ tự đề xuất, mỗi bước có kết quả kiểm được **trên PC** trước:

1. **HDCM hợp nhất** — đưa `mos_hw`/`mos_cap`/`board_ta1272` (đang untracked) vào build, cho
   Settings đọc `mos_cap_*` thay vì bảng `switch` cứng. Không cần phần cứng.
2. **Interface hiển thị + keypad + đèn nền** — khai báo `mos_lcd_ops` / `mos_keypad_ops` /
   `mos_backlight_ops` với driver giả lập trên host. Chạy được ngay trên PC.
3. **Đường dữ liệu thật, không cần flash**: driver USB Windows (đã có) + autotest keypad
   (`NQ2 KEYPAD_INIT`) để lấy **mã phím thật**; log UART để lấy **thứ tự khởi tạo**.
4. **Driver thật đầu tiên**: đèn nền (nhỏ nhất) hoặc RTC, sau khi có addr. LCD sau cùng vì cần
   init table.
5. Lưu trữ (NAND) sau cùng — rủi ro cao nhất, chỉ khi đã có backup.

Lý do thứ tự này: mỗi bước trước tạo ra dữ liệu cho bước sau, và không bước nào cần ghi vào máy.

## 12. Rủi ro lớn nhất khi port sang TA-1272

| # | Rủi ro | Vì sao thật | Giảm thiểu |
|---|---|---|---|
| 1 | **Secure boot** | `FDL`, `FDL2`, `BOOT0` đều chứa `cert type invalid`, `compare hash fail`, `key cert hash verify fail`, `antiroll_back error`; tên gói có `SEC` | Không flash; chỉ dùng payload qua USB như hiện tại; coi mọi ý định ghi flash là ngoài phạm vi |
| 2 | **Không có địa chỉ nạp** | Header DHTB không có trường địa chỉ; không ELF | Lấy từ `BOOT1` hoặc log UART trước khi làm bất cứ driver thật nào |
| 3 | **Ảnh dùng chung nhiều model** | Bảng có `TA-1272/TA-1284/TA-1278`; 6 mã máy cùng họ | Kiểm tra model/board id trên máy thật trước khi tin cấu hình |
| 4 | **Nhầm "có mã" với "có thiết bị"** | Kernel dùng chung có camera, eMMC test, FM… | Chỉ coi là có thiết bị khi có bằng chứng riêng cho bo TA-1272 |
| 5 | **Brick khi ghi NAND** | 13 bản ghi `Erase …` trong PAC; NAND cần bảng khối/ECC đúng | Không ghi; nếu sau này ghi thì cần backup 4 phân vùng trước |
| 6 | **RAM chưa đo** | Payload hiện tại còn nhỏ, nhưng chưa ai đo DRAM còn trống sau bootloader trên TA-1272 | Thiết kế theo ngân sách nhỏ; không giả định 64 MB dùng được hết |
| 7 | **Mất phạm vi** | Dự án đã bỏ J2ME; `j2me/` vẫn còn trong repo (mã Flint, chỉ cho PC) | Không đưa J2ME trở lại; không viết MCR khi chưa duyệt |
| 8 | **Ảo giác tiến độ** | "Có driver trong firmware" dễ bị hiểu là "sắp chạy được" | Giữ đúng trạng thái HDCM: `DRIVER_MISSING` cho tới khi init thật thành công |

---

## 13. Đối chiếu kiến trúc MasstelOS hiện tại (đã kiểm trong repo)

Kiểm tra trực tiếp trên cây làm việc (branch `main`, HEAD `2021108`), **không giả định module cũ
còn nguyên**:

| Khu vực | Trạng thái thật | Bằng chứng |
|---|---|---|
| HAL | Có, **7 hook**: `uart_write`, `panel_present`, `key_poll`, `millis`, `halt`, `settings_read`, `settings_write` | `src/include/mos_platform.h:39-59` |
| Hiện thực HAL | host (`file + clock`), win32 (GDI), ARM (**stub**: `arm_key_poll` trả `MOS_KEY_NONE`, `panel_present` rỗng, `settings_read/write = MOS_NULL`) | `src/platform/host/host_main.c`, `src/platform/win32/win32_main.c`, `src/platform/arm/arm_main.c:54-107` |
| HDCM | Có, 838 dòng / 6 file, **chưa commit** | `src/core/mos_hw.c` (434), `mos_cap.c` (92), `src/board/board_ta1272.c` (43), `src/include/mos_hw.h` (202), `mos_cap.h` (47), `mos_board.h` (20) |
| Display | `src/ui/fb.c`, framebuffer 240×320 RGB565 trên host | `src/ui/fb.c` |
| Keypad | chỉ qua hook `key_poll`; 12 mã logic `MOS_KEY_0…MOS_KEY_HASH` | `src/include/mos_platform.h:25-36` |
| Backlight / RTC / Pin / Audio / Storage | **chưa có module**; HDCM có `MOS_DEV_*` và trạng thái, không có driver | `src/include/mos_hw.h:88-101` |
| Timer | `millis` hook (host: `clock()`, ARM: vòng lặp) | `arm_main.c:82` |
| Quản lý bộ nhớ | arena tĩnh trong `src/jvm/` (chỉ dùng cho JVM); không có allocator chung | `src/jvm/vm.c` |
| MCR | **Không có module.** Chỉ có tài liệu `docs/MCR_INITIAL_TEST_SUITE.md` | `find . -iname "*mcr*"` → chỉ file docs |
| Flint/J2ME | `j2me/` còn trong repo (**mã cho PC**), đã bỏ khỏi phạm vi sản phẩm | `j2me/src`, `j2me/lib` |

### 13.1 Không nhất quán phải báo cáo (không tự tạo trạng thái mới)

Nhiệm vụ liệt kê **7** trạng thái HDCM: `UNKNOWN`, `DETECTED`, `AVAILABLE`, `UNAVAILABLE`,
`DRIVER_MISSING`, `INITIALIZATION_FAILED`, `ERROR`. Code hiện có **8**:

`MOS_HW_UNKNOWN`, `MOS_HW_DETECTED`, **`MOS_HW_INITIALIZING`**, `MOS_HW_AVAILABLE`,
`MOS_HW_DRIVER_MISSING`, `MOS_HW_INITIALIZATION_FAILED`, `MOS_HW_ERROR`, `MOS_HW_UNAVAILABLE`
(`src/include/mos_hw.h:32-41`).

Trạng thái thứ tám là `INITIALIZING` — trạng thái tạm, chỉ thấy bên trong `mos_hw_start()`. Nó đã
được thiết kế và ghi trong `docs/HARDWARE_DETECTION_DESIGN.md` §5. Báo cáo này **không thêm** trạng
thái nào; chỉ ghi nhận danh sách của nhiệm vụ thiếu một mục so với code.

### 13.2 Đối chiếu "GC9305 chỉ xác nhận trên TA-1278"

`docs/hardware/MASSTELOS_HARDWARE_REPORT.md` là tài liệu cũ, **không xoá**. Nay có bằng chứng mới
trong PAC (§4). Đề nghị (chưa làm, chờ duyệt): thêm một dòng trỏ sang tài liệu này thay vì sửa
nội dung cũ.

---

## 14. Lộ trình 5 giai đoạn

### Giai đoạn 1 — Firmware identity ✅ (xong trong đợt này)
- Xác minh nhận diện: **A** (họ 215 4G có TA-1272 trong bảng mã máy).
- `TA-1172`: **B** là nhãn bản dựng; **C** là dự án gốc của nhãn đó.
- `NQ2`: **B** là nhánh nền tảng Mocor.
- Mức phù hợp của PAC: **phù hợp về nhận diện**, chưa phù hợp ở mức cấu hình từng máy (cần Board ID).
- Điều kiện ra: bảng TA→Board ID đọc được, hoặc có log khởi động từ máy thật.

### Giai đoạn 2 — PAC structure ✅ (xong trong đợt này)
- 29 bản ghi, 16 ảnh, 13 lệnh xoá; offset/size/SHA-256 cho từng ảnh.
- Phân loại: DHTB (6), `sres0001` (1), DSP (2), CM4 (2), NV (1), DeltaNV (1), APN (2), XML (1).
- Xác định module phần cứng theo tên file `.c` trong `KernelImg` (69 tên).
- Điều kiện ra: có địa chỉ nạp kernel (chuyển sang giai đoạn 3 mức sâu).

### Giai đoạn 3 — Hardware research (một phần xong)
| Việc | Trạng thái |
|---|---|
| LCD/GC9305 | A: có driver, chỉ 1 chip. C: init table |
| SPI | A: có. C: chân/bus/tần số |
| Keypad | A: cơ chế. C: matrix/keymap |
| Backlight | A: cơ chế + thang 0–100. C: loại/addr |
| RTC | A: trong SoC. C: thanh ghi |
| Pin/ADC/sạc | A: có FSM + ADC + NV item. C: kênh/ngưỡng |
| Audio | A: đủ chuỗi codec/amp. C: chip/chân |
| Storage | A: NAND (`FlashTypeID 1`). C: tham số NAND |
- Điều kiện ra: mỗi mục có **số thật** (chân/addr/tham số) kèm nguồn (disasm hoặc đo).

### Giai đoạn 4 — MasstelOS architecture
- Chốt HDCM (8 trạng thái, giữ nguyên), cho Settings đọc `mos_cap_*`.
- Thiết kế `mos_lcd_ops`, `mos_keypad_ops`, `mos_backlight_ops`, `mos_rtc_ops`, `mos_batt_ops`,
  `mos_audio_ops`, `mos_storage_ops` — **interface thuần**, không địa chỉ.
- Driver giả lập trên host + test plan.
- Điều kiện ra: build host + test pass; không có hook nào chạm thanh ghi.

### Giai đoạn 5 — Driver development planning
| Driver | Làm được ngay | Cần dữ liệu | Rủi ro |
|---|---|---|---|
| Backlight (giả lập) | Có | — | thấp |
| Keypad (giả lập + autotest thật để lấy mã) | Có | máy thật + USB | thấp |
| RTC (giả lập) | Có | addr | trung bình |
| Pin (giả lập, đọc mV) | Có | kênh ADC | trung bình |
| LCD (giả lập) | Có | chân + init table | cao |
| NAND | Không | địa chỉ + tham số + backup | rất cao |

---

## 15. Những gì đợt này **không** làm

- Không sửa source MasstelOS (0 dòng).
- Không flash, không ghi phân vùng, không chạy binary từ firmware.
- Không sửa/xoá tài liệu cũ.
- Không commit (chờ duyệt).
- Không tự đặt số chân, địa chỉ thanh ghi, tham số SPI, bảng keymap, hay init table.
- Không kết luận tương thích runtime từ phân tích tĩnh.

## 16. Tóm một câu

PAC này **đúng là firmware của họ Nokia 215 4G có TA-1272** và **có đủ driver cần thiết ở dạng mã
máy**; nhưng để viết driver chạy được trên máy, còn thiếu **địa chỉ nạp kernel, số chân, và các
bảng cấu hình** — và ba thứ đó chỉ lấy được bằng disassembly có địa chỉ nạp, hoặc bằng đo trên máy
thật, không bằng suy đoán.
