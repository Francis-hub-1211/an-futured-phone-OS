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
| Chỉ gửi vùng thay đổi, bỏ qua khung không đổi (`ta1272_drivers.c`) | — | ✅ | ✅ | ✅ | ❌ |
| Làm mới cả khung bằng LCDC/DMA (`t117_lcdc_init`, `t117_lcd_refresh`) | ✅ | ✅ | ✅ | — (chỉ chạy trên chip; đường dự phòng đã test trên host) | ❌ |

Chỉ ghi DEVICE VERIFIED khi đã nạp vào máy thật và thấy màn hình sáng đúng.

## 2. Bằng chứng cho từng giá trị riêng của máy

| Giá trị | Nguồn | Mức |
|---|---|---|
| Màn hình là GC9305, ID `0x009305` | fphelper_t117 trên KernelImg trong PAC của máy: `LCD, id = 0x009305` (bảng LCD duy nhất) | CONFIRMED (firmware) |
| Màn hình nối qua SPI1 | fphelper_t117: `LCD pins = 0x0 ... guess: SPI1 display`. Đây cũng là phép thử fpdoom làm lúc chạy | STRONGLY_SUPPORTED |
| Bảng khởi tạo GC9305, SPI 48 MHz, spi_mode 1, MADCTL `0x48` | fpdoom `lcd_config.h`, mục "Nokia 225 4G (TA-1276)". Máy anh em cùng chip UMS9117, cùng màn hình | STRONGLY_SUPPORTED |
| Dòng đèn nền `0x16` cho cả 4 kênh | fpdoom README: Nokia 215 4G (TA-1278) và Nokia 225 4G dùng `--bl_extra rgbw=0x16`. Máy TA-1278 có cùng bảng chân với máy này (dòng dưới) | STRONGLY_SUPPORTED |
| Bo mạch đi dây giống TA-1278 (Nokia 215 4G) và TA-1276 (Nokia 225 4G) | `pinmap.bin` và `keymap.bin` trích từ máy này trùng từng byte với `maps/nokia_ta1278/` và `maps/nokia_ta1276/` của FP-Toys/FP_Win95 (commit `0c9e60c`). SHA-256 bắt đầu bằng `51c7b81fb19772ae` (pinmap) và `58a59b9f231039f9` (keymap). Chỉ so sánh, không đưa file vào repo | CONFIRMED (so từng byte) |
| Bàn phím 4×5 | fphelper_t117 trích `keymap.bin` khớp từng ô với `ta1272_hw_extracted.h` (repo tự phân tích trước đó) | CONFIRMED (2 nguồn) |
| Địa chỉ thanh ghi của chip (SPI1 `0x70b00000`, LCM `0x20a00000`, keypad `0x40250000`, ADI `0x40600000`, timer `0x4023000c`) | fpdoom, đã chạy trên nhiều máy UMS9117 | STRONGLY_SUPPORTED cho chip |

Driver chỉ gửi bảng GC9305 khi màn hình trả đúng ID `0x009305`
(`mos_lcd_init_seq`, tham số `want_id`). Màn hình khác sẽ bị từ chối, không bị
ghi lệnh lạ.

### Nokia 215 4G bản 2024 khác máy này

Theo FP-Toys/FP_Win95 (`src/README_port.md`), Nokia 215 4G bản 2024:
- Màn hình có ID `0x8181b3`, được chạy như ST7789P3 (`--lcd 0x8888b6`).
- Dùng pinmap/keymap của TA-1618.
- Đèn nền `rgbw=0x14`.
- Phím khởi động là `*`.

Máy TA-1272 này có màn hình `0x009305` (GC9305), nên là bản cũ, đúng với
những gì bản nạp đang làm. Nếu nạp bản nạp này vào máy bản 2024, driver sẽ
đọc ra ID khác và không gửi bảng khởi tạo (màn hình tối), chứ không gửi nhầm.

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
- **Đọc % pin:** đã có code (`docs/hardware/TA1272_BATTERY.md`), chưa kiểm trên máy.
- **Thẻ nhớ:** fpdoom có `sdio.c` và `microfat`, nhưng chưa ghép vào OS.
- **UART:** log chỉ nằm trong RAM.
- **LCDC chỉ làm mới một vùng:** hiện LCDC luôn gửi cả khung, khoảng 26 ms ở
  48 MHz theo tính toán, chưa đo. Vùng thay đổi chỉ được dùng để bỏ qua khung
  không đổi, và cho đường gửi từng byte.

