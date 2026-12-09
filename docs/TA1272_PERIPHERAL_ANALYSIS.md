# TA-1272 — PHÂN TÍCH NGOẠI VI: ĐÈN NỀN, RTC, PIN, AUDIO, LƯU TRỮ, TIMER, UART, BT

Tài liệu nghiên cứu. Chỉ phân tích tĩnh. Không flash, không chạy mã, không sửa source MasstelOS.
Offset là **offset tương đối trong phân vùng**.

Quy ước: **A — đã xác minh** (chuỗi/mã trực tiếp trong PAC), **B — có căn cứ mạnh** (nhiều dấu
hiệu độc lập), **C — chưa xác minh**.

Nguyên tắc: **không một địa chỉ thanh ghi hay số chân GPIO nào được viết ra** trong tài liệu này.
Chỗ nào cần số đó, ghi rõ là thiếu.

---

## 0. Bảng tổng hợp

| Thành phần | Có trong firmware? | Module | Đủ để viết driver? | Mức |
|---|---|---|---|---|
| LCD backlight | Có | `lcd_backlight.c` | Không (thiếu loại + tham số thật) | A / C |
| Keypad backlight | Không tìm thấy riêng | — | Không | C |
| RTC | Có | `rtc_phy.c` | Gần đủ (thiếu thanh ghi + nguồn xung) | A / C |
| Pin + ADC | Có | `charge.c`, ADC layer, NV item `battery00/01` | Không (thiếu kênh ADC + ngưỡng %) | A / C |
| Sạc | Có | `charge.c` (máy trạng thái `CHGMNG`) | Không (thiếu ngưỡng thật) | A / C |
| Audio (codec/amp) | Có | `audio_hal.c`, `audio_api.c`, `apm_codec.c`, `layer1_audio.c` | Interface được, driver không | A / C |
| NAND nội bộ | Có | `FDL2` (NAND_FDL), XML `FlashTypeID 1` | Không (thiếu địa chỉ + tham số NAND) | A / C |
| eMMC | Chỉ đường test | chuỗi `EMMCDDRSIZE` trong `UserImg` | Không | C |
| Thẻ SD | Có | `Card_sdio`, `SDIO0_*`, FAT (`STAFfat_fattable_manager.c`) | Không (thiếu chân + chế độ) | B / C |
| Timer | Có | `timer_phy.c`, `timer_hal.c`, `mm_timer.c`, `sys_time.c` | Đủ để thiết kế (thiếu tần số) | A / C |
| UART | Có | `sio_uart.c`, `uart_sprd.c` | Đủ để thiết kế (thiếu chân + baud) | A / C |
| Bluetooth | Có | `bt_prod.c`, `hci_transport_uart.c` | Không (thiếu chip + stack) | B / C |
| Camera | Có mã, **không chứng minh có thiết bị** | `camera_mem.c`, `DCAM_CFG` | Không | B / C |
| Rung (vibrator) | Có mã | `AUDIO_GetVibrateHandle` | Không (thiếu chân) | B / C |
| FM radio | Có mã | `fm_common_func.c`, `FM_Init` | Không | B / C |
| USB | Có | `VCOM_usb_boot`, driver Windows `VID_1782` | Dùng để nạp/đọc, không phải driver của OS | A |

Ghi chú chung: `KernelImg` là **kernel Mocor dùng chung cho nhiều máy cùng họ chip**. Vì vậy
"có mã" **không** bằng "máy này có thiết bị". Ví dụ camera: `KernelImg` có 252 lần chuỗi
`CAMERA`, `camera_mem.c`, `DC 2M Camera No Memory` — nhưng Nokia 215 4G không có camera. Đây là
bằng chứng cho việc phải tách "mã có trong ảnh" khỏi "thiết bị có trên bo".

---

## 1. Đèn nền màn hình (A cho sự tồn tại, C cho tham số)

`KernelImg`, quanh `lcd_backlight.c` tại `+0x132DA0`:

