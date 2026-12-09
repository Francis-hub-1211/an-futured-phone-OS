# TA-1272 — PHÂN TÍCH CẤU TRÚC PAC VÀ DANH SÁCH PHÂN VÙNG

Tài liệu nghiên cứu. **Chỉ phân tích tĩnh.** Không flash, không ghi phân vùng, không sửa PAC gốc.
Không có dòng source nào của MasstelOS bị sửa trong đợt này.

| Trường | Giá trị |
|---|---|
| File nguồn | `D:\Downloads\Nokia_215_4G_DS_TA-1272_UMS9117_17.00.17.00_240X320BAR_64MB_NQ2_BD_SEC_EI_23QEN72RU00_FSPD.zip` |
| Kích thước zip | 22.506.830 byte |
| SHA-256 zip | `1a6c92cd998955f73b86a6729c388628ff7c732e771789a1075c1053002fe159` |
| PAC bên trong | `17.00.17.00_UMS9117_ums9117_240X320BAR_64MB_NQ2_BD_SEC_EI_23QEN72RU00.pac` |
| Kích thước PAC | 40.458.330 byte (`0x269585A`) |
| SHA-256 PAC | `3813f3f6b431afcffebef9c63c56de1e460ce13ef3e3a6d4a5a1e2b8ac5dee1b` |
| Bản sao làm việc | `%TEMP%\fw_ta1272\fw.pac` (không nằm trong repo) |
| Bản trích xuất | `%TEMP%\ta1272_research\part\` (16 ảnh, không nằm trong repo) |

Quy ước mức tin cậy: **A — đã xác minh** (có dữ liệu trực tiếp trong PAC),
**B — có căn cứ mạnh** (nhiều dấu hiệu độc lập), **C — chưa xác minh**.

---

## 1. Cấu trúc container PAC

### 1.1 Phần đầu file (A)

Đọc 0x240 byte đầu bằng hexdump. Trường thật, không suy đoán:

| Offset | Nội dung | Giá trị đọc được |
|---|---|---|
| `0x000` | Chuỗi UTF-16LE 32 byte | `BP_R1.0.0` |
| `0x020` | 16 byte 0 | — |
| `0x030` | `u32` = kích thước file PAC | `0x0269585A` = 40.458.330 (khớp `stat`) |
| `0x034` | Chuỗi UTF-16LE 512 byte | `UMS9117` (tên module) |
| `0x234` | Chuỗi UTF-16LE 512 byte | `TA-1172_17.00.17.00_EI` (tên bản dựng nội bộ — xem `TA1272_FIRMWARE_RESEARCH_MASTER_REPORT.md` §2) |
| `0x434`… | Bảng bản ghi | xem §1.2 |

Giá trị `0x030` khớp đúng kích thước file là bằng chứng trực tiếp (A) rằng mốc `0x234`
là ranh giới thật giữa header và bảng bản ghi: `0x234` là độ dài header, không phải một
con số tình cờ.

### 1.2 Bảng bản ghi (A)

Bản ghi đầu tiên nằm ở `0x84C`, mỗi bản ghi dài cố định `0xA14` byte. Có **29 bản ghi**;
bảng kết thúc ở `0x12C90` — đúng bằng offset dữ liệu của ảnh đầu tiên (`FDL`), nên bảng và
vùng dữ liệu không chồng nhau.

Cách xác định: quét `u32` tại `0x84C + i*0xA14`; giá trị luôn bằng `0xA14` (độ dài bản ghi).
Bản ghi thứ 29 có `u32` đó khác `0xA14` → dừng. Không có bản ghi nào bị bỏ sót trong khoảng
`0x84C…0x12C90`.

Các trường trong một bản ghi (offset tính từ đầu bản ghi):

| Trường | Offset | Kiểu | Nghĩa đã kiểm |
|---|---|---|---|
| Độ dài bản ghi | `+0x000` | `u32` | luôn `0xA14` |
| Tên phân vùng | `+0x004` | UTF-16LE, 512 byte | `FDL`, `BOOT0`, `UserImg`, … |
| Tên file | `+0x204` | UTF-16LE, 512 byte | `boot0.bin`, `EXEC_USER_IMAGE.bin`, … (rỗng với bản ghi chỉ xoá) |
| Kích thước ảnh | `+0x604` | `u32` | `0` với bản ghi chỉ xoá |
| Cờ | `+0x608`, `+0x60C` | `u32` | luôn `1` trong file này |
| **Offset tuyệt đối trong PAC** | `+0x610` | `u32` | ví dụ `0x12C90` cho `FDL` |
| Số block | `+0x618` | `u32` | `1`, riêng `NV` = `2` |
| Base (id phân vùng / địa chỉ RAM) | `+0x61C` | `u32` | `0x80000001`, `0x80100000`, `0x90000001`, … |
| Base thứ hai | `+0x620` | `u32` | chỉ `NV`: `0x9000000C` |

**Kiểm chứng độc lập:** `offset(bản ghi i+1) − offset(bản ghi i)` bằng đúng `size(bản ghi i)`
cho toàn bộ 16 ảnh (ví dụ `FDL` size `0x7F54`, `0x1ABE4 − 0x12C90 = 0x7F54`). Chuỗi cộng dồn
khớp tuyệt đối là bằng chứng (A) rằng cách đọc `size`/`offset` đúng.

### 1.3 Đính chính so với báo cáo trước

Trong tin nhắn trước tôi nói "14 phân vùng". Con số đúng là **29 bản ghi**, trong đó
**16 bản ghi có ảnh** và **13 bản ghi chỉ xoá (erase-only)**. Lý do sai: lần quét đầu dừng ở
`0x10000` nên bỏ mất các bản ghi 24–28 (`EraseIMS_TOGGEL`, `PhaseCheck`, `KernelImg`,
`Erase FS`, và bản ghi XML). Tài liệu này dùng số đã quét đủ.

---

## 2. Danh sách phân vùng thật (A)

16 ảnh, theo đúng thứ tự trong PAC:

| # | Tên | File | Size | Offset trong PAC | Base / id | SHA-256 (đầu) |
|---|---|---|---|---|---|---|
| 0 | `FDL` | `fdl1.bin` | 32.596 | `0x12C90` | `0x6200` | `52aeda070eb8befc…` |
| 1 | `FDL2` | `fdl2.bin` | 75.540 | `0x1ABE4` | `0x80100000` | `3c6699d6add21b58…` |
| 2 | `NV` | `ums9117_…_nvitem_EI_23QEN72RU00.bin` | 723.532 | `0x2D2F8` | `0x90000001` + `0x9000000C` | `27a7b0ec488bccad…` |
| 3 | `BOOT0` | `boot0.bin` | 31.204 | `0xDDD44` | `0x80000001` | `087f742d907ce216…` |
| 4 | `BOOT1` | `boot1.bin` | 67.460 | `0xE5728` | `0x80000002` | `49760d0b16bf4954…` |
| 5 | `UserImg` | `EXEC_USER_IMAGE.bin` | 12.394.308 | `0xF5EAC` | `0x80000004` | `3c0008a571e6c643…` |
| 6 | `MMIRes` | `mmi_res_240X320_EI.bin` | 6.444.904 | `0xCC7DF0` | `0x90000004` | `de34fe869003636d…` |
| 7 | `GSMDSPCODE` | `NEMOL_DM_DSP.bin` | 2.654.208 | `0x12ED558` | `0x90000006` | `fdf9c8fa2a36dadd…` |
| 8 | `LTEDSPCODE` | `Nemol_mem_cut_LTEA_DSP.bin` | 3.145.728 | `0x1575558` | `0x90000005` | `6d1d44e391e73d62…` |
| 13 | `CM4CODE` | `PM_nemol_cm4.bin` | 462.896 | `0x1875558` | `0x90000013` | `7e3f663f43de6233…` |
| 14 | `CM4CODE_AB` | `PM_nemol_cm4_AB.bin` | 463.192 | `0x18E6588` | `0x90000018` | `e71a57cff16d7f4a…` |
| 18 | `DeltaNV` | `ums9117_…_VD_SEC_deltanv.bin` | 18.283 | `0x19576E0` | `0x90000019` | `55b09559f4513643…` |
| 19 | `APN` | `apn.bin(1)(1)` | 503.946 | `0x195BE4B` | `0x9000001B` | `77d307df4a85a38d…` |
| 20 | `APN` | `apn.bin(1)(1)` | 503.946 | `0x19D6ED5` | `0x9000001B` | `77d307df4a85a38d…` (trùng #19) |
| 26 | `KernelImg` | `EXEC_KERNEL_IMAGE.bin` | 12.842.628 | `0x1A51F5F` | `0x80000003` | `eaa3bc45fa8b6c2a…` |
| 28 | *(không tên)* | `UMS9117.xml` | 17.015 | `0x26915E3` | `0` | `cdc15e92b7849879…` |

13 bản ghi **chỉ xoá**, không có dữ liệu trong PAC (đây là lệnh cho tool nạp, không phải ảnh):
`OmadmFota`, `Preload`, `XFILE`, `AUTOSMS`, `WIFICODE`, `RomDisk`, `ERASE HIDDEN_DISK_C`,
`EraseUserNV`, `EraseRunNV`, `EraseCONFIG_NV`, `EraseIMS_TOGGEL`, `PhaseCheck`, `Erase FS`.

Ghi chú: hai bản ghi `APN` có cùng SHA-256 → cùng nội dung, được ghi vào hai vùng khác nhau
(cờ giống nhau). Không kết luận gì thêm.

---

## 3. Định dạng từng ảnh

| Ảnh | 16 byte đầu | Định dạng | Mức |
|---|---|---|---|
| `FDL`, `FDL2`, `BOOT0`, `BOOT1`, `UserImg`, `KernelImg` | `44 48 54 42 01 00 00 00` | `DHTB` (header tải của Spreadtrum), version 1 | A |
| `MMIRes` | `73 72 65 73 30 30 30 31` = `sres0001` | kho tài nguyên MMI | A |
| `GSMDSPCODE` | `56 31 47 47 45 5f 42 75 67 69 64` = `V1GGE_Bugid` | ảnh DSP | A |
| `LTEDSPCODE` | `00 5a 5a 5a 08 73 e6 d7` | ảnh DSP | A |
| `CM4CODE`, `CM4CODE_AB` | `00 f0 02 f8 00 f0 b9 f8` | mã ARM chạy trên lõi CM4 | A |
| `NV` | `e6 e4 da 00 01 00 d0 04` | kho NV item | A |
| `DeltaNV` | `battery00 …` | NV item dạng tên + dữ liệu | A |
| `APN` | `0000…` | text ASCII | A |
| `KernelImg`/`UserImg` | như trên | không có ELF | A |

### 3.1 Header DHTB (A)

Trường `u32` tại `+0x30`:

| Ảnh | `+0x30` | Tổng kích thước | Ghi chú |
|---|---|---|---|
| `FDL` | `0x7AA0` | `0x7F54` | |
| `BOOT0` | `0x7530` | `0x79E4` | |
| `UserImg` | `0xBD1AB0` | `0xBD1F44` | |
| `KernelImg` | `0xC3F1D0` | `0xC3F684` | |

Byte đầu tiên của **mã** ở tất cả các ảnh DHTB là `0x200`:

- `KernelImg +0x200`: `00 f0 9f e5` = ARM `ldr pc, [pc]` (bảng vector ARM-state).
- `UserImg +0x200`: `2d e9 f0 41` = Thumb `push {r4-r8, lr}`.
- `BOOT0 +0x200`: `6c f0 9f e5` = ARM `ldr pc, [pc]`.
- `FDL +0x200`: `a4 f0 9f e5` = ARM `ldr pc, [pc]`.

Nghĩa: 4 ảnh boot/download chạy **ARM state**, `UserImg` chạy **Thumb**. Header DHTB **không
chứa địa chỉ nạp**; nó chỉ có kích thước, nên chưa thể suy ra địa chỉ liên kết của
`KernelImg`/`UserImg` (xem §6).

### 3.2 File kèm theo trong zip

`Credits.txt`, các `.url` (hướng dẫn nạp, trang tải, video). Thư mục `Driver/` chỉ có
`Download.url` — **không có file driver nào**. Gói `SPD_Driver_R4.20.4201.zip` riêng là
driver USB cho Windows (`VID_1782`), không liên quan tới driver phần cứng trong máy.

---

## 4. Vai trò từng nhóm phân vùng

| Nhóm | Ảnh | Vai trò | Bằng chứng | Mức |
|---|---|---|---|---|
| Download agent | `FDL`, `FDL2` | Chạy trong RAM (`FDL2` base `0x80100000`) để nhận và ghi ảnh qua USB | Chuỗi `fdl1 started!` (`FDL+0x584`), `DDR init start` (`FDL+0x1D64`) | A |
| Boot loader | `BOOT0`, `BOOT1` | Tầng nạp tiếp theo, kiểm chữ ký | `BOOT0+0x385C` = `DDR init start`; `cert type invalid`, `compare hash fail` tại `BOOT0+0x6C8`, `+0x6DC` | A |
| Kernel | `KernelImg` | Nhân Mocor/ThreadX + toàn bộ driver L1 (LCD, keypad, RTC, audio, timer, UART …) | Chuỗi version tại `KernelImg+0xB91DD7`: `Platform Version: MOCOR_20A_MP_NQ2_W21.51.1_Release. Software Version: 17.00.17.00. HW Version: UMS9117`; 69 tên file `.c` driver (§5) | A |
| MMI / ứng dụng | `UserImg` | Tầng MMI (GUI, settings, autotest, FOTA, HTTP, FAT) | `ThreadX` tại `UserImg+0x4B739C`; `guilcd.c` tại `UserImg+0x346CE8`; `device_info.c` tại `UserImg+0x503158` | A |
| Tài nguyên | `MMIRes` | Ảnh tài nguyên MMI 240×320 (chuỗi, ảnh, font) | Magic `sres0001`; tên file `mmi_res_240X320_EI.bin` | A |
| DSP modem | `GSMDSPCODE`, `LTEDSPCODE` | Firmware DSP GSM và LTE | Tên + magic riêng | A |
| Lõi phụ | `CM4CODE`, `CM4CODE_AB` | Mã cho lõi Cortex-M4 (quản lý nguồn/modem) | Mã ARM hợp lệ ở đầu ảnh | B |
| NV | `NV`, `DeltaNV` | Kho NV item (calibration, HW version, battery) | `DeltaNV` chứa tên item `battery00`, `battery01`, `hw_ver00…hw_ver09` | A |
| Cấu hình APN | 2 × `APN` | Danh sách APN dạng text | Toàn `0x30` (`'0'`) ở đầu, kích thước 503.946 | B |
| Scheme nạp | bản ghi 28 | XML `BMAConfig` cho tool nạp | `<?xml …><BMAConfig><ProductList><Product name="UMS9117">` | A |

### 4.1 Nội dung XML scheme (A)

Trích từ bản ghi 28 (`0x26915E3`, 17.015 byte):

```xml
<Product name="UMS9117">
  <FlashTypeID>1</FlashTypeID>      <!-- 1 = NAND flash -->
  <Mode>0</Mode>
  <File><ID>FDL</ID><IDAlias>FDL1</IDAlias><Type>FDL</Type>
        <Block><Base>0x6200</Base><Size>0x0</Size></Block></File>
  <File><ID>FDL2</ID><Type>NAND_FDL</Type>
        <Block><Base>0x80100000</Base></Block></File>
  <File><ID>NV</ID><Type>NV_NAND</Type>
        <Block><Base>0x90000001</Base></Block>
        <Block><Base>0x9000000C</Base></Block></File>
  <File><ID>BOOT0</ID><Type>BOOT_LOADER</Type><Block><Base>0x80000001</Base></Block></File>
  <File><ID>BOOT1</ID><Type>BOOT_LOADER</Type><Block><Base>0x80000002</Base></Block></File>
  <File><ID>UserImg</ID><Type>CODE</Type><Block><Base>0x80000004</Base></Block></File>
  <File><ID>MMIRes</ID><Type>CODE</Type><Block><Base>0x90000004</Base></Block></File>
  …