## 5. Cập nhật màn hình

Hai lớp, theo thứ tự:

1. **Bỏ qua khung không đổi.** Board giữ một bản sao của khung đang hiện trên
   màn hình. Khung giống hệt thì không gửi gì.
2. **Khung có thay đổi:**
   - Nếu LCDC đã sẵn sàng: LCDC đọc cả khung RGB565 từ RAM và tự đẩy vào FIFO
     của SPI1, CPU chỉ ra lệnh bắt đầu rồi chạy tiếp. Lần gọi sau chờ khung
     trước xong (tối đa 100 ms) rồi mới bắt đầu khung mới. Trước mỗi khung gửi
     lại lệnh Memory Write (`0x2C`), như `page_reset` của fpdoom với
     `spi_mode 1`.
   - Nếu không: chỉ gửi hình chữ nhật bao vùng thay đổi qua đường gửi từng
     byte.

Theo fpdoom (`ums9117/syscode.c`: `lcdc_init`, `sys_start_refresh`,
`sys_wait_refresh`; `lcd_spi.h`: `spi_refresh_init`, `spi_refresh_next`).
Vị trí các thanh ghi LCDC và SPI được kiểm lúc biên dịch.

Khác fpdoom:
- Mọi vòng chờ có giới hạn thời gian.
- Lúc khởi động, LCDC phải chạy xong một khung thử. Không xong thì log
  `lcd: LCDC refresh failed, byte path` và dùng đường gửi từng byte.
- Nếu LCDC hỏng giữa chừng, board chuyển hẳn sang đường gửi từng byte và gửi
  lại cả khung.
- Lệnh gửi cho màn hình qua đường byte (ví dụ ngủ/thức) trước tiên chờ khung
  DMA đang chạy xong, rồi đưa SPI1 về khung 8 bit.

Chưa xác nhận trên máy. Dấu hiệu nếu sai:

| Triệu chứng | Khả năng |
|---|---|
| Log `LCDC refresh failed` | LCDC không chạy xong khung thử: nguồn/clock của LCDC hoặc cấu hình capture |
| Hình lệch, sọc hoặc sai màu chỉ khi LCDC bật | Định dạng ảnh (5), thứ tự byte (2) hoặc độ dài kênh 17 bit |
| Hình bị xé khi chuyển cảnh | Khung được vẽ tiếp trong lúc DMA còn đọc; cần hai bộ đệm khung |

### Xem trước trên trình giả lập web

Chế độ "Nokia 215 4G" của `build/francis-os.html` dùng cùng mô hình
(`mos_lcd_send_us`) cho cả giao diện OS lẫn game:
- Khung không đổi thì không gửi.
- Nút chọn đường gửi: LCDC/DMA (~29 ms mỗi khung) hoặc gửi từng byte vùng
  thay đổi (2 µs mỗi byte, ước tính).
- Trình duyệt chỉ vẽ ở nhịp 60 Hz, nên trên trang giả lập trần DMA hiện ra
  là 30 khung/giây, trong khi mô hình cho ~34.

Đo bằng harness Node, 5 giây, mỗi nhịp đổi hình một lần: không giới hạn
60 khung/giây, LCDC/DMA 30, gửi từng byte 11.

## 6. Phím nguồn và màn hình Chẩn đoán

Phím nguồn (phím đỏ) được đọc qua bộ EIC của PMIC: mức đã lọc nhiễu của đầu
vào 1 ở `0x40608280`, mức thấp là đang bấm. Cách bật làm đúng như
`eic_enable` của fpdoom (public domain). Mức bằng chứng: RESEARCHED, chưa
DEVICE VERIFIED.

- Bấm nhanh: về màn hình chính từ bất kỳ đâu trong shell. Pop-up được đóng,
  việc tải game bị huỷ, Cài đặt được lưu.
- Giữ 1,5 giây: mở màn hình **Chẩn đoán**. Back quay lại màn hình trước đó.