| Offset | Chuỗi |
|---|---|
| `+0x132DA0` | `lcd_backlight.c` |
| `+0x132DB0` | `brightness <= 100` |
| `+0x132DC4` | `s_lcd_bl_info.type < LCD_BACKLIGHT_TYPE_MAX` |
| `+0x132DF4` | `LCD_SetBackLightBrightness: BackLight type %d, Brightness %d` |
| `+0x132E40` | `_LCD_GetBackLightType: addr 0x%x` |
| `+0x132E68` | `_LCD_GetBackLightType: type %d, param %d` |

Đọc được:
- Có hàm đặt độ sáng, **thang 0–100** (A).
- Đèn nền có **nhiều loại** (`LCD_BACKLIGHT_TYPE_MAX` > 1) và mỗi loại có **tham số** riêng (A).
- Loại và tham số **lấy từ cấu hình lúc chạy**: log in ra `addr 0x%x`, tức địa chỉ là **dữ liệu
  cấu hình**, không phải hằng số trong mã (A).

Chưa có (C): loại thật của TA-1272 (PWM? chân GPIO? thanh ghi?), địa chỉ đó bằng bao nhiêu,
tần số PWM, mức sáng mặc định.

Đèn nền bàn phím: **không tìm thấy** module/chuỗi riêng. Không kết luận là không có — chỉ là
chưa có bằng chứng (C).

## 2. RTC (A / C)

| Offset trong `KernelImg` | Chuỗi |
|---|---|
| `+0x7102F4` | `rtc_phy.c` |
| `+0x7102E4` | `Error rtc irq` |
| `+0x71031C` | `RTC_CheckIfRtcUpdating time out!` |
| `+0x710344` | `TB_NULL != time_ptr` |
| `+0x7106A8` | `RTC autotest wait.........` |
| `+0x7106C4` | `RTC autotest successfully` |
| `+0x7106E0` | `RTC autotest failed` |

Nghĩa: RTC **nằm trong SoC** (module `rtc_phy.c`, không phải chip I2C riêng — không có chuỗi
I2C/RTC ngoài). Có kiểm tra bit "đang cập nhật" và có autotest (A).

Chưa có: địa chỉ thanh ghi, nguồn xung (32 kHz nội/ngoại), cách đặt giờ ban đầu (C).

## 3. Pin, ADC và sạc (A / C)

| Nguồn | Bằng chứng |
|---|---|
| `KernelImg` `+0x010C10` | `charge.c`, `CHGMNG:CHR_CHARGE_START_IND`, `CHGMNG:CHR_CHARGE_FINISH`, `CHGMNG:CHGMNG_ChargeStartHandler`, `Charging voltage is larger than %d`, `Charging voltage is less than %d recharging` |
| `KernelImg` `+0x0461F8` | `ReadADC.( %x = %d)`, `SCI_NULL != adc_ptr` |
| `FDL` `+0x1D64` khu vực | `bat vol is %d`, `bat vol > 3.7v, close charge` (chỉ trong download mode) |
| `DeltaNV` | NV item `battery00`, `battery01` (16 byte đầu = `battery00`) |
| `UserImg` | màn hiệu chuẩn ADC: `MMIENG_SHOW_ADC_CALIBRATE_WIN_ID`, `GetAdcCalibrateInfoStr` |

Nghĩa: có **máy trạng thái sạc** với ngưỡng điện áp, có **ADC đọc điện áp pin**, và có **NV item
riêng cho pin** + màn hiệu chuẩn (A).

Chưa có (C): kênh ADC nào, hệ số chia áp, bảng %↔mV, ngưỡng OVP thật (các `%d` là biến), chân đo.

## 4. Audio (A / C)

Module trong `KernelImg`:

| Offset | File |
|---|---|
| `+0x273654` | `audio_hal.c` |
| `+0xA07124` | `audio_api.c` |
| `+0x2DD030` | `apm_codec.c` |
| `+0x112A64` | `layer1_audio.c` |
| `+0x2ADE30` | `aud_asp.c` |
| `+0x140654` | `audio_dai_vbc.c` |
| `+0x3E557C` | `layer1_audio_codec.c` |
| `+0x6E1E78` | `audio_nv_arm.c` |
| `+0x3A` vùng khác | `audio_nv_dsp.c` |

Trong `UserImg`: `audio_config.c`, `audio_output.c`, `audio_input.c`, `aud_decode.c`,
`Mmisrvaud_drv.c`, `autotest_audio.c`.

