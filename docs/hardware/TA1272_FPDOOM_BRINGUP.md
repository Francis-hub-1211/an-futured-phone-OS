# TA-1272: màn hình, đèn nền, bàn phím theo fpdoom, và cách nạp OS vào máy

Ngày: 2026-12-18. Nguồn chính: **fpdoom** của Ilya Kurdyukov
(<https://github.com/ilyakurdyukov/fpdoom>), thư mục `ums9117/`, và
**spreadtrum_flash** (<https://github.com/ilyakurdyukov/spreadtrum_flash>).
Cả hai dự án phát hành vào **public domain** (Unlicense). Mã trong repo này
viết lại cho các seam driver của OS (`mos_lcd_bus`, `mos_kpd_backend`). Địa
chỉ thanh ghi và trình tự lệnh là của fpdoom, và đã ghi nguồn ở đầu từng tệp.

## 1. Trạng thái

| Phần | RESEARCHED | CODE | BUILD | HOST TESTED | DEVICE VERIFIED |
|---|---|---|---|---|---|
| Đọc ID màn hình, bảng khởi tạo GC9305, MADCTL, cửa sổ (`lcd_dcs.c`, `lcd_gc9305.c`) | ✅ | ✅ | ✅ | ✅ (mock panel) | ❌ |
| Bus SPI1 của T117 tới màn hình (`t117_hw.c`) | ✅ | ✅ | ✅ | — (chỉ chạy trên chip) | ❌ |
| Đèn nền qua PMIC (ADI) | ✅ | ✅ | ✅ | — | ❌ |
| Bàn phím: bộ điều khiển quét của chip, dưới driver `mos_kpd` | ✅ | ✅ | ✅ | — | ❌ |
| Bộ đếm hệ thống 1 ms (`0x4023000c`) | ✅ | ✅ | ✅ | — | ❌ |
| Cấu hình chân từ pinmap của chính máy | ✅ | ✅ | ✅ | — | ❌ |
| Trạng thái CPU lúc khởi động (MMU/D-cache tắt, I-cache bật, SYS mode) | ✅ | ✅ | ✅ | — | ❌ |

Chỉ ghi DEVICE VERIFIED khi đã nạp vào máy thật và thấy màn hình sáng đúng.

## 2. Bằng chứng cho từng giá trị riêng của máy

| Giá trị | Nguồn | Mức |
|---|---|---|
| Màn hình là GC9305, ID `0x009305` | fphelper_t117 trên KernelImg trong PAC của máy: `LCD, id = 0x009305` (bảng LCD duy nhất) | CONFIRMED (firmware) |
| Màn hình nối qua SPI1 | fphelper_t117: `LCD pins = 0x0 ... guess: SPI1 display`. Đây cũng là phép thử fpdoom làm lúc chạy | STRONGLY_SUPPORTED |
| Bảng khởi tạo GC9305, SPI 48 MHz, spi_mode 1, MADCTL `0x48` | fpdoom `lcd_config.h`, mục "Nokia 225 4G (TA-1276)". Máy anh em cùng chip UMS9117, cùng màn hình | STRONGLY_SUPPORTED |
| Dòng đèn nền `0x16` cho cả 4 kênh | fpdoom, Nokia 225 4G: `--bl_extra rgbw=0x16` | INFERRED |
| Bàn phím 4×5 | fphelper_t117 trích `keymap.bin` khớp từng ô với `ta1272_hw_extracted.h` (repo tự phân tích trước đó) | CONFIRMED (2 nguồn) |
| Địa chỉ thanh ghi của chip (SPI1 `0x70b00000`, LCM `0x20a00000`, keypad `0x40250000`, ADI `0x40600000`, timer `0x4023000c`) | fpdoom, đã chạy trên nhiều máy UMS9117 | STRONGLY_SUPPORTED cho chip |

Driver chỉ gửi bảng GC9305 khi màn hình trả đúng ID `0x009305`
(`mos_lcd_init_seq`, tham số `want_id`). Màn hình khác sẽ bị từ chối, không bị
ghi lệnh lạ.

## 3. Cách nạp vào máy (chỉ nạp vào RAM, không ghi flash)

Cách này giống fpdoom. Payload được tải vào RAM qua chế độ download có sẵn
trong BootROM. Firmware trong flash không bị đụng tới. Rút cáp hoặc tháo pin là
máy trở lại bình thường.

1. **Công cụ**
   - Build `spd_dump` từ spreadtrum_flash theo README của dự án đó.
   - Build `t117_fdl1.bin` từ thư mục `t117_fdl` của cùng repo. Theo README
     của fpdoom, FDL1 cho T117 có địa chỉ nạp khác với FDL gốc trong PAC.
2. **Lấy pinmap từ firmware của chính máy.** pinmap là dữ liệu của nhà sản
   xuất, nên không có trong repo.
   - Lấy `26_KernelImg_EXEC_KERNEL_IMAGE.bin` từ PAC, hoặc đọc kernel từ máy
     theo hướng dẫn của fpdoom.
   - Chạy `./fphelper_t117 kernel.bin unpack`. Lệnh này tạo `pinmap.bin` và
     `keymap.bin`.
3. **Build kèm pinmap**
   ```
   PINMAP=/đường/dẫn/pinmap.bin ./build.sh
   ```
   Kiểm tra log có dòng `build/t117_pinmap.c: 288 pin setting(s)` (288 là số
   dòng của TA-1272).
4. **Vào chế độ download.**
   - Tắt máy.
   - Giữ **phím mềm trái**: theo firmware, phím khởi động là `LSOFT`, mã
     `0x08`.
   - Cắm cáp USB.
5. **Nạp và chạy**
   ```
   ./spd_dump fdl t117_fdl1.bin 0x6200 fdl build/masstelos.dhtb 0x80100000
   ```
   `masstelos.dhtb` có header DHTB như ảnh của fpdoom. Code nằm ở `+0x200`
   (`0x80100200`).

**Kết quả mong đợi nếu mọi thứ đúng:**
- Màn hình sáng.
- Splash rồi màn hình chính hiện ra.
- Bàn phím điều khiển được menu.

**Nếu sai, cách đọc triệu chứng:**

| Triệu chứng | Khả năng |
|---|---|
| Màn hình tối hẳn | Không đọc được ID: bus, chân hoặc reset. Log nằm trong RAM (`g_log_ring`), chưa có UART. |
| Sáng nhưng hình lật hoặc sai màu | MADCTL `0x48` không đúng cho máy này |
| Hình đúng nhưng quá tối hoặc quá chói | Dòng đèn nền `0x16` không đúng |
| Hình đúng nhưng phím không ăn | Mặt nạ hàng/cột hoặc thứ tự hàng/cột của sự kiện phím |

## 4. Chưa có

- **Âm thanh:** fpdoom cũng không có cho T117.
- **Đọc % pin.**
- **Thẻ nhớ:** fpdoom có `sdio.c` và `microfat`, nhưng chưa ghép vào OS.
- **UART:** log chỉ nằm trong RAM.
- **Cập nhật màn hình nhanh qua LCDC/DMA:** hiện đẩy từng byte qua SPI, nên
  chậm, ước chừng vài trăm ms mỗi khung toàn màn hình. fpdoom dùng LCDC để
  đẩy cả khung; đó là bước tối ưu sau khi màn hình đã sáng.
