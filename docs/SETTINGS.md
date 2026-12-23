# SETTINGS — cài đặt hệ thống MasstelOS

App Settings thay cho màn 3 dòng cũ. Nó là **nguồn cấu hình chung**: shell, launcher
và mọi màn hình đọc `mos_settings` trong `mos_shell`, nên đổi theme/wallpaper/cỡ chữ
là thấy ngay ở frame kế tiếp, không cần khởi động lại.

## 1. File

| File | Vai trò |
| --- | --- |
| `src/include/mos_settings.h` | model `mos_settings`, `mos_palette`, API lưu/đọc, bảng item |
| `src/core/mos_settings.c` | giá trị mặc định, 4 bảng màu, blob 29 byte, bảng item + cờ hỗ trợ |
| `src/ui/settings.c` | UI 3 tầng (nhóm → item → editor), modal ghi chú, hộp xác nhận reset |
| `src/ui/shell.c` | giữ `mos_settings cfg`, gọi `mos_settings_load/save`, vẽ theo palette |
| `src/ui/launcher.c` | `mos_ui_set_palette()` — grid game dùng cùng palette với shell |
| `src/include/mos_platform.h` | 2 hook tuỳ chọn `settings_read` / `settings_write` |
| `src/platform/host/host_main.c` | store = file (`--settings PATH`, `--no-store`) |
| `src/platform/win32/win32_main.c` | store = `settings.bin` cạnh `mosemu.exe` |
| `src/platform/arm/arm_main.c` | hook = `MOS_NULL` (chưa có driver flash) |
| `tests/test_main.c` | `test_settings()` — model, blob, bảng item, luồng phím, shell |

## 2. Điều khiển

| Phím | Ở danh sách nhóm / item | Ở editor tên |
| --- | --- | --- |
| UP/DOWN | đổi mục (quấn vòng, danh sách tự cuộn) | — |
| OK | mở nhóm / đổi giá trị / mở editor | lưu tên |
| LEFT/RIGHT | giảm/tăng giá trị | — |
| Soft trái | Open / Change | xoá 1 ký tự |
| BACK, Soft phải | lùi 1 tầng; ở danh sách nhóm = thoát app + lưu | huỷ, giữ tên cũ |

## 3. Nhóm và tính năng

### DISPLAY (7/9 mục chạy thật)
| Mục | Trạng thái | Tác động thật |
| --- | --- | --- |
| WALLPAPER | ✅ | 4 kiểu vẽ bằng primitive: DUSK (gradient S60), GRID, BANDS, PLAIN |
| THEME | ✅ | 4 palette: S60 BLUE, AMBER, MINT, MONO — shell + grid game |
| FONT SIZE | ✅ | NORMAL (scale 2) / LARGE (scale 3) cho nhãn danh sách |
| CLOCK | ✅ | bật/tắt đồng hồ lớn ở Home |
| DATE | ✅ | bật/tắt dòng ngày ở Home |
| HOUR FORMAT | ✅ | 24 HOUR / 12 HOUR (có AM/PM) |
| SECONDS | ✅ | hiện `:SS` ở Home/Clock và dòng TICK |
| BRIGHTNESS | ❌ N/A | chưa có hook đèn nền trong `mos_platform` |
| SCREEN TIMEOUT | ❌ N/A | chưa có bộ đếm idle / tắt panel |

### SOUND (1/6)
**VOLUME** (0 = tắt, 1–9) chạy khi nền tảng có ngõ ra loa: bản web và payload
TA-1272. Trái/phải đổi mức và nghe thử một nốt; mức được nhớ trong tệp `.state`
trên thẻ. Năm mục còn lại (RING VOLUME, NOTIFY VOLUME, RINGTONE, NOTIFY SOUND,
SILENT MODE) hiện N/A với ghi chú "OS chưa có mục này. Hãy dùng Âm lượng.".
Không có ngõ ra loa thì cả nhóm hiện N/A.