Chuỗi định tuyến tai nghe (rất hữu ích, A): `AUDMOD_SetDevMode: 3-pole headset,changed gsm ul: 0x%x`,
`AUDMOD_SetDevMode:4-pole headset gsm ul:0x%x`, `AUDMOD_SetDevMode set value: %d, %d, %d, %d, %d, %d, %d.`
→ có phân biệt tai nghe 3 cực / 4 cực và nhiều đường ra.

Nghĩa: toàn bộ chuỗi audio (codec + DSP + đường ra) có trong ảnh, kèm NV cấu hình âm lượng (A).
Chưa có: chip khuếch đại là gì, chân, mức âm lượng mặc định, định tuyến loa trong (C).

## 5. Lưu trữ

### 5.1 NAND nội bộ (A / C)

- XML scheme: `<FlashTypeID>1</FlashTypeID>` với chú thích trong file `1, means Nand Flash` (A).
- Bản ghi `FDL2` có `<Type>NAND_FDL</Type>`, mô tả `Second nand flash download image file` (A).
- `FDL2` chứa chuỗi `nand` / `NAND` (3 + 2 lần) (A).
- `UserImg` có `nand res`, `s_nand_mem_manager_id > 0` (B: tầng quản lý bộ nhớ NAND).
- Bản ghi `Erase FS` là lệnh xoá hệ thống file (A).

Chưa có: kích thước thật (128 MB chỉ là thông tin thương mại), số block/page, ECC, bảng phân
vùng thật trên chip (C). `<Base>` trong XML là id phân vùng, không phải địa chỉ.

### 5.2 eMMC (C)

`UserImg` có đúng một chuỗi `EMMCDDRSIZE` trong danh sách lệnh test. Không có module eMMC.
Kết hợp `FlashTypeID 1` ⇒ **thiết bị dùng NAND, không phải eMMC** (B). Không dùng `EMMCDDRSIZE`
làm bằng chứng có eMMC.

### 5.3 Thẻ SD (B / C)

`UserImg`: `[SCM: Card_sdio] Send ACMD41 timeout!!!`, `CARD is SDSC!`,
`SDIO0_LIGHT_TIMER`, `SDIO0_SYNC_MUTEX`, `MMISDCARD_FORMATTING_WIN_ID`, và
`STAFfat_fattable_manager.c` (FAT table manager).

Nghĩa: có đường thẻ SD qua SDIO0 và có FAT (B). Chưa có: chân, bus width (1/4 bit), tốc độ,
điện áp (C).

## 6. Timer (A / C)

`timer_phy.c` (`+0x1CBC`), `timer_hal.c` (`+0x6FF57C`), `mm_timer.c` (`+0x90AACC`),
`sys_time.c` (`+0xA457C4`). Có cả tầng HAL và tầng dịch vụ (A). Chưa có tần số tick, số timer
phần cứng, cách hiệu chỉnh (C).

## 7. UART (A / C)

`sio_uart.c` (`+0x008EEC`), `uart_sprd.c` (`+0x2A7820`); `FDL`, `BOOT0`, `BOOT1` đều có chuỗi
`UART`. Có cả log khởi động (`Platform Version: MOCOR_20A_MP_NQ2_W21.51.1_Release`, `KernelImg+0xB91DD7`)
(A). Chưa có: chân TX/RX, mức baud, cổng nào dùng cho log (C). Đây là **đường quan trọng nhất để
lấy dữ liệu thật** từ máy (xem master report §7).

## 8. Bluetooth (B / C)

`KernelImg`: `bt_prod.c` (`+0x952B24`); `UserImg`: `hci_transport_uart.c` (`+0x2DA944`), các chuỗi
`BT_`/`bt_` (520 + 716 lần ở `UserImg`). `MMIRes` có 90 chuỗi `bluetooth`.

Nghĩa: Bluetooth đi qua **UART** (HCI transport) và có cấu hình sản phẩm riêng (B). Chưa có:
chip BT nào, firmware controller, chân UART HCI (C). Bluetooth 5.0 là thông tin thương mại.

## 9. Camera, rung, FM radio

