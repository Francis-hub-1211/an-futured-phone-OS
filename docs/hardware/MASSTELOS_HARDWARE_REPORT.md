# MASSTELOS — PHASE 1: HARDWARE REPORT
## Thiết bị: Nokia 215 4G (TA-1272) — SoC Unisoc UMS9117

| | |
|---|---|
| Phiên bản | 1.0 |
| Ngày | 2026-12-04 |
| Trạng thái | Hoàn thành Phase 1 — chờ phê duyệt trước Phase 2 |
| Người thực hiện | Nhóm kỹ thuật MasstelOS |

> **Quy ước bằng chứng trong tài liệu này**
> - **[XÁC MINH]** — có nguồn công khai dẫn được, ghi rõ URL.
> - **[SUY LUẬN]** — suy ra từ dữ kiện đã xác minh, chưa đo trên máy thật.
> - **[CHƯA XÁC MINH]** — không có nguồn, không được dùng làm cơ sở thiết kế.
>
> Không có thông số nào trong tài liệu này được đo trực tiếp trên TA-1272. Mọi con số hiệu năng là mục tiêu, không phải kết quả benchmark.

---

## 0. TÓM TẮT ĐIỀU HÀNH (đọc trước)

Nghiên cứu Phase 1 phát hiện **hai điểm chặn (blocker) làm đề bài gốc không thể thực hiện đúng như mô tả**:

**Blocker 1 — Không có J2ME, và không cài được J2ME.**
Nokia 215 4G chạy S30+ trên nền Mocor RTOS (Unisoc), **không có MIDP/CLDC runtime và không có trình cài đặt .jar/.jad**. Các dòng S30+ dùng MediaTek MAUI cũ (Nokia 216/222/230, 3310 2017) từng có J2ME; các máy S30+ dùng Mocor từ 2019–2020 trở đi thì không. Vì vậy "hỗ trợ game J2ME" **không thể** làm bằng cách cài thêm hay bật một tuỳ chọn — nó đòi hỏi phải tự viết/port một máy ảo Java chạy trần trên SoC.

**Blocker 2 (đã hạ xuống mức "làm được, cần dump" ngày 2026-11-26) — Secure Boot chặn ảnh tự build, nhưng chuỗi boot mở được.**
Secure Boot bật thật (eFuse đã đo), mọi tầng đều kiểm chữ ký. Tuy nhiên nghiên cứu trên **Nokia 235 (TA-1614, cùng họ UMS9117)** đã **mở được chuỗi boot và xác minh trên máy thật**: BootROM chấp nhận chứng chỉ **type-0 ký bằng khóa của chính mình** (nó tính hash khóa nhưng không so sánh), còn boot0 chỉ so hash tầng sau với hash ghi trong chứng chỉ của boot0. Vì vậy: ký lại boot0 kiểu type-0 bằng khóa riêng + patch bỏ kiểm tra boot1 → patch boot1 bỏ kiểm tra kernel → patch kernel bỏ kiểm tra app. Sau đó app slot (và mọi thứ boot0 nạp) chạy code không ký. Vẫn cứu máy được vì download mode nằm trong BootROM: nạp lại từ `dumps/` qua USB.

Đã có thêm đường **payload từ flash**: hook trong boot0 đọc payload ở vùng MMIRes trống khi giữ phím `0` lúc bật máy (xác minh trên 235).

Còn **theo từng model**: phải có dump TA-1272 mới biết offset patch, block trống và pinmap/keymap. Chưa ai thử trên TA-1272.

**Hệ quả:** MasstelOS có thể **cài vào flash** (không chỉ nạp RAM), nhưng giới hạn thực tế là **một OS máy cầm tay** (game, media, app từ thẻ SD), **không gọi điện được** — stack cellular nằm trong kernel đã ký và chạy trên cùng nhân Cortex-A7. Game J2ME vẫn cần tự viết/port JVM — khối lượng nhiều năm người.

**Khuyến nghị:** Phase 2 giữ mô hình payload cho vòng phát triển (nhanh, không rủi ro), và chỉ chuyển sang ghi flash sau khi có dump TA-1272 + đối chiếu được offset patch của boot0/boot1/kernel. Mục tiêu "bật máy là vào MasstelOS" là khả thi; "bật máy là gọi điện được" thì không.

---

## 1. MỤC TIÊU PHASE 1