Màn hình Chẩn đoán trên máy hiện:
- Phiên bản và thời gian đã chạy.
- Mã màn hình, đã khởi tạo hay chưa, số lỗi bus.
- Đường gửi hình (LCDC/DMA hay từng byte), số khung đã gửi và bỏ qua.
- Pin (mV, %, đang sạc hay không) hoặc lý do chưa đọc được; hệ số hiệu chuẩn.
- Phím nguồn đang bấm hay nhả.
- Toàn bộ log trong RAM, dòng mới nhất ở cuối. Phím mềm trái nhảy xuống cuối.

### Lần nạp thử đầu tiên: nên chụp gì

1. Màn hình có sáng không, hình có đúng màu, đúng chiều không.
2. Các phím trong menu có ăn không.
3. Giữ phím nguồn 1,5 giây, chụp màn hình Chẩn đoán. Bấm phím mềm trái để
   xuống cuối log, chụp thêm một tấm.
4. Rút cáp USB, đợi 30 giây, mở lại Chẩn đoán và xem dòng "Pin".

Nếu phím nguồn không ăn (EIC không trả lời), vẫn còn cách khác: có thể đổi
sang mở Chẩn đoán bằng tổ hợp phím thường. Ghi lại triệu chứng.

## 7. Đèn pin

| Dữ kiện | Nguồn | Mức |
|---|---|---|
| Máy có đèn pin | Hướng dẫn sử dụng HMD cho TA-1272/TA-1264/TA-1284/TA-1281/TA-1278/TA-1280, mục "Keys and parts": "Flashlight" | CONFIRMED |
| Firmware có điều khiển đèn | Chuỗi `FLASHLIGHT open!!!` / `FLASHLIGHT close!!!` và `GPIO_SetFlashLight` trong firmware của máy | RESEARCHED |
| Đèn nối vào nguồn dòng của PMIC SC2720 ở offset `0xdf4` (bit 15 bật, bit 3:0 mức 0–15) | Nokia-2660-RE `docs/flashlight.md` (UMS9117 + SC2720, đã thử trên máy 2660). Chỉ đọc lấy dữ kiện | INFERRED cho TA-1272 |

Firmware của máy này cũng in đúng hai chuỗi như máy 2660, nhưng tên hàm
`GPIO_SetFlashLight` gợi ý có thể đèn nối qua một chân GPIO. Nếu bật trong ứng
dụng mà đèn không sáng, nhiều khả năng máy này dùng GPIO, và cần tìm chân đó
theo cách khác. Mở Chẩn đoán xem dòng "Đèn pin": thanh ghi `0xdf4` đọc lại
được giá trị vừa ghi (bit 15 = 1) thì nghĩa là PMIC đã nhận lệnh.

Ứng dụng Đèn pin:
- OK: bật/tắt.
- ◀ ▶ hoặc ▲ ▼: chỉnh độ sáng 1–15, mặc định 8.
- 0 hoặc phím mềm trái: SOS (... --- ..., 200 ms một chấm).
- Thoát ứng dụng thì đèn vẫn giữ nguyên trạng thái; thanh trạng thái có biểu
  tượng đèn khi đèn đang sáng.

## 8. Đồng hồ thời gian thực (RTC), báo thức và rung

Mọi mục dưới đây ở mức CODE IMPLEMENTED / HOST TESTED. Chưa có mục nào DEVICE
VERIFIED.

| Dữ kiện | Nguồn | Mức |
|---|---|---|
| RTC nằm trong SC2720, gốc `0x200`: SEC/MIN/HOUR/DAY ở `+0x0..+0xc`, số ngày tính từ 1980-01-01 | FPLinux, driver RTC SC27xx (GPL, chỉ đọc lấy dữ kiện) | INFERRED cho TA-1272 |
| Ghi giờ qua thanh ghi UPD `+0x10..+0x1c`, chờ INT_RAW `+0x34` bit 11:8, xoá ở INT_CLR `+0x38` | như trên | INFERRED |
| PWR_STS `+0x5c` = `0x96` nghĩa là RTC đã mất nguồn; lần đặt giờ đầu tiên ghi PWR_CTRL `+0x58` = `0xff` rồi `0x6900` | như trên | INFERRED |
| Bật xung nhịp RTC: `0xc08` bit 1 và `0xc10` bit 1 | như trên | INFERRED |
| Mô-tơ rung qua LDO_VIBR `0xe00`: bit 8 tắt nguồn, bit 9 tắt khi ngủ, bit 2:0 điện áp 0–7 | FPLinux, driver vibrator SC27xx | INFERRED |
| Firmware của máy có `GPIO_SetVibrator` | chuỗi trong firmware | RESEARCHED |

