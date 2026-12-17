# TA-1272 / UMS9117 — phát hiện từ firmware gốc

Nguồn: bản `.PAC` do người dùng cung cấp (ResearchDownload, product `UMS9117`,
version `TA-1172_17.00.17.00_EI`, cấu hình `ums9117_240X320BAR_64MB`).

> Lưu ý: nhãn trong firmware ghi **TA-1172**, không phải TA-1272. Cùng SoC
> (UMS9117), cùng màn 240×320, cùng 64 MB RAM, nên các địa chỉ SoC và panel
> dùng chung được. Nhưng đây là bản build cho TA-1172 — ghi lại cho trung thực.

Mọi thứ dưới đây lấy từ phân tích tĩnh bản dump. **Chưa có gì được DEVICE
VERIFIED.** Mức bằng chứng ghi theo từng mục.

## 1. Bản đồ phân vùng (PAC, 29 mục)

FDL1, FDL2, BOOT0 (SPL), BOOT1 (uboot), UserImg (EXEC_USER_IMAGE, 12.4 MB),
KernelImg (EXEC_KERNEL_IMAGE, 12.8 MB), MMIRes, các DSP (GSM/LTE), CM4CODE, NV,
APN... FDL1 nạp ở 0x6200, FDL2 ở 0x80100000 (chuẩn UMS9117).

## 2. Secure boot / chữ ký  —  [CONFIRMED: có ký; UNKNOWN: có bắt buộc?]

- Mỗi tầng boot (FDL1/FDL2/BOOT0/BOOT1) bọc trong header **DHTB** (512 byte),
  theo sau là code, rồi **692 byte certificate**.
- Certificate là **RSA-2048 thật** (số mũ 0x10001, modulus + chữ ký đầy đủ).
  Chuỗi xác minh: FDL1→FDL2, BOOT0→BOOT1, BOOT1→kernel
  ("verify boot1", "verify kernel", "content cert hash verify fail").
- Ô hash trong header DHTB để trống (0), chữ ký thật nằm ở cert 692 byte.
- **Việc có bắt buộc kiểm chữ ký hay không nằm ở bit efuse trong chip — KHÔNG
  đọc được từ file, chỉ đọc được từ máy thật** (spd_dump). Firmware được ký
  trong cả hai trường hợp.
- Lối thoát nếu efuse đã đốt: CVE-2022-38694 (lỗ hổng BootROM, chạy trước khi
  kiểm chữ ký). fpdoom/WeaverOS/OpenFeatureOS đã chạy code chưa ký trên UMS9117.

## 3. Địa chỉ nạp (base)  —  [CONFIRMED]

- KernelImg base VA = **0x80E65E00** (khớp vector reset, entry 0x80E661F8).
  Suy ra từ init_table (ps_addr). Dùng để quy đổi VA ↔ file offset.

## 4. Thanh ghi SoC  —  [STRONGLY_SUPPORTED: từ chuỗi debug & bảng pinmap]

| Khối | Base | Bằng chứng |
|---|---|---|
| LCDC (display controller) | **0x20800000** | chuỗi debug `LCDC: [0x20800110]`, regs 0x110–0x11c |
| Pin controller (pinctrl)  | **0x20300000** | chuỗi debug `0x203000c0..0x203000d8` |
| Pin-mux (SPI/LCD pins)    | **0x402A0000** | bảng pinmap; LCD pins tại 0x402A00B8+ |

Keypad controller (KPD) register base: **UNKNOWN** — driver là `kpd_phy.c`,
dạng ma trận, nhưng base thanh ghi là hằng số biên dịch, chưa định vị.

## 5. Màn hình LCD  —  [STRONGLY_SUPPORTED]

- Controller ID = **0x9305** (họ GC9305), panel **SPI**.
- Kích thước từ descriptor panel: **width=0xF0=240, height=0x140=320**.
- Bảng pinmap cho thấy các ô SPI0 (0x402A00B8..C8) = 0 → panel nhiều khả năng
  trên **SPI1** (theo quy ước fphelper). Cần xác nhận trên máy.
- Driver trong KernelImg: `lcd_if_spi.c`, `lcd_task.c`, `lcd_ctrl_common.c`,
  đọc ID bằng `_LCM_ReadID`.

## 6. Bàn phím — keymap đầy đủ  —  [STRONGLY_SUPPORTED]

- **Phím boot (giữ khi bật nguồn để vào download mode) = LSOFT** (phím mềm
  trái), mã 0x08.
- Ma trận quét **4 hàng × 5 cột** (stride 8 cột trong bộ nhớ). File nhị phân:
  `ta1272_keymap.bin` (128 byte, VA 0x8195C0EC).

```
         col0    col1    col2    col3    col4
 row0:  LSOFT    DIAL    UP      1       LEFT
 row1:  #        3       RSOFT   9       6
 row2:  0        2       RIGHT   8       5
 row3:  *        (none)  DOWN    7       4
```

Mã phím (Unisoc): DIAL=0x01 UP=0x04 DOWN=0x05 LEFT=0x06 RIGHT=0x07 LSOFT=0x08
RSOFT=0x09 #=0x23 *=0x2A 0..9 = 0x30..0x39.

## 7. Phương pháp

Phân tích tĩnh bằng trình tự viết riêng (port thuật toán fphelper_t117 sang
Python): parse PAC → tách tầng boot → đọc cert DHTB/RSA → tìm init_table trong
KernelImg → giải nén segment (sprd lzdec2/3) → đọc fat_config → trích keymap,
danh sách LCD, base address. Không build/chạy binary bên thứ ba.