1. Xác minh danh tính thiết bị TA-1272 và thông số phần cứng cốt lõi.
2. Xác minh nền tảng phần mềm gốc (S30+, Mocor), khả năng J2ME.
3. Xác minh chuỗi boot, khả năng nạp firmware, mức bảo vệ.
4. Xác định các thông số còn thiếu và cách lấy (dump firmware, đo trên máy).
5. Kết luận go/no-go cho kiến trúc MasstelOS.

---

## 2. DANH TÍNH THIẾT BỊ

### 2.1 Model
**[XÁC MINH]** TA-1272 là một trong bốn biến thể của Nokia 215 4G (2020): `TA-1284, TA-1281, TA-1272, TA-1264`.
Nguồn: GSMArena — https://www.gsmarena.com/nokia_215_4g-10533.php ; Wikipedia — https://en.wikipedia.org/wiki/Nokia_215_4G

**[CHƯA XÁC MINH]** Sự khác biệt chính xác giữa TA-1272 và TA-1284/TA-1281/TA-1264 (băng tần, số SIM, thị trường). Không được giả định bốn biến thể dùng chung firmware. Bản firmware công khai tìm thấy ghi cho **TA-1272 DS** (dual-SIM), phiên bản `17.00.17.00`.

**[CHƯA XÁC MINH]** Quan hệ giữa TA-1272 (2020) và TA-1278 (2020, biến thể khác) và TA-1613/TA-1618 (215/3210 4G đời 2024). fpdoom test trên **TA-1278**, không phải TA-1272.

### 2.2 Thông số đã xác minh

| Hạng mục | Giá trị | Nguồn |
|---|---|---|
| Ngày ra mắt | 2020-10-17, đã ngừng sản xuất | GSMArena |
| Kích thước / nặng | 124.7 × 51 × 13.7 mm, 90.3 g | GSMArena |
| Màn hình | TFT LCD 2.4", 240×320, 256K màu (~167 ppi), 4:3 | GSMArena, Wikipedia |
| SoC | Unisoc UMS9117 | GSMArena, Wikipedia |
| CPU | 1 nhân ARM Cortex-A7 @ 1.0 GHz | Wikipedia, datasheet UMS9117 |
| RAM | 64 MB (SIP LPDDR2) | GSMArena, Unisoc T127 |
| Bộ nhớ trong | 128 MB (SPI NAND) | GSMArena, Unisoc T127 |
| Khe thẻ | microSDHC (tới 32 GB theo HMD) | GSMArena, HMD |
| Pin | Li-Ion 1150 mAh, tháo rời | GSMArena |
| Camera | Không có | GSMArena |
| Kết nối | LTE Cat.?, HSPA, GSM; BT 5.0; micro-USB 2.0; không Wi-Fi, không GPS | GSMArena |
| FM | Có, ăng-ten trong máy | GSMArena |
| OS | Series 30+ (S30+) trên Mocor RTOS | GSMArena, HMD, Wikipedia S30+ |
| SAR | 1.14 W/kg (đầu), 1.35 W/kg (thân) | GSMArena |

---

## 3. SoC — UNISOC UMS9117

### 3.1 Thông số từ datasheet công khai
**[XÁC MINH]** Trích đặc điểm kỹ thuật UMS9117 (bản dịch từ trang phân phối linh kiện 16RD, đối chiếu với trang sản phẩm Unisoc cho họ T117/T127):

- AP subsystem: **1× ARM Cortex-A7, tới 1.0 GHz**
- Cache: **L1 32 KB I + 32 KB D, L2 128 KB**
- Khởi động hỗ trợ: **USB, UART, SD, NAND**
- Có watchdog timer, cổng JTAG (online simulation)
- Bộ nhớ: **SIP LPDDR2, 1 CS, x16 bit, tới 533 MHz**
- Flash: **SPI NAND tới 4 Gbit (512 MB)**, hỗ trợ **SLC NAND 8-bit, 40-bit ECC**
- Ngoại vi: 1× USB 2.0 (LS/FS/HS, host & device), **3× UART**, **3× SPI**, 2× SDIO 3.0
- **Hỗ trợ SPI LCD, tối đa QVGA (240×320)**
- Tích hợp modem LTE Cat.?/WCDMA/GSM, BT/FM (theo họ T117/T127)

Nguồn: https://www.16rd.com/misc.php?id=22367 ; https://www.unisoc.com/en/product/FeaturePhoneUS/T127 ; https://www.unisoc.com/en/product/FeaturePhoneUS/T107

