# TA-1272 — PHÂN TÍCH LCD / GC9305

Tài liệu nghiên cứu. Chỉ phân tích tĩnh trên PAC đã trích xuất (`%TEMP%\ta1272_research\part\`).
Không flash, không chạy mã ARM, không sửa source MasstelOS.

Quy ước: **A — đã xác minh**, **B — có căn cứ mạnh**, **C — chưa xác minh**.

Mọi offset trong tài liệu này là **offset tương đối trong phân vùng** (trừ khi ghi rõ
"trong PAC").

---

## 1. Kết luận ngắn

| Câu hỏi | Trả lời | Mức |
|---|---|---|
| Firmware có driver LCD cho GC9305? | **Có.** Chuỗi hàm + 24 lần xuất hiện `GC9305` trong `KernelImg` | A |
| Giao tiếp là SPI? | **Có.** Tên file `lcd_if_spi.c`, assert `cs_pin != cd_pin`, log `GC9305_ReadID SPI`, `SPI_HAL_Open(): SUCCESS!` | A |
| Chip điều khiển khác có trong ảnh? | **Không.** `GC9306`, `ST7789`, `ST7796`, `ILI9341`, `ILI9488`, `NT35510` = 0 lần | A |
| Màn 240×320? | **Có, theo tên ảnh và tài nguyên.** Chưa thấy hằng số trong mã | B |
| Bảng lệnh khởi tạo (init table)? | **Chưa trích được.** Lý do ở §6 | C |
| Số chân CS/CD/RESET/SPI bus? | **Chưa có.** Trong mã là trường cấu hình, không phải hằng số | C |

---

## 2. Bằng chứng trong `KernelImg`

### 2.1 Chuỗi định danh (A)

`KernelImg` size `0xC3F684`, không có ELF, không có symbol table. Chuỗi thu được:

| Offset | Chuỗi |
|---|---|
| `+0xAC1D94` | `GC9305_Init` |
| `+0xAC1DA0` | `qinss LCD: in GC9305_EnterSleep, is_sleep = %d` |
| `+0xAC1DD4` | `qinss LCD: GC9305_mainlcd_id = %d` |
| `+0xAC1DF8` | `qinss LCD: in GC9305_Close` |
| `+0xAC1E18` | `GC9305_ReadID SPI: 0x%x, 0x%x, 0x%x` |
| `+0xAC1E48` | `SPI LCD_LCD_GC9305C_ESD_Init_check_0 : 0x%8x` |
| `+0xAC1E78` | `GC9305_ReadID SPI: 0x%x, 0x%x, 0x%x, 0x%x` |
| `+0xAC1EA4` | `SPI LCD_LCD_GC9305C_ESD_Init_check_0 : 0x%x` |
| `+0xAC1ED4` | `SPI LCD_LCD_GC9305C_ESD_Init_check_1 : 0x%x` |
| `+0xBF7110` | `GC9305_Init` (lần thứ hai, vùng `tf_lcd.c` / `tf_lcmprod.c` — khung test) |

Chuỗi `GC9305_Init` xuất hiện **hai** lần: một ở vùng driver thật (`+0xAC1D94`, cạnh các log
runtime), một ở vùng test (`+0xBF7110`, cạnh `tf_lcd.c` `+0xBEDB80` và `tf_lcmprod.c` `+0xBF1E64`).

`GC9305` xuất hiện 24 lần trong `KernelImg`; các tên chip khác **0 lần**. Nghĩa là bản dựng này
chỉ có một driver panel, và nó là GC9305 (A).

### 2.2 Module chứa driver (A)

| File nguồn | Offset tên file | Vai trò suy ra từ tên + chuỗi cạnh nó |
|---|---|---|
| `lcdc_drv_ums9117.c` | `+0x1107DC` | driver khối LCDC của SoC UMS9117 |
| `lcdc_app.c` | `+0x1188E8` | lớp ứng dụng của LCDC |
| `lcd_if_spi.c` | `+0x1213E0` | giao tiếp SPI tới panel |
| `lcm_prod.c` | `+0x120F40` | nhận diện panel (ADC + đọc ID) |
| `spi_hal.c` | `+0x137920` | HAL SPI |
| `spi_phy_v5.c` | `+0xAC35F0` | tầng vật lý SPI (v5) |
| `lcd.c` | `+0x5EA96C` | dịch vụ LCD: semaphore, block, callback |
| `lcd_ctrl_common.c` | `+0x13D610` | điều khiển chung |
| `lcd_if_hal.c` | `+0x38D5B0` | HAL giao tiếp LCD |
| `lcd_task.c` | `+0xA0C77C` | task LCD |
| `lcd_diag.c` | `+0x2D6738` | lệnh diagnostic |
| `lcdref_ctrl.c` | `+0x14CB7C` | refresh/tham chiếu |
| `lcd_backlight.c` | `+0x132DA0` | đèn nền (xem `TA1272_PERIPHERAL_ANALYSIS.md`) |

Tầng MMI nằm ở `UserImg`: `guilcd.c` tại `UserImg+0x346CE8`, chuỗi `GUILCD_Init:init lcd %d is
fail!` tại `UserImg+0x346C98`, `GUILCD_GetLogicWidthHeight: logic angle %d is error!` tại
`UserImg+0x346BF4`. Nghĩa là: **driver panel ở kernel, GUI ở MMI** — đúng mô hình hai tầng của
Mocor.

---

## 3. Giao tiếp SPI (A)

Ba bằng chứng độc lập, không phải suy ra từ tên hàm:

1. Tên file `lcd_if_spi.c` nằm ngay cạnh assert:
   `_lcm_spec_info_t.cs_pin != _lcm_spec_info_t.cd_pin` (`+0x1213F0`).
   → Có hai chân riêng: **CS** (chip select) và **CD** (command/data), và driver yêu cầu hai
   chân này **khác nhau**. Đây là mẫu kinh điển của panel SPI 4 dây, nhưng hãy đọc tiếp mục 4.
2. Log `SPI_HAL_Open(): SUCCESS!` tại `+0x1213C2` (cùng vùng `lcd_if_spi.c`).
3. Chuỗi `GC9305_ReadID SPI` (`+0xAC1E18`) — chính đường đọc ID dùng SPI.

Kết luận (A): đường tới panel là **SPI, có chân CS và CD riêng**. Module `spi_hal.c` và
`spi_phy_v5.c` tồn tại trong cùng ảnh, nên tầng SPI đầy đủ có mặt.

Ba điều **chưa** biết và **không được suy ra** từ tên hàm:

- Số hiệu chân CS, CD, RESET.
- Chỉ số SPI bus (SPI0/SPI1/…), tần số, chế độ (CPOL/CPHA), bit order.
- Địa chỉ base của khối SPI trong SoC.

Lý do: `cs_pin`/`cd_pin` là **trường của struct cấu hình panel** (`_lcm_spec_info_t`), driver
đọc giá trị lúc chạy. Giá trị thật nằm trong dữ liệu cấu hình (NV / bảng LCM của sản phẩm) chứ
không phải hằng số trong mã. Bất kỳ con số chân nào viết ra lúc này đều là bịa.

---

## 4. Nhận diện panel: ADC + đọc ID (A)

Trong `lcm_prod.c` (`+0x120F40`):

| Offset | Chuỗi |
|---|---|
| `+0x120E3C` | `_LCM_AdcIdentify: index %d, adc %d, min %d, max %d` |
| `+0x120E70` | `_LCM_AdcIdentify: Match succ!` |
| `+0x120E98` | `_LCM_ReadID: lcd_id=%d ,lcm_dev_id = 0x%x!` |
| `+0x120ECC` | `_LCM_Identify: already done!` |
| `+0x120EF0` | `_LCM_Identify: %d LCM used default config info` |
| `+0x120F20` | `_LCM_Identify: %d LCM unused` |
| `+0x120F88` | `ADC: %d[%d]` |
| `+0x120F98` | `_LCM_GetAdcVal: ADC Val -> 0x%x` |

Cơ chế đọc được từ chuỗi: firmware **đo điện áp ADC** để chọn panel theo khoảng `min`/`max`,
rồi **đọc ID qua SPI** để xác nhận. Có nhiều entry được duyệt (`index`, `match`), nên bảng panel
có từ 2 entry trở lên — nhưng **nội dung bảng (số entry, ngưỡng ADC, tên panel) chưa đọc được**
(C): bảng là mảng số trong `.rodata`, chưa có cách quy về địa chỉ (xem §6).

Hệ quả cho MasstelOS: trên máy thật, **không được giả định panel là GC9305** chỉ vì firmware có
driver đó. Phải đọc ID thật (`0x%x` của `_LCM_ReadID`), hoặc so khớp ADC như firmware gốc.

---

## 5. Thông số màn hình

| Thông số | Giá trị | Mức | Bằng chứng |
|---|---|---|---|
| Độ phân giải | 240 × 320 | B | Tên file PAC `240X320BAR`, tên ảnh `mmi_res_240X320_EI.bin`, tên NV item; chưa thấy hằng `240`/`320` gắn với driver LCD |
| Hướng (orientation) | có khái niệm `logic angle` | A | `GUILCD_GetLogicWidthHeight: logic angle %d is error!` |
| Pixel format | chưa xác định | C | Không tìm thấy chuỗi `RGB565`/`bpp` gắn với driver panel |
| Framebuffer | có cơ chế block + callback | A | `lcd.c`: `blk_num < BLOCK_SUM`, `lcd_id < s_lcd_used_num`, `[LCD_GetInfo ERROR],lcd devsize is error! lcd_id=%d` |
| Truyền ảnh | theo block qua dịch vụ LCD | B | `blk_num=%d`, `PNULL != buf_ptr`, `s_lcddone_callback` |
| Địa chỉ vùng framebuffer | chưa xác định | C | Không có hằng số địa chỉ; thanh ghi LCDC không đọc được |

Không có kết luận nào về `RGB565` hay double-buffer. Không đủ dữ liệu.

---

## 6. Vì sao chưa trích được bảng lệnh khởi tạo

Đây là phần quan trọng nhất của tài liệu, và trả lời trực tiếp: **không trích ra được, và đây là
lý do cụ thể** — không phải "khó quá".

Điều kiện cần để đọc một bảng init SPI:

1. Biết **địa chỉ nạp** của `KernelImg` để tính VA ↔ offset.
2. Có **disassembler ARM/Thumb** để tìm lệnh `ldr rX, [pc, #n]` trỏ tới bảng.
3. Có cách **kiểm chứng** chuỗi byte là bảng lệnh, không phải dữ liệu khác.

Cả ba điều kiện đều thiếu:

| Điều kiện | Trạng thái | Bằng chứng |
|---|---|---|
| Địa chỉ nạp của `KernelImg` | Thiếu | Header DHTB chỉ có magic + version + kích thước payload (`+0x30` = `0xC3F1D0`). Không có trường địa chỉ. Ảnh không có ELF program header. |
| Ánh xạ "file offset = VA − hằng số" | Không đúng | Thử 10 giá trị base (`0x80000000`, `0x80008000`, `0x80020000`, `0x80100000`, `0x82000000`, `0x84000000`, `0x88000000`, `0x8C000000`, `0xC0000000`, `0`). Với mỗi base, đếm xem có bao nhiêu trong 400 địa chỉ chuỗi `.c` xuất hiện dưới dạng literal `u32`: cao nhất chỉ **4/400** (base `0x80000000`), base 0 được 14/400 (trùng ngẫu nhiên). Không base nào cho tỉ lệ đủ để coi là địa chỉ liên kết. |
| Disassembler ARM | Thiếu | Toolchain trong repo là `mingw32` (x86) và `zig cc`; không có `arm-none-eabi-objdump`. Python không có `capstone` (`ModuleNotFoundError`). |
| Chạy thử để đối chiếu | Không được phép | Nhiệm vụ cấm chạy binary không rõ nguồn gốc; PAC cũng chưa flash. |
| Kiểm chứng chuỗi byte | Không thể | Nếu đoán theo mẫu GC9305 quen thuộc (`0xFE`, `0xEF`, …) thì không phân biệt được bảng init thật với dữ liệu khác trong 12,8 MB. |

Vì vậy mọi "bảng lệnh khởi tạo" viết ra bây giờ sẽ là **suy diễn từ kiến thức chung về GC9305**,
không phải dữ liệu của TA-1272. Tài liệu này không làm vậy.

### 6.1 Phương pháp đề xuất (theo thứ tự, mỗi bước có kết quả kiểm chứng được)

1. **Tìm địa chỉ nạp kernel** — ba nguồn độc lập:
   - Đọc `BOOT1` (`67.460` byte, ARM state) tìm hằng số cấu hình DRAM và địa chỉ nhảy vào kernel.
     Cần disassembler ARM (bước 0).
   - Log UART lúc boot: `KernelImg` có chuỗi `Platform Version: MOCOR_20A_MP_NQ2_W21.51.1_Release`
     tại `+0xB91DD7` — nghĩa là firmware **in log ra UART**; bắt log này trên máy thật cho biết
     thứ tự khởi tạo và có thể cả địa chỉ.
   - Thử nghiệm đối chứng: nếu tìm được một literal trỏ đúng vào một chuỗi đã biết (ví dụ
     `+0xAC1D94`) thì base coi như xác nhận.
2. **Cài disassembler**: `pip install capstone` (Python) hoặc `arm-none-eabi-binutils`. Chỉ là
   công cụ đọc, không chạy mã.
3. **Tìm hàm `GC9305_Init`**: từ literal trỏ tới chuỗi `GC9305_Init`/`GC9305_mainlcd_id`, lùi
   về đầu hàm, disassemble tới lệnh `ldr` nạp địa chỉ bảng; đọc bảng theo độ dài.
4. **Kiểm chứng bảng**: so độ dài từng entry với mẫu `{cmd, len, data…}`; kiểm tra mọi `cmd` nằm
   trong tập lệnh GC9305; kiểm tra tổng byte khớp. Nếu không khớp → không kết luận.
5. Chỉ sau bước 4 mới ghi init table vào tài liệu, kèm offset tuyệt đối trong PAC.

### 6.2 Cách khác, không cần disassembler

Bắt **bus SPI** trên máy thật bằng logic analyzer trong lúc khởi động (chân CS/CD/SCLK có thể
dò bằng máy đo, không cần đoán từ mã). Cách này cho init sequence **thật**, nhưng cần mở máy và
có thiết bị đo — ngoài phạm vi đợt này.

---

## 7. Ảnh hưởng tới MasstelOS

| Việc | Trạng thái dữ liệu | Được làm gì |
|---|---|---|
| Viết `mos_lcd` driver cho máy thật | Thiếu chân + địa chỉ thanh ghi + init table | **Chưa được viết.** Chỉ được viết interface và driver giả lập |
| Thiết kế interface `mos_lcd_ops` (init/blit/backlight/read_id) | Đủ để thiết kế | Được — dựa trên hành vi quan sát từ firmware (init, sleep, close, read ID, set window) |
| Chọn pixel format nội bộ | Không phụ thuộc panel | Được — framebuffer host đã là 16-bit |
| Hiển thị trên PC | Đã có (`src/ui/fb.c`, `mos_emu`) | Không đổi |

Ghi chú về HDCM: trạng thái đúng cho `MOS_DEV_LCD` trên TA-1272 lúc này là
`MOS_HW_DRIVER_MISSING` (có thiết bị, chưa có driver trong bản dựng), **không phải** `AVAILABLE`.
Sau khi có init thật và tự kiểm tra thành công mới được chuyển `AVAILABLE` — theo
`docs/HARDWARE_DETECTION_DESIGN.md` §5.2.
