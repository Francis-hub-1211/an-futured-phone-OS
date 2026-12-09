# MCR — Hướng dẫn build và test

## 1. Build toàn bộ (đã chạy được)

```bash
./build.sh
```

Kết quả cuối (bản chạy 2026-12-09):

```
576 checks, 0 failure(s)          <- build/mostest (bộ test MasstelOS)
mcr tests: 505 checks, 0 failure(s)  <- build/mcrtest (bộ test MCR)
OK: build/masstelos.dhtb, build/games.img, build/frame.png
```

`build.sh` đã có sẵn 2 dòng cho MCR:

```sh
$ZIG $CFLAGS -o build/mcrtest $COMMON tests/mcr/mcr_test.c
...
./build/mcrtest
```

`MCR_SRC` được thêm vào `COMMON`, nên MCR cũng vào payload ARM
(`build/masstelos.elf` → `.bin` → `.dhtb`).

## 2. Chỉ build và chạy test MCR

```bash
export PYTHONPATH=.tools/py
MCR="src/mcr/core/mcr_core.c src/mcr/core/mcr_time.c src/mcr/memory/mcr_mem.c \
     src/mcr/parser/mcr_parser.c src/mcr/parser/mcr_validate.c \
     src/mcr/graphics/mcr_gfx.c src/mcr/input/mcr_input.c \
     src/mcr/filesystem/mcr_fs.c src/mcr/resources/mcr_res.c \
     src/mcr/api/mcr_api.c src/mcr/backend/mcr_backend.c \
     src/mcr/loader/mcr_app.c src/mcr/audio/mcr_audio.c \
     src/mcr/diagnostics/mcr_diag.c"
py -3 -m ziglang cc -std=c11 -Wall -Wextra -O2 -Isrc/include \
  -o build/mcrtest $MCR src/ui/fb.c src/ui/font5x7.c src/core/mos_string.c \
  tests/mcr/mcr_test.c
./build/mcrtest
```

Test tự dựng VXP trong RAM (ELF32 + `.vm_res` + `vm_entry`), không cần file ngoài.
Test in một dòng cho mỗi nhóm, và dòng cuối `mcr tests: N checks, M failure(s)`.

## 3. Đo kích thước MCR cho ARM

```bash
export PYTHONPATH=.tools/py
ARMFLAGS="-target arm-freestanding-eabi -mcpu=cortex_a7 -marm -mfloat-abi=soft \
 -ffreestanding -fno-builtin -fno-pic -fno-stack-protector -nostdlib \
 -DMOS_FREESTANDING -O2 -Isrc/include"
mkdir -p build/mcrarm
for f in src/mcr/*/*.c; do
  py -3 -m ziglang cc $ARMFLAGS -c -o build/mcrarm/$(basename $f .c).o $f
done
py -3 tools/mcr_size.py build/mcrarm
```

Công cụ:

- `tools/mcr_size.py <dir>` — cộng `.text/.rodata/.data/.bss` của các object.
- `tools/elf_sizes.py <elf> [chuỗi]` — liệt kê section của một ELF32, kiểm tra chuỗi.

Kết quả đo được (2026-12-09):

```
objects=14 text=35876 rodata=464 data=0 bss=12
flash(.text+.rodata+.data)=36340 static_ram(.data+.bss)=12
```

## 4. Ghi chú kỹ thuật

- Không cần `arm-none-eabi-gcc`; dùng Zig đã có trong repo (`.tools/py` + `-m ziglang`).
- Không dùng libc, không `malloc`: MCR build được cả host và ARM với cùng nguồn.
- Trên Windows, `build/mcrtest` là `.exe`; Git Bash chạy `./build/mcrtest` bình thường.
- Nếu `mosemu.exe` đang chạy, bước link win32 có thể báo "Permission denied": đóng
  emulator rồi build lại.