### 3.2 Họ chip và tên gọi
**[XÁC MINH]** UMS9117 còn được gọi là **T117**. Họ này gồm: **UMS9117 (T117)**, **T107** (bản thấp hơn), **T127** (bản cao hơn, SIP 64 MB LPDDR2 + 128 MB NAND, camera 2 MP). Chúng chia sẻ hành vi BootROM và kiến trúc bộ nhớ tương tự.
Nguồn: https://deepwiki.com/ilyakurdyukov/spreadtrum_flash/6.2-ums9117t117-series

**[CHƯA XÁC MINH]** Chính xác TA-1272 dùng UMS9117 hay một biến thể trong họ (T107/T117/T127). Trang HMD hiện tại ghi "Unisoc T117" cho mẫu 215 4G đang bán; GSMArena 2020 ghi UMS9117. Cần đọc chip ID từ log `spd_dump` (`0x9818xxxx`) để chốt.

### 3.3 Điều chưa có
**[CHƯA XÁC MINH]** Không có datasheet UMS9117 đầy đủ (register map, LCD controller tích hợp, EIC/keypad matrix) công khai. Mọi thiết kế driver ở Phase 3 phải dựa trên **dump firmware thật**, không dựa trên tài liệu suy đoán.

---

## 4. MÀN HÌNH VÀ ĐỒ HOẠ

### 4.1 Controller
**[XÁC MINH — trên máy anh em]** fpdoom liệt kê **Nokia 215 4G (TA-1278), UMS9117, LCD 240×320, controller GC9305, boot key = phím mềm trái**.
Nguồn: https://raw.githubusercontent.com/ilyakurdyukov/fpdoom/main/README.md (danh sách model đã test, mục 81)

**[SUY LUẬN]** TA-1272 rất có thể dùng **GC9305** hoặc một controller tương đương trong cùng nhóm (GC930x/ST7789/NV3030). Không được hard-code; phải xác nhận bằng `fptest` hoặc đọc init sequence trong kernel dump.

### 4.2 Thông số đồ hoạ suy ra
| Thông số | Giá trị | Ghi chú |
|---|---|---|
| Độ phân giải | 240 × 320 | 4:3, xoay dọc |
| Màu | 256K (18-bit) | khung hình RGB565 16 bpp là lựa chọn thực tế |
| Framebuffer 16 bpp | 240 × 320 × 2 = **150 KB** | một buffer |
| Double buffer | **300 KB** | khả thi trong 64 MB, nhưng phải tính bus SPI |
| Bus | SPI (theo datasheet "SPI LCD tới QVGA") | **[SUY LUẬN]** băng thông SPI là giới hạn thực của FPS, không phải CPU |

**[SUY LUẬN]** Với SPI LCD QVGA, chi phí lớn nhất khi vẽ là truyền khung hình, không phải tính pixel. Vì vậy kiến trúc đúng là **dirty-rectangle + partial update**, hạn chế blit toàn màn hình; double buffering chỉ có ích nếu bus đủ nhanh — cần đo. Kết luận này định hình Phase 3.

### 4.3 Yêu cầu chất lượng hình ảnh (từ đề bài) — đánh giá
- Giữ tỷ lệ khung hình, không mờ, không méo: **làm được**, vì 240×320 là native; mọi scale phải dùng integer scaling hoặc letterbox.
- Pixel-perfect cho pixel art: **làm được** ở native resolution; cấm filter nội suy.
- Font rõ: cần bitmap font tự render (không có font engine sẵn) — Phase 3.
- Không copy framebuffer thừa: đúng, xem §4.2.

---

## 5. NỀN TẢNG PHẦN MỀM GỐC

### 5.1 S30+ / Mocor
**[XÁC MINH]** S30+ là giao diện + platform của Nokia/HMD. Máy S30+ từ 2013 dùng MediaTek MAUI; **hầu hết máy từ 2020, gồm toàn bộ máy 4G, chạy trên chip Unisoc với Mocor RTOS**.
Nguồn: https://en.wikipedia.org/wiki/Series_30%2B ; https://lpcwiki.miraheze.org/wiki/Series_30%2B

**[XÁC MINH]** Mocor là RTOS độc quyền của Spreadtrum/Unisoc, **không có kernel riêng, thường chạy trên kernel bên thứ ba là ThreadX**. Trên máy Nokia, Mocor được skin thành S30+.
Nguồn: https://en.wikipedia.org/wiki/UNISOC ; https://kaios.dev/2024/06/a-developers-introduction-to-cloudmosas-cloud-phone

