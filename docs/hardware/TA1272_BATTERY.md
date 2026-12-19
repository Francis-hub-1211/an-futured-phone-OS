# TA-1272: đọc pin qua PMIC SC2720

Trạng thái: **CODE IMPLEMENTED, BUILD PASSED, HOST TESTED (PMIC giả lập)**.
Chưa DEVICE VERIFIED.

Code:
- `src/drivers/pmic_sc2720.c`, `src/include/mos_pmic.h`: driver dùng chung.
- `src/platform/arm/t117_hw.c` (`t117_pmic_bus`): bus ADI.
- `src/platform/arm/arm_main.c` (`battery_poll`): đọc lúc khởi động, sau đó
  30 giây một lần.
- `src/ui/launcher.c` (`mos_ui_set_battery`): biểu tượng pin.

## 1. Dữ kiện và nguồn

| Dữ kiện | Giá trị | Nguồn | Mức |
|---|---|---|---|
| PMIC trong chip | SC2720 | Firmware của máy (`sc2720:codec ...`, `_sprd_codec_sc2720_init`); FPLinux `ums9117-sc2720.dtsi` | RESEARCHED |
| Máy đọc pin qua bộ đo pin (FGU) | có | Firmware: `_CHGMNG_Fgu_Get_Vbat_Ocv` | RESEARCHED |
| Cửa sổ thanh ghi PMIC trên bus | `0x40600000 + 0x8000 + offset` | Linux chính thức `spi-sprd-adi.c` (`ADI_10BIT_SLAVE_OFFSET`); khớp thanh ghi đèn nền `0x406081b8` của fpdoom | RESEARCHED |
| Mã chip | `0xc00` = `0xa003`, `0xc04` = `0x2720` | FPLinux `sc2720-fgu-ums9117.c` | RESEARCHED |
| Bật FGU | `0xc08` bit 7, `0xc10` bit 6; bỏ qua nếu `0xc14` bit 4 hoặc `0xe18` bit 13:12 | FPLinux | RESEARCHED |
| Điện áp | `0xa20` (12 bit), lấy trung vị của 3 lần đọc | FPLinux | RESEARCHED |
| Mẫu hợp lệ | `0xa04` bit 12/11 = 0; `0xa08` bit 1/0 = 0; `0xa0c` bit 6 = 1; `0xa18` bit 6 = 1 | FPLinux | RESEARCHED |
| Hiệu chuẩn | eFuse khối 3, bit 8:0 + 2611 = mã ứng với 4,2 V; mã/1000 mV = làm tròn(giá trị đó × 10 / 42) | FPLinux | RESEARCHED |
| Bộ điều khiển eFuse | gốc `0x300`; thanh ghi và bit như `sc27xx-efuse.c`; SC2720 cần thêm `0xc10` bit 11 | Linux chính thức + bản vá FPLinux 0032 | RESEARCHED |
| Đang sạc | `0xe14` bit 3 | FPLinux `sc2720-charger-ums9117.c` | RESEARCHED |
| % pin từ điện áp | đường cong Li-ion điển hình | không đo trên pin của máy | ESTIMATE |

FPLinux cũng nạp vào RAM như bản nạp của chúng ta, không chạy firmware gốc
trước. Họ đọc được FGU trong điều kiện đó, nên mình suy ra bản nạp của chúng
ta cũng đọc được (INFERRED).

### Đọc và ghi qua ADI

Theo Linux chính thức (`spi-sprd-adi.c`) và bản của FPLinux cho UMS9117:
- Trước mỗi lần đọc và ghi, `t117_pmic_bus` chờ hàng đợi ghi của ADI trống
  (`0x40600030` bit 10). Nếu không, một lần đọc có thể chạy trước lần ghi
  còn nằm trong hàng đợi, và các bước đọc-sửa-ghi sẽ dùng giá trị cũ.
- Bit 30:16 của kết quả đọc lặp lại địa chỉ vừa đọc. FPLinux dùng quy tắc r3
  cho UMS9117; driver chấp nhận cả r3 lẫn r2 và từ chối câu trả lời của một
  thanh ghi khác. Chưa kiểm trên máy quy tắc nào đúng (INFERRED).

## 2. Giấy phép

FPLinux (GPL-2.0-only) và Linux chính thức (GPL-2.0) chỉ được **đọc để lấy dữ
kiện phần cứng**: địa chỉ, ý nghĩa bit, thứ tự thao tác, công thức. Code ở đây
viết mới, không chép từ đó.

## 3. An toàn eFuse

Bộ điều khiển eFuse có cả chức năng ghi (đốt fuse), và fuse đã đốt thì không
sửa lại được. Driver này chỉ đọc:
- Không bao giờ ghi `DATA_WR`, `GLB_CTRL` hay các thanh ghi timing. Hàm ghi
  từ chối ngay ở tầng thấp nhất.
- Mọi lần ghi `MODE_CTRL` đều bị ép bit `PG_START` về 0.
- Trước khi bật bất cứ thứ gì: nếu `GLB_CTRL` khác 0 hoặc `STATUS` có
  `PGM_BUSY`, driver dừng và không ghi gì. Gặp `PGM_BUSY` giữa chừng cũng dừng
  ngay; bản nạp không thử lại.
- Sau khi đọc: trả lại chỉ số khối, cổng eFuse và clock như lúc đầu.
- Test có PMIC giả lập ghi lại mọi lần ghi. Hai lỗi cố ý cài vào (gỡ chốt
  chặn bit ghi; bỏ bước trả lại chỉ số khối) đều bị test bắt.

Chưa làm: FPLinux lấy hwspinlock (số 12 cho eFuse, số 4 cho ADC) để tránh
tranh chấp với lõi khác. Bản nạp RAM không chạy modem nên mình bỏ qua bước
này (INFERRED, chưa kiểm).

## 4. Kiểm tra trên máy

Log trong RAM (`g_log_ring`) sẽ có một trong các dòng:

| Dòng log | Nghĩa |
|---|---|
| `battery: init ok` rồi `battery: N codes per volt` | Đọc được hiệu chuẩn. N thường khoảng 620–745. |
| `battery: 3850 mV, ~62%, charger off` | Đọc được pin. |
| `battery: init gauge held, retrying` | FGU đang bị giữ reset; bản nạp thử lại 30 giây một lần. |
| `battery: init efuse busy, left alone` | eFuse không ở trạng thái nghỉ; bản nạp không đụng tới nữa. |
| `battery: init no SC2720 answer` | Bus ADI không trả lời hoặc mã chip khác. |

Biểu tượng pin trên thanh trạng thái:
- Theo % ước tính; từ 15 % trở xuống thì màu đỏ.
- Có tia sét khi đang sạc.
- Lúc đang sạc, điện áp cao hơn thực tế nên % sẽ cao hơn thật.
