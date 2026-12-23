#!/usr/bin/env bash
# MasstelOS build: host runner, tests, ARM payload, game image.
#
# Needs no system compiler: Zig is installed into .tools/py as a Python package
# (see docs/BUILD_AND_FLASH.md). Everything else is Python.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

# Relative on purpose: native Windows Python does not understand MSYS paths
# like /c/Users/..., and we already changed into $ROOT.
export PYTHONPATH=".tools/py${PYTHONPATH:+;$PYTHONPATH}"
# Prefer a Python that actually runs: on Windows "python3" is often the Microsoft
# Store alias, which exists on PATH but exits with an error.
PY=""
for candidate in python python3 py; do
    if command -v "$candidate" >/dev/null 2>&1 && "$candidate" -c "import sys" >/dev/null 2>&1; then
        PY="$candidate"
        break
    fi
done
if [ -z "$PY" ]; then
    echo "error: no working python found" >&2
    exit 1
fi

# Compiler: Zig (pip package) first; otherwise a system clang with lld, which is
# what Linux/cloud machines usually have and where pip may be blocked.
# ARM_TARGET holds the flags that differ between the two for the payload.
# No unaligned loads or stores: with the MMU off (masstelos.dhtb) all memory is
# strongly ordered and an unaligned access is a data abort, which stops the
# phone. Zig, and clang from version 19, would emit them by default.
if $PY -m ziglang version >/dev/null 2>&1; then
    ZIG="$PY -m ziglang cc"
    ARM_TARGET="-target arm-freestanding-eabi -mcpu=cortex_a7+strict_align"
elif command -v clang >/dev/null 2>&1 && command -v ld.lld >/dev/null 2>&1; then
    echo "note: zig not found, using system clang + lld"
    ZIG="clang"
    ARM_TARGET="--target=arm-none-eabi -mcpu=cortex-a7 -mno-unaligned-access -fuse-ld=lld"
else
    echo "error: no compiler. Install zig or clang+lld:" >&2
    echo "  $PY -m pip install --target .tools/py ziglang" >&2
    exit 1
fi
mkdir -p build tests/data

echo "== class fixtures =="
$PY tools/mkclass.py --out-dir tests/data
# zlib streams (one per DEFLATE block type) and a packed VXP container
$PY tools/mkzlib.py --out tests/data/zlib_fixtures.h

CFLAGS="-std=c11 -Wall -Wextra -O2 -Isrc/include"
# MCR (MRE/VXP compatibility runtime). Freestanding like the rest: no libc, no
# malloc, so the same sources build for the host tests and the ARM payload.
MCR_SRC="src/mcr/core/mcr_core.c src/mcr/core/mcr_time.c \
         src/mcr/memory/mcr_mem.c \
         src/mcr/container/mcr_inflate.c src/mcr/container/mcr_container.c \
         src/mcr/parser/mcr_parser.c src/mcr/parser/mcr_validate.c \
         src/mcr/graphics/mcr_gfx.c src/mcr/input/mcr_input.c \
         src/mcr/filesystem/mcr_fs.c src/mcr/resources/mcr_res.c \
         src/mcr/api/mcr_api.c src/mcr/backend/mcr_backend.c \
         src/mcr/loader/mcr_app.c src/mcr/audio/mcr_audio.c \
         src/mcr/exec/mcr_arm.c src/mcr/exec/mcr_thumb.c \
         src/mcr/runtime/mre_runtime.c src/mcr/runtime/mre_loader.c \
         src/mcr/runtime/mre_api.c src/mcr/runtime/mre_mem.c \
         src/mcr/runtime/mre_gfx.c src/mcr/runtime/mre_event.c \
         src/mcr/runtime/mre_input.c src/mcr/runtime/mre_timer.c src/mcr/runtime/mre_sound.c \
         src/mcr/runtime/mre_res.c src/mcr/runtime/mre_jpeg.c src/mcr/runtime/mre_img.c src/mcr/runtime/mre_text.c \
         src/mcr/runtime/mre_lifecycle.c src/mcr/runtime/mre_fs.c \
         src/mcr/runtime/mre_api_gfx.c src/mcr/runtime/mre_api_sys.c src/mcr/runtime/mre_fmt.c src/mcr/runtime/mre_api_dev.c \
         src/mcr/diagnostics/mcr_diag.c"