**[XÁC MINH]** Firmware thực tế của một máy cùng họ (Nokia 225 4G, UMS9117) báo:
`Platform Version: MOCOR_20A_MP_W20.36.5_Release`, `HW Version: UMS9117`.
Nguồn: https://forum.gsmhosting.com/vbb/f296/nokia-225-4g-ums9117-2921297

**[SUY LUẬN]** Vì Mocor không có kernel riêng mà dùng ThreadX, "viết lại OS" thực chất là viết một ứng dụng trần trên bare metal hoặc thay ThreadX — cả hai đều không có SDK công khai.

### 5.2 J2ME — kết luận dứt điểm
| Bằng chứng | Nội dung | Nguồn |
|---|---|---|
| GSMArena 215 4G (2020) | Dòng "Java" **để trống** (không khẳng định có) | gsmarena.com/nokia_215_4g-10533.php |
| GSMArena 215 4G (2024) | **Java: No** | gsmarena.com/nokia_215_4g_(2024)-12969.php |
| GSMArena 215 4G (2026) | **Java: No** | gsmarena.com/nokia_215_4g_2nd_edition-14774.php |
| Wikipedia S30+ | Máy Mocor "không còn tương thích MRE"; chỉ một số máy MediaTek cũ có J2ME | en.wikipedia.org/wiki/Series_30%2B |
| LPC Wiki Java ME | "Nokia’s current Series 30+ feature phones can’t install Java games either" | techtactician.com/best-old-phones-for-j2me-java-games (dẫn LPC Wiki) |
| Tổng hợp kỹ thuật | Các máy HMD 2017+ "do not include a general-purpose JAD/JAR installer or MIDP runtime" | electronics.alibaba.com/question/best-nokia-java-phones-for-j2me-games-legacy-use |
| Thảo luận người dùng 215 4G | Có app Java nội bộ nhưng "can't install any from other source" | geek.digit.in/community/threads/nokia-215-4g-225-4g.208917 |

**Kết luận:** không có MIDP runtime, không có installer. **[CHƯA XÁC MINH]** việc "có app Java nội bộ" trong một bình luận diễn đàn không đủ để kết luận có JVM ẩn — cần kiểm tra trên máy thật (menu, dump filesystem) trước khi loại bỏ hoàn toàn giả thuyết này. Nhưng **dù có JVM ẩn, không có đường cài .jar của người dùng** thì mục tiêu "chơi game J2ME của mình" vẫn thất bại.

### 5.3 Hệ quả cho kiến trúc
Muốn chạy J2ME trên máy này, chỉ có một đường: **port một JVM CLDC/MIDP lên bare metal**. Đánh giá sơ bộ:
- phoneME (CLDC/MIDP, C++) — nặng, thiết kế cho Linux/WinCE, cần lớp OS abstraction lớn.
- SquirrelJME (Java, self-hosted) — cần JVM host; chạy trên 64 MB RAM là rất khó.
- FreeJ2ME / MicroEmulator — là **ứng dụng Java SE**, cần JVM desktop; không port trực tiếp được.
- **[SUY LUẬN]** Khối lượng thực tế: > 1 năm người cho một JVM đủ chạy game phổ biến, chưa tính đồ hoạ MIDP (LCDUI/GameCanvas/Sprite).

---

## 6. BOOT CHAIN, FIRMWARE VÀ BẢO VỆ

### 6.1 Chuỗi boot đã biết (họ UMS9117)
**[XÁC MINH]** Từ tài liệu công cụ `spreadtrum_flash`:
- BootROM → **FDL1** nạp vào SRAM tại `0x6200` → **FDL2** vào SDRAM tại `0x80100000` (một số bản ghi `0x801M`).
- Địa chỉ đọc flash theo header DHTB:
  - `0x80000001` → `boot0`
  - `0x80000002` → `boot1`
  - `0x80000003` → `kernel`
  - `0x80000004` → `user`
- Chế độ nạp chỉ vào được khi **giữ phím boot** lúc cấp nguồn; USB ID `1782:4d00`. UMS9117 **cần pin** khi kết nối (không hiện cổng sạc nếu không có pin).
Nguồn: https://github.com/ilyakurdyukov/spreadtrum_flash ; https://deepwiki.com/ilyakurdyukov/spreadtrum_flash/6.2-ums9117t117-series

