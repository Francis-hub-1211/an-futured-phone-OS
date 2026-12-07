# HANDOFF — MasstelOS (đọc file này trước khi sửa gì)

File này để **các AI trong team (Francis, Vera, Max) đọc trước khi nhận việc**, biết cái gì đã
chạy được, cái gì còn thiếu, và việc tiếp theo là gì. Số liệu bên dưới lấy từ lần chạy thật
ngày 2026-12-06 trên máy này, không phải ước lượng.

## 1. Đây là cái gì

Payload OS cho **Nokia 215 4G (TA-1272, Unisoc UMS9117)** nhắm chạy game trên màn 240×320:
launcher kiểu S60, định dạng ảnh game riêng, và một runtime Java (J2ME) tự ship.

Điểm quan trọng nhất: **firmware gốc không có J2ME và không cài được .jar**, nên muốn chạy game
Java thì phải tự mang theo máy ảo. Trên PC đã chạy được; trên máy thật thì chưa.

```

```

## 2. Trạng thái đã kiểm (2026-12-06)

| Hạng mục | Trạng thái |
| --- | --- |
| Build host + ARM (`./build.sh`) | ✅ chạy được, không cần admin |
| Test host (`./build/mostest`) | ✅ **462 checks, 0 failure** (README còn ghi 132 — đã cũ) |
| Settings app (`src/ui/settings.c`) | ✅ 5 nhóm, 27 mục; DISPLAY + SYSTEM chạy thật, SOUND/STORAGE/SECURITY báo N/A |
| Lưu cài đặt | ✅ blob 29 byte qua `settings_read/write` (host+emulator = file, ARM = RAM) |
| Launcher 240×320 | ✅ render ra `build/frame.png` |
| J2ME runtime (Flint JVM + MIDP) trên PC | ✅ chạy jar gốc qua `build/j2merun.exe` |
| Bộ game mẫu | ✅ **100 jar** trong `sdcard/games/`, copy vào `build/games/` khi build |
| Ảnh ARM | ✅ `build/masstelos.elf` / `.bin` / `.dhtb` (link tại `0x80100000`) |
| Chạy trên điện thoại | ❌ chưa ai thử; panel tối vì driver còn stub |
| Driver UART / LCD / keypad | ❌ stub — **thiếu dump firmware, không được đoán địa chỉ** |
| J2ME trên ARM | ❌ chưa port (chỉ có bản PC) |

## 3. Cây file (để khỏi mò)

```
src/boot/        start_arm.S, link.ld
src/core/        string/printf/log freestanding, mos_settings (model + blob)
src/ui/          framebuffer, font 5x7, launcher, shell, settings app, đọc ảnh game
src/jvm/         parser class file + interpreter số nguyên (SNAKE-level)
src/platform/    host/ (PC), win32/ (cửa sổ giả lập), arm/ (payload, stub)
j2me/src/        lớp platform của Flint/MIDP cho PC — 5 file phải port sang ARM
tools/           mkclass, mkimage, jar2blob, elf2bin, flash, fb2png
tests/           test host + class fixture sinh tự động
docs/            ARCHITECTURE, BUILD_AND_FLASH, J2ME, J2ME_ROADMAP, hardware report
```

## 4. Lệnh phải chạy sau mỗi thay đổi

```bash
cd MasstelOS
./build.sh              # build host + ARM + payload + image
./build/mostest         # phải là "0 failure(s)"
./run.sh                # mở cửa sổ 240×320, bàn phím PC thay keypad
./play.sh sdcard/games/RetroSnake.jar   # chạy 1 jar lẻ
```

Nếu `./build.sh` đỏ: đọc lỗi đầu tiên, đừng sửa test cho xanh.

## 5. Hai blocker thật (đừng tưởng là bug)

1. **Không có J2ME trong firmware** (S30+/Mocor) → phải tự viết/port runtime. Đã có bản PC.
2. **Secure Boot**: mọi tầng kiểm chữ ký. Đường đi khả thi: ký lại boot0 kiểu type-0 bằng khoá
   riêng rồi vá dần từng tầng (đã xác minh trên Nokia 235 cùng họ chip), hoặc payload từ flash.
   Nhưng **chưa có dump TA-1272** → chưa biết offset patch, block trống, pinmap/keymap.
   Download mode nằm trong BootROM nên vẫn cứu máy được.

Hệ quả: mục tiêu đúng là **một OS cầm tay** (game, media, app từ thẻ), **không gọi điện** được —
stack cellular nằm trong kernel đã ký.

## 6. Việc tiếp theo (ưu tiên từ trên xuống, làm được ngay trên PC)

1. **Port `j2me/src` sang payload** — 5 mảnh, theo đúng thứ tự trong `docs/J2ME.md`:
   `FlintAPI::System`, `FlintAPI::IO`, `FlintAPI::Thread`, `board.Lcd`, boot.
   Bắt đầu bằng `board.Lcd` vẽ vào framebuffer của `src/ui` (không cần driver thật để test).
2. **Build J2ME cho ARM 32-bit.** `FieldValue`/`NativeMethod` giữ con trỏ trong `uint32_t`;
   **không được build 64-bit**, muốn 64-bit phải nới kiểu trước.
3. **Đưa `build/jars_blob.o` vào link ARM** — hiện 1.9 MB jar không nằm trong payload điện thoại.
4. **Âm thanh**: `board.Audio` chưa có → game chạy im lặng. Thêm native/stub khi cần.
5. **Driver thật** (UART/LCD/keypad): chỉ làm khi có dump TA-1272. Không suy đoán địa chỉ.
6. **Dọn tài liệu**: README ghi 132 test → sửa thành 462; ghi rõ `build/games/` có 100 jar.
7. **Settings còn thiếu driver** (xem `docs/SETTINGS.md` §6): backlight hook → BRIGHTNESS,
   idle timer → SCREEN TIMEOUT, `board.Audio` → cả nhóm SOUND, flash+FAT → STORAGE và
   lưu cài đặt bền, lock screen + secure store → SECURITY. UI đã sẵn, chỉ cần hook.

## 7. Quy tắc khi làm việc trong repo này

- Không commit JAR/thư mục giải nén của game bên thứ ba (`docs/J2ME_ROADMAP.md` nói rõ).
- Không bịa địa chỉ phần cứng, không "chắc là 0x…". Thiếu dump thì ghi là thiếu.
- Sửa xong phải chạy `./build.sh` + `./build/mostest`, báo `file:line` đã đụng và kết quả thật.
- Giữ code C/C++ freestanding: không thêm libc ngoài những gì `src/core` đã có.
- Test mới: thêm vào `tests/test_main.c` (assert kết quả bytecode chính xác), không nới assert cũ.

## 8. Cách nhận việc trong group chat

Gõ `@Francis đọc MasstelOS/HANDOFF.md rồi …` hoặc `@builders đọc HANDOFF.md, chia nhau làm mục 6.1
và 6.2`. Nhóm builders chạy song song: mỗi người một file/thư mục, khoá file tự chặn ghi đè.
