# HANDOFF — MasstelOS (đọc file này trước khi sửa gì)

File này để **các AI trong team (Francis, Vera, Max) đọc trước khi nhận việc**, biết cái gì đã
chạy được, cái gì còn thiếu, và việc tiếp theo là gì. Số liệu bên dưới lấy từ lần chạy thật
ngày 2026-12-06 trên máy này, không phải ước lượng.

## 1. Đây là cái gì

Payload OS cho **Nokia 215 4G (TA-1272, Unisoc UMS9117)** nhắm chạy game trên màn 240×320:
launcher kiểu S60, định dạng ảnh game riêng, và nhánh MCR (runtime MRE/VXP).

Điểm quan trọng nhất: **firmware gốc không có runtime nào để tái dùng**, nên muốn chạy game
thì phải tự mang theo runtime. Nhánh MCR (MRE/VXP) chạy trên PC; trên máy thật thì chưa.
Toàn bộ nhánh J2ME (Flint JVM, MIDP, `play.sh`, `j2me/`) đã bị xoá.

```

```

## 2. Trạng thái đã kiểm (2026-12-06)

| Hạng mục | Trạng thái |
| --- | --- |
| Build host + ARM (`./build.sh`) | ✅ chạy được, không cần admin |
| Test host (`./build/mostest`) | ✅ **805 checks, 0 failure** (MCR: 1804 + 46) — số mới nhất xem `HANDOFF_2026-12-17.md` |
| Settings app (`src/ui/settings.c`) | ✅ 5 nhóm, 27 mục; DISPLAY + SYSTEM chạy thật, SOUND/STORAGE/SECURITY báo N/A |
| Lưu cài đặt | ✅ blob 29 byte qua `settings_read/write` (host+emulator = file, ARM = RAM) |
| Launcher 240×320 | ✅ render ra `build/frame.png` |
| Ảnh ARM | ✅ `build/masstelos.elf` / `.bin` / `.dhtb` (link tại `0x80100000`) |
| Chạy trên điện thoại | ❌ chưa ai thử. Cách nạp vào RAM qua FDL: `docs/hardware/TA1272_FPDOOM_BRINGUP.md` |
| Driver LCD / đèn nền / keypad | 🟡 (2026-12-18) CODE + BUILD theo fpdoom (public domain), chưa DEVICE VERIFIED; xem `docs/hardware/TA1272_FPDOOM_BRINGUP.md` |
| Driver UART | ❌ chưa có |
| MCR (MRE/VXP) trên host | ✅ chạy `Tank City 240x320.vxp` dưới Unicorn, xuất PNG (Phase 4) |

## 3. Cây file (để khỏi mò)

```
src/boot/        start_arm.S, link.ld
src/core/        string/printf/log freestanding, mos_settings (model + blob)
src/ui/          framebuffer, font 5x7, launcher, shell, settings app, đọc ảnh game
src/jvm/         parser class file + interpreter số nguyên (SNAKE-level)
src/platform/    host/ (PC), win32/ (cửa sổ giả lập), arm/ (payload, stub)
tools/           mkclass, mkimage, elf2bin, flash, fb2png, mcr_host
tests/           test host + class fixture sinh tự động
docs/            ARCHITECTURE, BUILD_AND_FLASH, mcr/ (MRE/VXP), hardware report
```

## 4. Lệnh phải chạy sau mỗi thay đổi

```bash
cd MasstelOS
./build.sh              # build host + ARM + payload + image
./build/mostest         # phải là "0 failure(s)"
./run.sh                # mở cửa sổ 240×320, bàn phím PC thay keypad
```

Nếu `./build.sh` đỏ: đọc lỗi đầu tiên, đừng sửa test cho xanh.

## 5. Hai blocker thật (đừng tưởng là bug)

1. **Firmware không có runtime để tái dùng** (S30+/Mocor) → phải tự viết runtime. Nhánh MCR đang làm việc đó.
2. **Secure Boot**: mọi tầng kiểm chữ ký. Đường đi khả thi: ký lại boot0 kiểu type-0 bằng khoá
   riêng rồi vá dần từng tầng (đã xác minh trên Nokia 235 cùng họ chip), hoặc payload từ flash.
   Nhưng **chưa có dump TA-1272** → chưa biết offset patch, block trống, pinmap/keymap.
   Download mode nằm trong BootROM nên vẫn cứu máy được.

Hệ quả: mục tiêu đúng là **một OS cầm tay** (game, media, app từ thẻ), **không gọi điện** được —
stack cellular nằm trong kernel đã ký.

## 6. Việc tiếp theo (ưu tiên từ trên xuống, làm được ngay trên PC)

1. **Phase 5 của MCR**: hàng đợi sự kiện, ABI callback, đồng hồ ảo, rồi trả lời câu hỏi
   "game có rời màn splash không" (xem `docs/mcr/`).
2. **Âm thanh**: loa TA-1272 đã có driver, MP3/WAV/MIDI, nhạc trong game và trình nghe nhạc;
   cần nghe thử trên máy thật (`docs/hardware/TA1272_AUDIO_RESEARCH.md`). Tai nghe chưa có.
3. **Driver thật** (UART/LCD/keypad): chỉ làm khi có dump TA-1272. Không suy đoán địa chỉ.
4. **Dọn tài liệu**: số test trong README/HANDOFF phải khớp lần chạy thật.
5. **Settings còn thiếu driver** (xem `docs/SETTINGS.md` §6): backlight hook → BRIGHTNESS,
   idle timer → SCREEN TIMEOUT, nhạc chuông → các mục SOUND còn lại, flash+FAT → STORAGE và
   lưu cài đặt bền, lock screen + secure store → SECURITY. UI đã sẵn, chỉ cần hook.

## 7. Quy tắc khi làm việc trong repo này

- Không commit file game bên thứ ba (`.vxp`, `.jar`) hay thư mục giải nén của nó.
- Không bịa địa chỉ phần cứng, không "chắc là 0x…". Thiếu dump thì ghi là thiếu.
- Sửa xong phải chạy `./build.sh` + `./build/mostest`, báo `file:line` đã đụng và kết quả thật.
- Giữ code C/C++ freestanding: không thêm libc ngoài những gì `src/core` đã có.
- Test mới: thêm vào `tests/test_main.c` (assert kết quả bytecode chính xác), không nới assert cũ.

## 8. Cách nhận việc trong group chat

Gõ `@Francis đọc MasstelOS/HANDOFF.md rồi …` hoặc `@builders đọc HANDOFF.md, chia nhau làm mục 6.1
và 6.2`. Nhóm builders chạy song song: mỗi người một file/thư mục, khoá file tự chặn ghi đè.