### 6.2 Secure Boot — điểm chặn
**[XÁC MINH]** Tác giả fpdoom: "Во всех Нокиях используется Secure Boot" (mọi máy Nokia đều dùng Secure Boot).
Nguồn: https://github.com/ilyakurdyukov/fpdoom/issues/36

**[XÁC MINH]** `sdboot_t117` (bootloader ghi vào đầu thẻ SD, chạy payload từ FAT32) **phải được ký trên máy bật Secure Boot**, và "for now there is no way to boot from the SD card for such devices".
Nguồn: https://raw.githubusercontent.com/ilyakurdyukov/fpdoom/main/sdboot_t117/README.md

**Kết luận:** trên TA-1272, đường duy nhất đã được chứng minh là **nạp code chưa ký vào RAM qua `spd_dump` + FDL**, chạy trong lúc điện thoại còn cấp nguồn và còn cắm USB. Không thể ghi đè `kernel`/`boot0` bằng image tự build rồi boot độc lập.

### 6.3 Firmware gốc
**[XÁC MINH]** Tồn tại gói firmware stock cho TA-1272:
`Nokia_215_4G_DS_TA-1272_UMS9117_17.00.17.00_240X320BAR_64MB_NQ2_BD_SEC_EI_23QEN72RU00_FSPD.zip` (~21 MB), công cụ "SPD Flash Tool".
Nguồn: https://firmwarefile.com/nokia-215-4g-ds-ta-1272

**[CHƯA XÁC MINH]** Chưa tải, chưa giải nén, chưa kiểm tra tính toàn vẹn hay nội dung gói. Gói này là nguồn để lấy **FDL1/FDL2, partition XML, pinmap/keymap** — cần xác minh trước khi dùng.

### 6.4 Tiền lệ chạy code tự viết trên đúng dòng máy
**[XÁC MINH]** FPDoom chạy trên **Nokia 215 4G (TA-1278)**, UMS9117, LCD GC9305, boot key phím mềm trái. Cách chạy:
```
./spd_dump fdl t117_fdl1.bin 0x6200 fdl fpdoom.bin 0x801M
cd workdir && ../libc_server -- --bright 50 --rotate 3 doom
```
Yêu cầu: dump `kernel` từ máy → `fphelper_t117 kernel.bin extract` → lấy `pinmap.bin`, `keymap.bin`.
Nguồn: https://raw.githubusercontent.com/ilyakurdyukov/fpdoom/main/ums9117/README.md

**Giá trị của tiền lệ này:** chứng minh có thể chạy binary C tự build trên phần cứng này, có đồ hoạ, có keypad, có SD — nhưng **qua PC**, không phải boot độc lập. Đây là nền tảng thực tế duy nhất cho MasstelOS.

---

## 7. BÀI HỌC TỪ DỰ ÁN MÃ NGUỒN MỞ (sơ bộ — chi tiết ở Phase 4)

| Dự án | Vai trò với MasstelOS | Giấy phép | Ghi chú |
|---|---|---|---|
| ilyakurdyukov/spreadtrum_flash | Công cụ nạp/dump FDL cho UMS9117 | Xem repo (Unlicense cho fpdoom) | Bắt buộc cho mọi thử nghiệm |
| ilyakurdyukov/fpdoom | Tiền lệ runtime C + libc_server + đồ hoạ + keypad | Unlicense | Tái sử dụng được lớp HAL/display/keypad |
| t117_fdl | FDL1/FDL2 tự build cho UMS9117 | trong spreadtrum_flash | Cho phép không phụ thuộc FDL của Nokia |
| fphelper_t117 | Trích pinmap/keymap từ kernel dump | trong spreadtrum_flash | Cần cho mọi board mới |
| SquirrelJME / phoneME | Ứng viên JVM | Xem từng dự án | **[CHƯA ĐÁNH GIÁ]** — Phase 4 |

**[CHƯA XÁC MINH]** Chưa đọc LICENSE từng repo, chưa đánh giá khả năng tái sử dụng thương mại. Không được copy code trước khi Phase 4 xác nhận giấy phép.

---

## 8. THÔNG SỐ CÒN THIẾU VÀ CÁCH LẤY