| Thành phần | Bằng chứng | Kết luận |
|---|---|---|
| Camera | `KernelImg`: `camera_mem.c` (`+0x13EA3D`), `DC 2M Camera No Memory`, `DCAM_CFG: polling dcam clock status`; `UserImg`: `CAMERAROLL_Task`; `MMIRes`: `IMAGE_MAINMENU_ICON_CAMERA` | Mã camera có trong kernel dùng chung. Nokia 215 4G **không có camera** (sách hướng dẫn HMD). Không kết luận có thiết bị. Mức B cho mã, C cho thiết bị |
| Rung | `UserImg`: `AUDIO_GetVibrateHandle!vibrateHandleID:0x%x`, `MMIENG_UITESTVIBRATE_WIN_ID`; `MMIRes`: `Vibrate then ring` | Có API rung trong MMI (B). Chưa có chân/motor (C) |
| FM radio | `KernelImg`: `fm_common_func.c` (`+0x841B14`), `FM_Init`, `FM_Init1: Fail to init FM!!`; `UserImg`: `MMIFM` | Có driver FM (B). Chưa có chân ăng-ten/tai nghe (C) |

## 10. USB (A)

`KernelImg`: `Enter VCOM_usb_boot`. Gói `SPD_Driver_R4.20.4201.zip` cài driver Windows cho
`VID_1782` (`sprdadb.sys`, `sprdvcom.sys`, `sprdvmdm.sys`). Đây là đường PC ↔ máy để nạp và để
chạy autotest/diag (A).

## 11. Tổng hợp: cái gì cần thêm để viết driver thật

| Driver | Còn thiếu | Cách lấy |
|---|---|---|
| Backlight | loại + addr + tham số | disassemble `lcd_backlight.c` sau khi có địa chỉ nạp, hoặc đọc NV cấu hình |
| RTC | địa chỉ thanh ghi, nguồn 32 kHz | disassemble `rtc_phy.c`; hoặc đo |
| Pin | kênh ADC, hệ số, bảng % | disassemble `charge.c`/ADC layer; đọc NV `battery00/01` bằng tool NV |
| Audio | chip amp, chân, mức | disassemble `audio_hal.c`; đo |
| NAND | địa chỉ base, block/page, ECC | disassemble `FDL2` (nhỏ, 75 KB, dễ đọc hơn kernel) |
| SD | chân, bus width | disassemble `Card_sdio`; đo |
| Timer | tần số | đọc thanh vòng lặp hoặc đo |
| UART | chân, baud | đo chân, hoặc disassemble `uart_sprd.c` |

Hai nguồn dữ liệu **không cần disassemble**: (1) log UART lúc boot trên máy thật, (2) công cụ
NV để đọc/ghi item cấu hình (`battery00`, `hw_ver00…09`). Cả hai cần máy thật và sự đồng ý của
người dùng; không thuộc phạm vi nghiên cứu tĩnh này.

## 12. Trạng thái HDCM tương ứng (đề xuất, không sửa code)

| Thiết bị | Trạng thái đúng hôm nay | Vì sao |
|---|---|---|
| `MOS_DEV_LCD`, `MOS_DEV_BACKLIGHT`, `MOS_DEV_KEYPAD`, `MOS_DEV_NAND`, `MOS_DEV_RTC`, `MOS_DEV_BATTERY`, `MOS_DEV_AUDIO`, `MOS_DEV_UART`, `MOS_DEV_TIMER` | `MOS_HW_DRIVER_MISSING` | Có thiết bị + có bằng chứng trong firmware, **chưa có driver trong bản dựng MasstelOS** |
| `MOS_DEV_CAMERA` | `MOS_HW_UNAVAILABLE` | Sách hướng dẫn HMD: máy không camera |
| `MOS_DEV_BT` | `MOS_HW_DRIVER_MISSING` nhưng **không hứa**: stack nằm trong firmware gốc | `TA1272_FIRMWARE_RESEARCH_MASTER_REPORT.md` §12 |
| `MOS_DEV_SDCARD` | `MOS_HW_DRIVER_MISSING` | Có đường SDIO + FAT trong firmware |

Không mục nào được đặt `AVAILABLE`: chưa khởi tạo thành công trên máy thật.