### STORAGE (0/4) — cần driver flash/filesystem
INTERNAL, AVAILABLE, USED, MEMORY CARD hiện **N/A**: chưa có driver flash, chưa có
filesystem nên không có con số thật để hiển thị.

### SECURITY (0/3) — cần lock screen + secure store
DEVICE LOCK, PIN CODE, AUTO LOCK hiện **N/A**. Chưa có màn hình khoá và chưa có chỗ
lưu PIN an toàn; thêm cài đặt PIN mà không có chỗ lưu thì là tính năng giả.

### SYSTEM (5/5)
| Mục | Trạng thái | Ghi chú |
| --- | --- | --- |
| DEVICE NAME | ✅ | editor multi-tap 0-9 (1 = ` .-_`, 2 = ABC …), `*` xoá, tối đa 15 ký tự |
| OS VERSION | ✅ | `MOS_OS_VERSION` = 0.2 |
| HARDWARE | ✅ | `UMS9117 240X320` |
| SETTINGS STORE | ✅ | `SAVED` khi platform có hook, `RAM ONLY` khi không |
| RESET | ✅ | hỏi YES/NO (mặc định NO), YES trả toàn bộ về mặc định |

## 4. Lưu trữ

Không có filesystem trên máy, nên cấu hình đi qua **2 hook tuỳ chọn** trong
`mos_platform`:

```c
int (*settings_read)(u8 *dst, int cap);   /* trả số byte đọc, 0 = không có */
int (*settings_write)(const u8 *src, int len); /* trả số byte ghi */
```

Blob 29 byte (`mos_settings_encode`):

```
0..3   "MSST"        magic
4      1             phiên bản format
5      wallpaper     0..3
6      theme         0..3
7      font          0/1
8..11  clock,date,24h,seconds  0/1
12..27 name          16 byte, NUL kết thúc
28     checksum      tổng 8-bit của 28 byte đầu
```

- Decode từ chối magic sai, checksum sai, giá trị ngoài khoảng, tên rỗng → giữ mặc định.
- **Chỉ ghi khi thoát app Settings** (`MOS_SET_BACK`), không ghi mỗi lần bấm phím,
  nên không phá flash.
- ARM: blob nằm trong tệp ẩn `.settings` trên thẻ nhớ khi có thẻ
  (`src/core/mos_store.c`); không có thẻ thì hai hook là `MOS_NULL`, giá trị sống
  trong RAM và System hiện `RAM ONLY`. Không ghi flash của máy.
- Host: `--settings /tmp/x.bin`; mặc định `build/settings.bin`. Emulator:
  `build/settings.bin`.

## 5. Kiểm thử

```bash
./build.sh                       # 462 checks, 0 failure(s)
./build/moshost --image build/games.img --settings /tmp/s.bin \
  --keys ok,down,down,down,down,down,down,ok,ok --ppm build/x.ppm
py -3 tools/fb2png.py build/x.ppm build/x.png
```

`test_settings()` phủ: mặc định, palette, encode/decode + blob hỏng, save/load qua
hook giả, đếm item và cờ hỗ trợ, đổi từng giá trị DISPLAY, mở ghi chú cho mục N/A,
cuộn danh sách, editor multi-tap/xoá/lưu/huỷ, hộp reset YES/NO, vẽ mọi tầng, và
shell thật sự đổi màu nền / ẩn đồng hồ theo cấu hình.

Đã render và xem: danh sách nhóm, DISPLAY, SOUND, STORAGE, SYSTEM, editor tên, và
Home sau khi khôi phục từ blob (theme AMBER + wallpaper GRID ở lần chạy thứ hai
không bấm phím nào).

## 6. Cần bổ sung sau

1. `panel_backlight(int percent)` trong `mos_platform` → mở BRIGHTNESS.
2. Idle timer trong main loop → mở SCREEN TIMEOUT.
3. Nhạc chuông và chế độ im lặng → các mục SOUND còn lại.
4. Driver flash + FAT → STORAGE có số thật, và `settings_read/write` ghi vào NVRAM.
5. Màn hình khoá + chỗ lưu PIN (không để plaintext) → mở SECURITY.