| # | Thông số | Cách lấy | Trạng thái |
|---|---|---|---|
| 1 | Chip ID / revision thực tế | `spd_dump` log khi nạp FDL1 (`0x9818xxxx`) | Chưa đo |
| 2 | LCD controller (GC9305?) | `fptest` hoặc đọc init sequence trong kernel dump | Chưa đo |
| 3 | Keypad matrix / EIC | `fphelper_t117` in ra từ kernel dump | Chưa đo |
| 4 | Boot key của TA-1272 | Thử tổ hợp (phím mềm trái theo TA-1278) | Chưa đo |
| 5 | Phân vùng flash thực tế | `read_flash` boot0/boot1/kernel/user | Chưa đo |
| 6 | Băng thông SPI LCD thực | Đo thời gian blit toàn khung trong `fptest` | Chưa đo |
| 7 | Có JVM ẩn trong firmware không | Dump `user`/`kernel`, strings tìm `javax/microedition`, `MIDlet` | Chưa đo |
| 8 | RAM khả dụng thực cho payload | Đo sau khi FDL2 init SDRAM | Chưa đo |

---

## 9. KẾT LUẬN VÀ ĐỀ XUẤT PHẠM VI

### 9.1 Đánh giá mục tiêu gốc
| Mục tiêu đề bài | Khả thi trên TA-1272? | Lý do |
|---|---|---|
| OS thay thế, boot độc lập | **Không** | Secure Boot chặn image chưa ký |
| Chạy game J2ME (.jar) | **Không** trong phạm vi hợp lý | Không có runtime, không có installer; port JVM là dự án nhiều năm |
| Chạy game native tự viết | **Có, có điều kiện** | Qua payload nạp từ PC (mô hình fpdoom) |
| Giao diện/launcher riêng | **Có, có điều kiện** | Là ứng dụng trong payload, không phải UI hệ thống |
| Đồ hoạ sắc nét 240×320 | **Có** | Native resolution, SPI LCD |
| Khởi động nhanh, ít RAM | **Có** | Payload trần, không modem stack |

### 9.2 Ba hướng, chọn một trước Phase 2

**Hướng A — "MasstelOS Payload" (khả thi cao nhất)**
MasstelOS = firmware runtime C chạy từ RAM qua USB: launcher + game library + native game SDK + graphics engine. Bỏ J2ME khỏi phạm vi giai đoạn đầu. Tái sử dụng HAL/display/keypad từ fpdoom.
- Ưu: có tiền lệ chạy thật, không vi phạm gì, làm được trong thời gian hữu hạn.
- Nhược: mỗi lần chơi phải nối PC; không dùng được như điện thoại hằng ngày.

**Hướng B — "MasstelOS + JVM" (khả thi thấp)**
Như A, cộng port JVM CLDC 1.1/MIDP 2.0 tối giản.
- Ưu: đúng mục tiêu J2ME.
- Nhược: khối lượng nhiều năm người; rủi ro không hoàn thành; JVM + game cần nhiều RAM hơn payload trần.

**Hướng C — "Đổi thiết bị" (khả thi cao, khác mục tiêu)**
Giữ ý tưởng MasstelOS nhưng nhắm máy có J2ME thật (S40: Nokia 5310 XM, 6300, C2-01, Asha) hoặc máy Android phím bấm + J2ME Loader.
- Ưu: J2ME chạy thật ngay, thư viện game lớn.
- Nhược: không phải "tự viết OS"; phần cứng khác đề bài.

**Khuyến nghị của Phase 1: Hướng A**, và coi J2ME là "Phase 10 — nghiên cứu khả thi JVM" tách riêng, chỉ mở khi Hướng A đã chạy ổn. Nếu yêu cầu J2ME là bắt buộc và không thể thoả hiệp, chọn Hướng C.

### 9.3 Rủi ro lớn nhất
1. **Brick máy**: ghi sai phân vùng/kernel khi thử FDL từ máy khác. Giảm thiểu: chỉ `read_flash` trước, backup đầy đủ boot0/boot1/kernel/user, không `write_flash` ở giai đoạn đầu.
2. **Không có tài liệu SoC**: mọi driver phải reverse-engineer từ dump.
3. **Phụ thuộc một người**: hệ sinh thái công cụ UMS9117 chủ yếu do một tác giả duy nhất (ilyakurdyukov) duy trì.
4. **Secure Boot có thể siết**: bản firmware mới hơn có thể đổi khoá/không cho FDL cũ chạy.
5. **Đề bài gốc không đạt được**: nếu không chốt lại phạm vi, dự án sẽ đi sai từ Phase 2.