Giống đèn pin, chuỗi `GPIO_SetVibrator` cho thấy mô-tơ rung có thể nối qua GPIO
chứ không qua LDO của PMIC. Nếu báo thức reo mà máy không rung, đó là nghi vấn
đầu tiên.

Cách OS dùng:
- Đọc RTC mỗi giây (đọc lại giây, thử tối đa 3 lần để có giá trị khớp), đưa vào
  shell; trang Chẩn đoán có dòng "Đồng hồ RTC" và "Rung".
- Đặt giờ: Đồng hồ → phím mềm "Đặt giờ" (chỉ hiện khi nền tảng có `time_set`).
  Gõ số theo thứ tự năm, tháng, ngày, giờ, phút.
- Báo thức: Đồng hồ → "Báo thức". Gõ giờ và phút, OK để lưu và bật. Khi reo:
  OK, phím mềm trái, Back hoặc phím nguồn để tắt; phím mềm phải để báo lại sau
  5 phút. Không ai bấm thì tự dừng
  sau 60 giây. Rung theo nhịp 700 ms bật / 500 ms tắt.
- Lớp ARM tự tắt mô-tơ nếu nó bật liên tục quá 5 giây, phòng khi code phía trên
  quên tắt.
- Giờ báo thức và kỷ lục Rắn lưu trong tệp ẩn `.state` trên thẻ nhớ, cài đặt
  trong `.settings` (blob 29 byte giữ nguyên), xem `src/include/mos_store.h`.
  Không có thẻ thì chỉ giữ trong RAM và máy báo rõ. Chỉ ghi khi giá trị đổi.

### Lần nạp thử: nên xem gì

| Thấy | Nghĩa |
|---|---|
| "Đồng hồ RTC: 2026-…" và giây tăng dần | Đọc RTC qua ADI đúng |
| "Đồng hồ RTC: mất giờ, hãy đặt giờ trong Đồng hồ" | Đọc được, nhưng RTC chưa có giờ |
| "Đồng hồ RTC: đọc lỗi" | Địa chỉ hoặc cách đọc chưa đúng cho máy này |
| "Rung: PMIC từ chối" | Ghi `0xe00` không thành công |
| "Rung: đang rung" nhưng máy không rung | Mô-tơ có thể nối qua GPIO, không qua `0xe00` |

## 9. Rắn săn mồi

Trò chơi có sẵn trong thư mục Trò chơi, xếp sau các game trong `games.img` và
trước các lối tắt từ thẻ nhớ. Không cần phần cứng mới.

- Sân 19 × 18 ô, mỗi ô 12 px trên màn 240 × 320.
- 5 hoặc OK: chơi, tạm dừng, chơi lại. 2/4/6/8 hoặc mũi tên để rẽ (không quay
  ngược vào thân). Hai lần rẽ nhanh trong một bước đều được giữ, nên quay đầu
  chữ U được.
- Mỗi lần ăn: +1 điểm, dài thêm 1, nhanh hơn 6 ms (từ 220 ms xuống tối thiểu
  90 ms một bước). Kỷ lục giữ trong lúc máy chạy.
- Back hoặc phím mềm phải: tạm dừng và về Trò chơi. Rời màn hình bằng cách
  khác (phím nguồn, báo thức reo) cũng tự tạm dừng.
- Rắn chỉ vẽ lại khi có bước đi, nên không tốn khung hình khi đứng yên.

## 10. Bản có bộ đệm dữ liệu (D-cache)

`./build.sh` tạo hai payload:

| File | Khác nhau |
|---|---|
| `masstelos.dhtb` | Như trước: MMU và D-cache tắt (giống `start_arm.S`) |
| `masstelos-dcache.dhtb` | Bật MMU và D-cache ngay đầu `kmain` (`t117_cache_init`) |