COMMON="src/core/mos_string.c src/core/mos_pwrkey.c src/core/mos_time.c src/core/mos_usblog.c src/core/mos_fat.c src/core/mos_printf.c src/core/mos_log.c src/audio/mos_audio.c src/audio/mos_audio_out.c src/audio/mos_mp3.c src/audio/mos_clip.c src/audio/mos_player.c \
        src/core/mos_settings.c src/core/mos_sd.c src/core/mos_store.c \
        src/core/mos_hw.c src/core/mos_cap.c src/board/board_ta1272.c \
        src/board/ta1272_drivers.c src/drivers/kpd_matrix.c src/drivers/lcd_dcs.c src/drivers/lcd_gc9305.c src/drivers/pmic_sc2720.c src/drivers/spk_sc2720.c \
        src/ui/fb.c src/ui/font5x7.c src/ui/image.c src/ui/launcher.c src/ui/shell.c src/ui/snake.c \
        src/ui/settings.c src/ui/apps.c \
        src/ui/text.c src/ui/font_data.c src/ui/icon_data.c src/ui/i18n.c \
        src/jvm/classfile.c src/jvm/vm.c src/jvm/natives.c src/jvm/game.c \
        $MCR_SRC"

echo "== host runner =="
$ZIG $CFLAGS -o build/moshost $COMMON src/platform/host/host_main.c