---

## 10. CHECKLIST HOÀN THÀNH PHASE 1

| # | Hạng mục | Trạng thái |
|---|---|---|
| 1 | Xác minh danh tính TA-1272 | ✅ có nguồn |
| 2 | Xác minh SoC, CPU, RAM, ROM, màn hình | ✅ có nguồn |
| 3 | Xác minh nền tảng OS gốc (S30+/Mocor/ThreadX) | ✅ có nguồn |
| 4 | Xác minh khả năng J2ME | ✅ kết luận: không có |
| 5 | Xác minh chuỗi boot và Secure Boot | ✅ có nguồn |
| 6 | Xác minh tiền lệ chạy code tự viết | ✅ fpdoom trên TA-1278 |
| 7 | Xác định LCD controller | ⚠️ suy luận GC9305, chưa đo |
| 8 | Xác định keypad matrix | ❌ chưa có, cần dump |
| 9 | Xác định boot key TA-1272 | ❌ chưa đo |
| 10 | Đo băng thông SPI, FPS | ❌ chưa đo (cần máy thật) |
| 11 | Xác minh gói firmware TA-1272 | ⚠️ có link, chưa tải/kiểm tra |
| 12 | Đánh giá giấy phép dự án OSS | ❌ để Phase 4 |
| 13 | Chốt phạm vi dự án | ⏸ chờ phê duyệt |

---

## 11. NGUỒN THAM KHẢO

1. GSMArena — Nokia 215 4G: https://www.gsmarena.com/nokia_215_4g-10533.php
2. GSMArena — Nokia 215 4G (2024): https://www.gsmarena.com/nokia_215_4g_(2024)-12969.php
3. GSMArena — Nokia 215 4G (2026): https://www.gsmarena.com/nokia_215_4g_2nd_edition-14774.php
4. Wikipedia — Nokia 215 4G: https://en.wikipedia.org/wiki/Nokia_215_4G
5. Wikipedia — Series 30+: https://en.wikipedia.org/wiki/Series_30%2B
6. Wikipedia — UNISOC (Mocor RTOS): https://en.wikipedia.org/wiki/UNISOC
7. Legacy Portable Computing Wiki — Series 30+: https://lpcwiki.miraheze.org/wiki/Series_30%2B
8. HMD — Nokia 215 4G specs: https://www.hmd.com/en_qa/nokia-215-4g/specs
9. Unisoc — T107: https://www.unisoc.com/en/product/FeaturePhoneUS/T107
10. Unisoc — T127: https://www.unisoc.com/en/product/FeaturePhoneUS/T127
11. 16RD — UMS9117 datasheet summary: https://www.16rd.com/misc.php?id=22367
12. ilyakurdyukov/spreadtrum_flash: https://github.com/ilyakurdyukov/spreadtrum_flash
13. DeepWiki — UMS9117/T117 series: https://deepwiki.com/ilyakurdyukov/spreadtrum_flash/6.2-ums9117t117-series
14. ilyakurdyukov/fpdoom: https://github.com/ilyakurdyukov/fpdoom
15. fpdoom — hướng dẫn UMS9117: https://raw.githubusercontent.com/ilyakurdyukov/fpdoom/main/ums9117/README.md
16. fpdoom — sdboot_t117: https://raw.githubusercontent.com/ilyakurdyukov/fpdoom/main/sdboot_t117/README.md
17. fpdoom issue #36 (Secure Boot, Nokia 215 4G 2024): https://github.com/ilyakurdyukov/fpdoom/issues/36
18. spreadtrum_flash issue #44 (Nokia 2660 Flip, boot key): https://github.com/ilyakurdyukov/spreadtrum_flash/issues/44
19. KaiOS.dev — Mocor/ThreadX trên feature phone: https://kaios.dev/2024/06/a-developers-introduction-to-cloudmosas-cloud-phone
20. Firmware TA-1272: https://firmwarefile.com/nokia-215-4g-ds-ta-1272
21. Tech Tactician — S30+ không cài được game Java: https://techtactician.com/best-old-phones-for-j2me-java-games
22. GSM-Forum — log firmware Mocor 20A trên Nokia 225 4G (UMS9117): https://forum.gsmhosting.com/vbb/f296/nokia-225-4g-ums9117-2921297

---

*Hết Phase 1. Không có mã nguồn nào được tạo, không có thao tác nào trên thiết bị thật, không có biên dịch nào được thực hiện.*