Khi D-cache tắt, mỗi lần CPU đọc hay ghi điểm ảnh đều đi thẳng ra RAM. Bật
cache thì việc vẽ trên máy thật sẽ nhanh hơn nhiều, nhưng mức tăng chưa đo được.

| Dữ kiện | Nguồn | Mức |
|---|---|---|
| fpdoom bật MMU + D-cache trên UMS9117: section 1 MB phẳng, RAM write-back, phần còn lại strongly-ordered, ACTLR = `0x6040`, TTBR0 thuộc tính `0x49`, DACR `0x57` (ở đây dùng 1, xem mục 15) | fpdoom `ums9117/entry.c` (`INIT_MMU` mặc định 1 trong `fpdoom/syscode.h`) và `ums9117/asmcode.s`, public domain | STRONGLY_SUPPORTED |
| Trước khi DMA của LCDC đọc khung hình phải clean D-cache | fpdoom `syscode.c` gọi `clean_dcache_range` trước khi gửi khung | STRONGLY_SUPPORTED |

Khác fpdoom, để an toàn hơn:
- Chỉ cache 32 MB đầu RAM (cửa sổ của payload trong `link.ld`), không giả định
  dung lượng RAM.
- Không có vùng "cấm truy cập": chưa có trình xử lý lỗi abort, nên một truy
  cập lạc chỉ chậm chứ không treo máy. Các vùng không phải RAM đặt
  execute-never.
- Invalidate (không clean) cache trước khi bật, vì dữ liệu loader để lại có
  thể đã cũ.

Chỉ một bộ phận phần cứng đọc RAM do CPU ghi: DMA của LCDC. Âm thanh chưa có
DMA, và game VXP chạy qua trình giả lập ARM viết bằng C nên không có code tự
sửa.

Cách thử: nạp `masstelos-dcache.dhtb` như bản thường. Mở Chẩn đoán, dòng "Bộ
đệm dữ liệu (D-cache)" phải ghi "bật". Nếu máy không lên hình, hoặc màn hình có
sọc hay rác, quay lại `masstelos.dhtb` và báo lại.

## 11. Log qua USB

Sau khi nạp, máy vẫn nối với PC qua đường USB mà boot ROM dựng để nạp
(Spreadtrum `1782:4d00`, PC thấy như một cổng nối tiếp). Payload gửi log ring
lên endpoint `0x85`. Trên PC:

```
pip install pyusb            # hoặc pyserial nếu PC đã có cổng COM/ttyUSB
python tools/usblog.py       # hoặc: python tools/usblog.py --port /dev/ttyUSB0
```

| Dữ kiện | Nguồn | Mức |
|---|---|---|
| Bộ điều khiển USB ở `0x20200000`, DMA của endpoint ở `0x20201be0 + ep*32`, endpoint 5 IN / 6 OUT, mô tả thiết bị `1782:4d00` | fpdoom `ums9117/usbio.c`, public domain | STRONGLY_SUPPORTED |

Khác fpdoom: không bao giờ chờ PC đọc (fpdoom chờ mãi, máy không cắm PC sẽ
treo). Mỗi vòng lặp chỉ kiểm tra lần gửi trước xong chưa. Không nhận gì từ PC,
nên bộ điều khiển không ghi vào bộ nhớ của payload. Điểm chưa chắc: vòng đọc gói
setup của fpdoom tăng `i` hai lần mỗi vòng; ở đây đọc 8 byte theo thứ tự. Nếu
PC không mở lại được cổng sau khi máy đã chạy, xem chỗ này trước. Chẩn đoán có
dòng "USB log".

## 12. Thẻ nhớ (microSD)

| Dữ kiện | Nguồn | Mức |
|---|---|---|
| SDIO0 ở `0x20300000`, bật/reset ở `0x20e01000`/`0x20e01004`, nguồn thẻ LDO_SDCORE `0xd00` và LDO_SDIO `0xd0c` trong SC2720 (bit 0 = tắt), chân thẻ, xung gốc 26 MHz ở `0x2150006c` | fpdoom `ums9117/sdio.c`, public domain | STRONGLY_SUPPORTED |
| Trình tự khởi tạo thẻ (CMD0, CMD8, ACMD41, CMD2/3/9/7, ACMD6, CMD16) | Chuẩn SD | CONFIRMED |
| Hệ thống tệp FAT12/16/32 | Đặc tả FAT của Microsoft (fatgen103) | CONFIRMED |