</Product>
```

Điểm quan trọng: các `<Base>` của `NV`, `BOOT0`, `BOOT1`, `UserImg`, `MMIRes` **trùng đúng**
trường `+0x61C` của bảng bản ghi. Đó là kiểm chứng chéo (A) cho cách đọc bảng ở §1.2.
`FDL2` base `0x80100000` là địa chỉ RAM (không phải phân vùng flash).

`<FlashTypeID>1` = NAND (theo chú thích ngay trong XML): **thiết bị dùng NAND flash, không
phải eMMC**. Đây là dữ liệu trực tiếp, không suy đoán.

---

## 5. Thành phần driver tìm thấy trong `KernelImg` (A)

Quét chuỗi dạng `<tên>.c` trong `KernelImg`: 653 tên, 69 tên thuộc nhóm phần cứng. Nhóm
liên quan trực tiếp tới MasstelOS:

| File nguồn | Offset trong `KernelImg` | Nhóm |
|---|---|---|
| `lcdc_drv_ums9117.c` | `0x1107DC` | điều khiển LCDC của UMS9117 |
| `lcdc_app.c` | `0x1188E8` | lớp ứng dụng LCDC |
| `lcm_prod.c` | `0x120F40` | nhận diện panel (ADC + đọc ID) |
| `lcd_if_spi.c` | `0x1213E0` | giao tiếp SPI tới panel |
| `spi_hal.c` | `0x137920` | HAL SPI |
| `spi_phy_v5.c` | `0xAC35F0` | tầng vật lý SPI |
| `lcd.c` | `0x5EA96C` | dịch vụ LCD (semaphore, block, callback) |
| `lcd_ctrl_common.c` | `0x13D610` | điều khiển chung |
| `lcd_backlight.c` | `0x132DA0` | đèn nền |
| `lcd_task.c` | `0xA0C77C` | task LCD |
| `lcd_if_hal.c` | `0x38D5B0` | lớp HAL giao tiếp LCD |
| `lcd_diag.c` | `0x2D6738` | lệnh diagnostic |
| `lcdref_ctrl.c` | `0x14CB7C` | tham chiếu/refresh |
| `tf_lcd.c`, `tf_lcmprod.c` | `0xBEDB80`, `0xBF1E64` | khung test |
| `keypad.c` | `0x2BAEFC` | dịch vụ bàn phím |
| `eic_phy.c`, `eica_phy.c` | `0x2DCBD4`, `0x1234D8` | ngắt ngoài (EIC) |
| `gpio_phy.c`, `gpio_prod.c`, `gpio_ext_drv.c` | `0x102BD4`, `0x130970`, `0x101784` | GPIO |
| `rtc_phy.c` | `0x7102F4` | RTC |
| `charge.c` | `0x010C10` | quản lý sạc |
| `audio_hal.c`, `audio_api.c`, `apm_codec.c`, `layer1_audio.c`, `aud_asp.c`, `audio_dai_vbc.c` | `0x273654`, `0xA07124`, `0x2DD030`, `0x112A64`, `0x2ADE30`, `0x140654` | audio |
| `timer_phy.c`, `timer_hal.c`, `sys_time.c` | `0x1CBC`, `0x6FF57C`, `0xA457C4` | timer |
| `sio_uart.c`, `uart_sprd.c` | `0x008EEC`, `0x2A7820` | UART |
| `bt_prod.c` | `0x952B24` | Bluetooth |
| `gpio_prod.c` | `0x130970` | cấu hình GPIO sản phẩm |

Đây là bằng chứng mạnh nhất của tài liệu: **mã nguồn driver tồn tại trong ảnh kernel**, không
chỉ tên chip. Nhưng tên file **không cho biết số chân, địa chỉ thanh ghi hay bảng lệnh khởi
tạo** — ba thứ đó vẫn là C (xem tài liệu LCD/keypad/peripheral).

---

## 6. Những gì chưa xác định được và lý do

| Câu hỏi | Trạng thái | Lý do cụ thể |
|---|---|---|
| Địa chỉ nạp của `KernelImg` / `UserImg` | C | Header DHTB không có trường địa chỉ (chỉ có kích thước). Ảnh không có ELF program header. |
| Địa chỉ tuyệt đối trong flash của từng phân vùng | C | `<Base>` trong XML là **id phân vùng**, không phải địa chỉ flash; bảng NAND thật do bootloader giữ. |
| Bảng ký hiệu (symbol) của kernel | C | Không có `.symtab`: cả `KernelImg` và `UserImg` không chứa magic `7F 45 4C 46` ở bất kỳ đâu. |
| Kích thước erase-block / trang NAND | C | Không tìm thấy chuỗi cấu hình; `FlashTypeID` chỉ nói NAND. |
| Ý nghĩa `0x6200` của `FDL` | C | Trường `+0x61C` của `FDL` không cùng dạng `0x8…`/`0x9…` như các ảnh khác; XML chép lại đúng giá trị này nhưng không giải thích. |

---

## 7. Phương pháp đã dùng (để tái lập)

1. Giải nén zip bằng Python `zipfile` (chỉ đọc), ghi bản sao PAC vào `%TEMP%`.
2. Hexdump 0x240 byte đầu → xác định header và mốc `0x234`.
3. Quét `u32` tại `0x84C + i*0xA14` để tìm bảng bản ghi; dừng khi giá trị khác `0xA14`.
4. Giải mã tên phân vùng/file bằng UTF-16LE; đọc `size`/`offset` tại `+0x604`/`+0x610`.
5. Kiểm chứng: `offset(i+1) − offset(i) == size(i)` cho 16 ảnh; đối chiếu `<Base>` trong XML.
6. Trích 16 ảnh ra `%TEMP%\ta1272_research\part\`, tính SHA-256, nhận dạng magic.
7. Quét chuỗi ASCII (≥4 ký tự) và danh sách tên file `.c` trong từng ảnh.

Không có bước nào ghi vào PAC gốc. Script phân tích nằm trong `%TEMP%`, không nằm trong repo.

---

## 8. Kết luận

- Container PAC đã được giải mã đầy đủ: **29 bản ghi, 16 ảnh, 13 lệnh xoá** (A).
- Ảnh kernel chứa **toàn bộ driver cần cho MasstelOS** ở dạng mã ARM đã biên dịch, kèm tên
  file nguồn (A).
- Thiếu ba loại dữ liệu để viết driver thật: **địa chỉ nạp, số chân, bảng lệnh khởi tạo** (C).
  Không có chỗ nào trong tài liệu này tự điền ba loại dữ liệu đó.