# Interactive window + real keyboard, so the OS can be tried without a phone.
# Windows only (GDI); on other hosts the file is simply skipped.
if uname -s 2>/dev/null | grep -qiE 'mingw|msys|cygwin'; then
    echo "== desktop emulator (32-bit) =="
    # Built with the portable i686 MinGW-w64 in .tools: the ARM cross build
    # cannot produce a Windows PE, and the emulator must be a 32-bit binary.
    GXX32="$ROOT/.tools/mingw32/mingw32/bin/g++.exe"
    GCC32="$ROOT/.tools/mingw32/mingw32/bin/gcc.exe"
    if [ ! -x "$GXX32" ] || [ ! -x "$GCC32" ]; then
        echo "skip: .tools/mingw32 not installed (needed for the Windows emulator)"
    else
        mkdir -p build/obj32
        rm -f build/obj32/*.o
        for src in $COMMON src/platform/win32/win32_main.c; do
            $GCC32 -std=c11 -O2 -Wall -Wextra -Isrc/include \
                -c "$src" -o "build/obj32/$(basename "$src" .c).o"
        done
        $GCC32 -O2 -Wall -Wextra -Isrc/include build/obj32/*.o \
            -o build/mosemu.exe -static -static-libgcc -luser32 -lgdi32 -lole32
        # No "rm -f build/mosemu" here: on MSYS/Git Bash that name also matches
        # and deletes the mosemu.exe we just linked (coreutils strips the
        # .exe suffix), which is why the emulator went missing after builds.
    fi
fi

echo "== tests =="
$ZIG $CFLAGS -DMOS_SELFTEST -o build/mostest $COMMON src/platform/arm/aeabi.c tests/test_main.c

# MCR has its own suite: it builds VXP images in memory and drives the runtime
# end to end, so a regression in MCR cannot hide behind the OS tests.
$ZIG $CFLAGS -Itests/data -o build/mcrtest $COMMON tests/mcr/mcr_test.c \
    tests/mcr/armprog/prog.c tests/mcr/armprog/mix_arm.c tests/mcr/armprog/mix_thumb.c

# Memory card file system: the C driver run on images made and checked by
# independent Python tools (tests/fat/run.py), power cuts included.
$ZIG $CFLAGS -o build/fattest $COMMON tests/fat/fat_test.c

# Read-only probe: points the real parser and validator at a file on disk and
# prints what MCR would do with it. Runs no guest code and does not modify the
# file. Build/mcrprobe "path/to/app.vxp"
# Inflate + container suite: fixture-driven, no game file needed.
$ZIG $CFLAGS -Itests/data -o build/mcrpacktest tests/mcr/mcr_pack_test.c \
    src/mcr/core/mcr_core.c src/mcr/container/mcr_inflate.c \
    src/mcr/container/mcr_container.c

$ZIG $CFLAGS -o build/mcrprobe tools/mcr_probe.c \
    src/mcr/core/mcr_core.c src/mcr/parser/mcr_parser.c \
    src/mcr/parser/mcr_validate.c src/mcr/backend/mcr_backend.c \
    src/mcr/container/mcr_inflate.c src/mcr/container/mcr_container.c \
    src/core/mos_string.c

# Headless MRE runner: runs one .vxp with a virtual clock, scripted keys and
# screenshots (build/mrerun game.vxp --ms 8000 --keys 3000:ok --shots 2000).
$ZIG $CFLAGS -o build/mrerun $COMMON tools/mre_run.c

# End-to-end driver simulation: runs the real LCD + keypad drivers with mock
# bus backends and renders the OS into a panel GRAM. SIMULATED, not on-device.
$ZIG $CFLAGS -o build/driver_sim $COMMON tools/driver_sim.c

echo "== ARM payload =="
# The phone's own pin table, if given (PINMAP=path/to/pinmap.bin): it comes
# from the user's firmware and is never committed (tools/mkpinmap.py).
mkdir -p build
$PY tools/mkpinmap.py ${PINMAP:+"$PINMAP"} build/t117_pinmap.c
ARMFLAGS="$ARM_TARGET -marm -mfloat-abi=soft \
          -ffreestanding -fno-builtin -fno-pic -fno-stack-protector \
          -nostdlib -DMOS_FREESTANDING -O2 -Isrc/include"
$ZIG $ARMFLAGS -c -o build/align_probe.o src/platform/arm/aeabi.c
$PY tools/check_align.py build/align_probe.o
$ZIG $ARMFLAGS -Wl,-T,src/boot/link.ld -Wl,--gc-sections \
     -o build/masstelos.elf src/boot/start_arm.S src/boot/vectors.S $COMMON src/platform/arm/arm_main.c \
     src/platform/arm/t117_hw.c src/platform/arm/t117_irq.c src/platform/arm/t117_audio.c src/platform/arm/aeabi.c build/t117_pinmap.c
$PY tools/elf2bin.py build/masstelos.elf build/masstelos.bin
# The phone's loaders expect a 0x200-byte DHTB header and enter at +0x200.
$PY tools/mkdhtb.py build/masstelos.bin build/masstelos.dhtb
# The same payload with the MMU and data cache on (fpdoom's setup, see
# t117_hw.c). Not yet run on a TA-1272: keep masstelos.dhtb as the fallback.
$ZIG $ARMFLAGS -DMOS_DCACHE -Wl,-T,src/boot/link.ld -Wl,--gc-sections \
     -o build/masstelos-dcache.elf src/boot/start_arm.S src/boot/vectors.S $COMMON src/platform/arm/arm_main.c \
     src/platform/arm/t117_hw.c src/platform/arm/t117_irq.c src/platform/arm/t117_audio.c src/platform/arm/aeabi.c build/t117_pinmap.c
$PY tools/elf2bin.py build/masstelos-dcache.elf build/masstelos-dcache.bin
$PY tools/mkdhtb.py build/masstelos-dcache.bin build/masstelos-dcache.dhtb

echo "== game image =="
# SNAKE is the one game written for this VM's subset (static ints + natives).
# Ship an empty game image: a fresh phone has no games, the user adds their
# own. The launcher and both engines (Java and VXP) stay in the build; only the
# bundled demo games (SNAKE/SAMPLE/NOENTRY) were dropped. tools/mkgame.py and
# the test fixtures under tests/data remain for tests.
$PY tools/mkimage.py --out build/games.img

echo "== tests =="
./build/mostest
./build/mcrtest
./build/mcrpacktest
$PY tests/fat/run.py build/fattest

echo "== ui frame =="
./build/moshost --image build/games.img --ppm build/frame.ppm >/dev/null
$PY tools/fb2png.py build/frame.ppm build/frame.png

echo "== driver simulation (mock bus, real drivers) =="
./build/driver_sim --image build/games.img --keys down,ok --ppm build/driver_sim.ppm
$PY tools/fb2png.py build/driver_sim.ppm build/driver_sim.png

echo "OK: build/masstelos.dhtb, build/games.img, build/frame.png, build/driver_sim.png"