Khác fpdoom:
- Mọi vòng chờ có giới hạn thời gian.
- Truyền qua bộ đệm 512 byte thẳng hàng theo dòng cache.
- Kiểu địa chỉ theo bit CCS của thẻ. fpdoom coi mọi thẻ SD 2.0 là SDHC, nên
  thẻ ≤ 2 GB sẽ đọc sai.
- Không bật tốc độ cao; chạy 25 MHz.
- Truyền lỗi thì reset đường lệnh và dữ liệu (bit CMD, DAT theo chuẩn SD Host
  Controller, cạnh bit "all" mà fpdoom dùng: INFERRED) rồi thử lại, tối đa ba lần.

Hệ thống tệp: chỉ thư mục gốc (thư mục con không hiện), tên dài UTF-8. Thẻ exFAT
(thẻ > 32 GB như khi mua) và NTFS không đọc được; hãy format FAT32. Ghi theo thứ
tự để mất điện giữa chừng chỉ để lại cluster thất lạc (chkdsk/fsck dọn). Ngoại
lệ duy nhất: đổi tên mà tên mới phải sang sector khác có thể để lại hai tên cho
cùng dữ liệu, giống Linux vfat; khi đó xoá một tên sẽ không giải phóng dữ liệu
tên kia đang dùng. `tests/fat/run.py` cắt điện sau từng lần ghi sector (252 điểm)
và kiểm thẻ bằng `tools/fatcheck.py`, viết riêng với driver C. Nó cũng thử
trường hợp thẻ đã ghi nhưng báo lỗi (`--lie`), thẻ hỏng và thư mục gốc lặp vòng.

Game `.vxp` trên thẻ: Quản lý tệp hoặc lối tắt trong Trò chơi nạp tệp (tối đa
4 MB, ở `0x81000000`) rồi chạy trong MCR với 8 MB bộ nhớ khách (ở `0x81400000`),
cả hai trong cửa sổ 32 MB của payload. Giữ phím mềm phải (Back) 1,5 giây hoặc
bấm phím nguồn để thoát; phím nguồn đưa thẳng về màn hình chính.

Chẩn đoán: dòng "Thẻ nhớ" (FAT mấy, bao nhiêu tệp, số lỗi SD, hoặc bước khởi tạo
bị dừng). Phím 2 trên màn Chẩn đoán đọc lại thẻ sau khi thay thẻ.

## 13. Tiết kiệm pin (thử)

Mặc định tắt. Phím 1 trên màn Chẩn đoán bật cho lần chạy này; khởi động lại là
tắt. Khi bật, vòng lặp chính cho CPU ngủ (`WFI`) 10 ms mỗi khi không có gì để vẽ
và không có phím.

Chỉ dùng các phần có trong kiến trúc ARM, không lấy gì từ firmware:
- GIC tìm qua thanh ghi CP15 CBAR (distributor ở +0x1000, giao diện CPU ở
  +0x2000, theo TRM của Cortex-A7 MPCore). Chuỗi `gic_phy.c` trong firmware cho
  thấy máy có GIC.
- Ngắt của Generic Timer: PPI 29 (secure) và 30 (non-secure).
- Ngắt vẫn bị che trong CPU: không cần bảng vector, ngắt đang chờ chỉ để đánh
  thức `WFI`.

Trước khi bật, máy kiểm: CBAR khác 0, GIC là của ARM (IIDR `0x43b`), Generic
Timer chạy (đo theo bộ đếm 1 ms), và ngắt timer hiện "pending" ở GIC. Hỏng bước
nào thì từ chối bật, và dòng "Tiết kiệm pin" trên Chẩn đoán ghi rõ bước đó. Nếu
máy vẫn đứng sau khi bật, khởi động lại (payload chạy trong RAM, không lưu gì)
và báo lại.

## 14. Âm thanh: vẫn chưa có

