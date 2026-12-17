# TA-1272 — Nghiên cứu & triển khai driver (LCD + Keypad)

Thiết bị: Nokia 215 4G TA-1272 · SoC Unisoc UMS9117 (T117) · Cortex-A7 1 GHz ·
màn hình 240×320.

Tài liệu này ghi lại việc nghiên cứu **và** triển khai driver LCD và keypad cho
Francis's OS. Nguồn phần cứng là phân tích tĩnh firmware gốc (xem
`TA1272_FIRMWARE_FINDINGS.md`, `../TA1272_LCD_GC9305_ANALYSIS.md`). **Không có số
liệu nào ở đây được xác minh trên máy thật.**

## 0. Mức độ hoàn thành (tóm tắt)

| Thành phần | RESEARCHED | CODE | BUILD | HOST TESTED | OS INTEGRATED | DEVICE VERIFIED |
| --- | :---: | :---: | :---: | :---: | :---: | :---: |
| Driver LCD (DCS/SPI) | ✅ | ✅ | ✅ | ✅ | ✅¹ | ❌ |
| Driver keypad (ma trận) | ✅ | ✅ | ✅ | ✅ | ✅¹ | ❌ |
| Backend bus SPI thật | ✅ | ❌ | — | — | — | ❌ |
| Backend quét ma trận thật | ✅ | ❌ | — | — | — | ❌ |

¹ OS INTEGRATED được chứng minh bằng `build/driver_sim` (backend **giả**): OS chạy
qua đúng driver thật. Trên máy thật chưa có backend bus nên LCD và KEYPAD dừng ở
`INITIALIZATION_FAILED / NO_CHANNEL` — đó là trạng thái đúng, không phải lỗi.

## 1. Nguồn tham khảo

- `docs/hardware/TA1272_FIRMWARE_FINDINGS.md` — keymap, base thanh ghi, panel.
- `docs/TA1272_LCD_GC9305_ANALYSIS.md` — bằng chứng GC9305 + SPI (mức A).
- `src/board/ta1272_hw_extracted.h` — các hằng số đã trích, kèm mức bằng chứng.
- GSMArena / Wikipedia — 64 MB RAM, Cortex-A7 1 GHz (CONFIRMED).
- Chuẩn MIPI DCS công khai — tập lệnh `0x2A/0x2B/0x2C/0x36/0x3A…` (giống nhau
  trên GC930x, ST7789, ILI9341).
- `ilyakurdyukov/fpdoom` — tham chiếu cho port chạy trên cùng dòng UMS9117.

## 2. Thông tin phần cứng đã xác minh (mức bằng chứng)

| Hạng mục | Giá trị | Mức |
| --- | --- | --- |
| Chip panel | GC9305 (họ DCS, panel SPI) | STRONGLY_SUPPORTED |
| Không có panel khác trong firmware | GC9306/ST7789/ILI9341 = 0 lần | CONFIRMED |
| Giao tiếp panel | SPI 4 dây, CS và CD riêng | STRONGLY_SUPPORTED |
| Kích thước panel | 240×320 | CONFIRMED |
| LCDC base | `0x20800000` | STRONGLY_SUPPORTED |
| PINCTRL / PINMUX base | `0x20300000` / `0x402A0000` | STRONGLY_SUPPORTED |
| Ma trận phím | 4 hàng × 5 cột, keymap đã biết | STRONGLY_SUPPORTED |
| Phím boot/download | LSOFT (0x08) | STRONGLY_SUPPORTED |
| **Bảng lệnh khởi tạo panel (gamma/power)** | **Chưa trích được** | UNKNOWN |
| **Chân CS/CD/RESET, chỉ số SPI bus, CPOL/CPHA** | **Chưa có** | UNKNOWN |
| **Base thanh ghi bộ điều khiển KPD** | **Chưa có** | UNKNOWN |

Hệ quả thiết kế: firmware gốc **dò** panel rồi **đọc ID qua SPI** để xác nhận, nên
driver không được giả định panel là GC9305 — nó phải đọc ID và từ chối khi bus
trả về toàn `0x00`/`0xFF`. Driver hiện tại làm đúng điều này.

## 3. Kiến trúc driver

Tách đôi để test được không cần máy: phần **logic** thuần, phần **bus** là một
seam (điểm cắm) mà backend thanh ghi thật sẽ hiện thực sau. Đây chính là tầng HAL
mà đề bài yêu cầu — `spi_hal.c`/`spi_phy_v5.c` trong firmware gốc là bản tham
chiếu cho backend tương lai.

```
          mos_fb (RAM)                     scan ma trận
              │                                  │
   ta1272_lcd_present                    ta1272_key_poll
              │  (src/board/ta1272_drivers.c)    │
        mos_lcd_flush                      mos_kpd_scan
      (src/drivers/lcd_dcs.c)         (src/drivers/kpd_matrix.c)
              │                                  │
         mos_lcd_bus  ◄── seam HAL ──►   mos_kpd_backend
              │                                  │
   [máy thật: backend SPI]          [máy thật: backend KPD]
        base SPI UNKNOWN                base KPD UNKNOWN
   [host/sim: panel GRAM giả]        [host/sim: ma trận giả]
```

- `mos_lcd_bus`: `cmd` (D/C thấp), `data` (D/C cao), `read`, `reset`, `delay_ms`.
  Driver chỉ gửi lệnh DCS chuẩn: SLPOUT → COLMOD 16-bit → MADCTL → NORON → DISPON,
  đọc RDDID, và flush bằng CASET/RASET/RAMWR, pixel RGB565 big-endian.