Không tìm thấy nguồn công khai nào cho phần âm thanh của UMS9117:

| Cần | Trạng thái |
|---|---|
| Địa chỉ và cách lập trình VBC (DAC số) | UNKNOWN |
| Kênh DMA cấp mẫu âm cho VBC | UNKNOWN |
| Thanh ghi codec analog trong SC2720 (qua ADI) | UNKNOWN |
| Bật ampli loa ngoài (firmware dùng chuỗi lệnh lưu trong NV, `__sprd_codec_ext_pa_ctl`) | UNKNOWN |

- fpdoom trên UMS9117 không có âm thanh.
- Driver âm thanh public domain duy nhất tìm được (fpmre/fpsms) viết cho
  SC6531DA, chip khác, ngoại vi ở 0x82xxxxxx/0x8Axxxxxx. Dùng cho máy này là đoán
  địa chỉ, nên không dùng.

Phần mềm âm thanh (trộn tiếng, MIDI, `src/audio`) đã chạy trên bản web;
`src/drivers/audio_vbc.c` giữ chỗ cho phần cứng và báo "silent" cho tới khi có
nguồn đáng tin.

## 15. Rà soát mã 2026-12-23

Mức bằng chứng: HOST TESTED cho phần FAT, bàn phím (`mos_kpd_latch`), báo thức;
CODE IMPLEMENTED cho phần thanh ghi. Chưa có gì DEVICE VERIFIED.

| Lỗi | Hậu quả | Sửa |
|---|---|---|
| Zig (và clang từ bản 19) sinh lệnh đọc/ghi lệch địa chỉ | Bản MMU tắt treo máy (data abort) | `build.sh` cấm; `tools/check_align.py` làm build đỏ nếu trình biên dịch vẫn sinh |
| Domain 0 là manager (`0x57` của fpdoom) nên bit XN bị bỏ qua | Lõi có thể nạp lệnh trước từ thanh ghi thiết bị (bản D-cache) | DACR = 1 (client); xoá WXN, UWXN, AFE |
| Thoát game chỉ nghe `MOS_KEY_BACK`, mã mà bàn phím TA-1272 không có | Giữ Back không thoát được game | Nhận cả phím mềm phải; phím còn giữ không lọt sang shell |
| Bấm và nhả giữa hai lần quét | Mất phím khi máy đang vẽ chậm | `mos_kpd_latch` |
| Lệnh tắt rung bị lỗi vẫn ghi là đã tắt | Motor có thể rung mãi | Giữ trạng thái, thử tắt lại |
| Đọc PMIC lúc bật đèn nền không giới hạn thời gian | Treo khi khởi động nếu PMIC im | `adi_read` tối đa 3 ms; đọc lỗi thì không ghi |
| Đọc lại thẻ thất bại vẫn dùng danh sách thẻ cũ | Có thể ghi nhầm lên thẻ khác | Gỡ thẻ trước khi đọc lại |
| Ghi đè một tên đang dùng chung dữ liệu với tên khác | Mất dữ liệu của tên kia | Không giải phóng cụm dùng chung |
| Thẻ đã ghi mục thư mục nhưng báo lỗi | Tệp trỏ vào cụm trống | Không giải phóng, chỉ để lại cụm thất lạc |
| Thư mục gốc FAT32 lặp vòng | Treo | Tối đa 65.536 mục |
| Boot sector hỏng làm tràn số 32 bit; FAT32 tắt mirroring; FSVer lạ | Đọc/ghi sai chỗ | Kiểm trước khi mount; dùng đúng bản FAT đang hoạt động |
| Đổi tên chỉ khác hoa/thường | Bị từ chối | Cho phép |
| Thẻ có hơn 256 tệp: ghi hoặc đổi tên vào tệp ngoài danh sách | Hai tệp trùng tên | Tìm trên thẻ trước khi tạo; tệp ẩn của OS luôn có trong danh sách |
| Báo thức reo trong game rồi thoát game | Rung tới 60 giây mà không có màn hình để tắt | Mở màn hình báo thức khi game kết thúc |

Chưa chắc chắn, cần máy thật: thứ tự đọc gói setup USB EP0 (mục 11) và bit reset
CMD/DAT của SDIO0 (mục 12).