- `mos_kpd_backend`: `read(rows[])` trả mỗi hàng một byte, bit c = cột c đang nhấn.
  Driver chống dội (3 lần quét giống nhau), tạo sự kiện DOWN/UP/REPEAT, và ánh xạ
  mã Unisoc → `MOS_KEY_*`.

### Ánh xạ phím (quyết định của OS)

| Mã Unisoc | Phím OS | Ghi chú |
| --- | --- | --- |
| 0x01 DIAL | `MOS_KEY_OK` | keymap gốc không có mã phím giữa; phím gọi làm Select |
| 0x04–0x07 | UP/DOWN/LEFT/RIGHT | |
| 0x08 LSOFT | `MOS_KEY_SOFT_LEFT` | |
| 0x09 RSOFT | `MOS_KEY_SOFT_RIGHT` | phím Back của shell |
| 0x30–0x39 | `MOS_KEY_0`…`9` | |
| 0x23 / 0x2A | HASH / STAR | |

`MOS_KEY_BACK` không có ô ma trận riêng — RSOFT đảm nhận vai trò Back ở tầng shell.

## 4. Các file đã tạo / chỉnh sửa

Tạo mới:
- `src/include/mos_lcd.h`, `src/drivers/lcd_dcs.c` — driver panel DCS/SPI.
- `src/include/mos_kpd.h`, `src/drivers/kpd_matrix.c` — driver keypad ma trận.
- `src/include/mos_ta1272.h`, `src/board/ta1272_drivers.c` — lớp glue board.
- `tools/driver_sim.c` — mô phỏng end-to-end với backend giả.

Chỉnh sửa:
- `src/board/board_ta1272.c` — LCD và KEYPAD chuyển sang `EV_PRESENT` + hook init.
- `src/platform/arm/arm_main.c` — `panel_present`/`key_poll` đi qua driver thật.
- `build.sh` — thêm 3 file nguồn driver + build/chạy `driver_sim`.
- `tests/test_main.c` — bộ test driver LCD, keypad và glue.

## 5. Kết quả build và test

`./build.sh` xanh (clang + lld):

- `mostest`: **986 checks, 0 failure** (gồm test driver: giải mã keymap, chống dội,
  REPEAT, hàng đợi sự kiện; init LCD, flush toàn/một phần/cắt mép, sleep, RDDID,
  lỗi bus; glue `ta1272_*`).
- `mcrtest`: 1804 · `mcrpacktest`: 46 · tất cả 0 failure.
- Ảnh ARM `masstelos.dhtb` build được.

`build/driver_sim --image games.img --keys down,ok`:

```
LCD    : READY (id 0x009305)
KEYPAD : READY
cap DISPLAY=READY KEYPAD=READY
taps via matrix=2, present rc=0, RAMWR pixels=76800, frames=1
GRAM vs framebuffer mismatches=0 (0 = exact)
```

Nghĩa là: 2 phím đi qua đúng driver ma trận → shell; một khung shell đi qua đúng
driver LCD → GRAM 240×320; GRAM **khớp từng pixel** với framebuffer (đường truyền
không mất mát). Ảnh: `build/driver_sim.png`.

## 6. Lỗi đã sửa trong phiên này

- `driver_sim` thiếu định nghĩa `mos_plat` (hook nền tảng) → lỗi link. Đã thêm một
  platform host tối giản.
- LCD kẹt ở `INITIALIZING`: tầng HW chặn một display đạt `AVAILABLE` nếu nền tảng
  không có hook `panel_present` (hàm `can_reach` trong `mos_hw.c`). Đã gọi
  `mos_hw_note_platform` trước `mos_hw_init` trong `driver_sim`.

## 7. Vấn đề còn tồn tại (chặn DEVICE VERIFIED)

1. **Base thanh ghi SPI** của UMS9117 chưa biết → chưa viết được backend SPI thật.
   Cần dump firmware (vùng `lcd_if_spi.c` / `spi_hal.c`) hoặc đo trên máy.
2. **Base bộ điều khiển KPD** chưa biết → chưa viết được backend quét thật.
3. **Bảng lệnh khởi tạo panel** (gamma/power của nhà sản xuất) chưa trích được.
   Panel có thể hiện màu sai sau `mos_lcd_init` cho tới khi phục hồi được bảng này.
   Không được đoán bảng này theo mẫu GC9305 quen thuộc.
4. **MADCTL**: đang dùng `0x00` (gốc trên-trái, RGB). Panel thật có thể lắp xoay
   hoặc BGR — chỉ biết khi nhìn trên máy.

## 8. Các bước tiếp theo

1. Trích base SPI và cấu hình chân từ dump; hiện thực `mos_lcd_bus` bằng thanh ghi
   thật trong một file `src/platform/arm/arm_spi.c`, gắn bằng `ta1272_attach_lcd_bus`.
2. Trích base KPD; hiện thực `mos_kpd_backend` thật, gắn bằng `ta1272_attach_kpd_backend`.
3. Phục hồi bảng lệnh khởi tạo GC9305 từ hàm `GC9305_Init` trong firmware.
4. Chạy trên máy qua nạp RAM (FDL); đối chiếu ID đọc được với `0x9305`, kiểm màu,
   hướng, và độ trễ flush. Chỉ khi đó mới nâng lên DEVICE VERIFIED.
