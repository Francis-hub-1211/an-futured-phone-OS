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

if ! $PY -m ziglang version >/dev/null 2>&1; then
    echo "error: zig toolchain missing." >&2
    echo "  $PY -m pip install --target .tools/py ziglang" >&2
    exit 1
fi

ZIG="$PY -m ziglang cc"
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
         src/mcr/diagnostics/mcr_diag.c"
COMMON="src/core/mos_string.c src/core/mos_printf.c src/core/mos_log.c \
        src/core/mos_settings.c \
        src/core/mos_hw.c src/core/mos_cap.c src/board/board_ta1272.c \
        src/ui/fb.c src/ui/font5x7.c src/ui/image.c src/ui/launcher.c src/ui/shell.c \
        src/ui/settings.c src/ui/apps.c \
        src/jvm/classfile.c src/jvm/vm.c src/jvm/natives.c src/jvm/game.c \
        $MCR_SRC"

echo "== jar image =="
# Every .jar in sdcard/games is packed into one MOSIMG01 image and embedded in
# the OS binaries (see build/jars_blob.S), so the games live inside the OS.
JAR_GAMES=()
shopt -s nullglob
for jar in sdcard/games/*.jar; do
    JAR_GAMES+=(--game "$(basename "$jar" .jar):$jar")
done
shopt -u nullglob
if [ "${#JAR_GAMES[@]}" -gt 0 ]; then
    $PY tools/mkimage.py --out build/jars.img "${JAR_GAMES[@]}"
    # The OS games folder: the same jars as plain files next to the OS, so the
    # folder is browsable. The embedded copy restores anything deleted there.
    mkdir -p build/games
    cp sdcard/games/*.jar build/games/
else
    echo "no .jar in sdcard/games, embedding an empty jar image"
    $PY tools/mkimage.py --out build/jars.img
fi
# Two symbol names on purpose: the ELF/ARM and Zig links use the plain name,
# while the i686 MinGW PE link prefixes C identifiers with an underscore, so the
# blob must also export _mos_jars_image / _mos_jars_image_end or the desktop
# emulator link dies with "undefined reference to `mos_jars_image'".
cat > build/jars_blob.S <<'EOF'
    .section .rodata
    .balign 4
    .globl mos_jars_image
    .globl mos_jars_image_end
    .globl _mos_jars_image
    .globl _mos_jars_image_end
mos_jars_image:
_mos_jars_image:
    .incbin "build/jars.img"
mos_jars_image_end:
_mos_jars_image_end:
EOF

echo "== host runner =="
$ZIG $CFLAGS -o build/moshost $COMMON src/platform/host/host_main.c

# Interactive window + real keyboard, so the OS can be tried without a phone.
# Windows only (GDI); on other hosts the file is simply skipped.
if uname -s 2>/dev/null | grep -qiE 'mingw|msys|cygwin'; then
    echo "== desktop emulator (32-bit, J2ME linked in) =="
    # The Flint VM keeps object references in 32-bit slots, so the emulator is
    # built with the portable i686 MinGW-w64 in .tools and the game runs inside
    # the OS process instead of in a separate player.
    GXX32="$ROOT/.tools/mingw32/mingw32/bin/g++.exe"
    GCC32="$ROOT/.tools/mingw32/mingw32/bin/gcc.exe"
    if [ ! -x "$GXX32" ] || [ ! -x "$GCC32" ]; then
        echo "skip: .tools/mingw32 not installed (see docs/J2ME.md)"
    else
        mkdir -p build/obj32
        rm -f build/obj32/*.o
        for src in $COMMON src/platform/win32/win32_main.c; do
            $GCC32 -std=c11 -O2 -Wall -Wextra -Isrc/include \
                -c "$src" -o "build/obj32/$(basename "$src" .c).o"
        done
        $GCC32 -c build/jars_blob.S -o build/obj32/jars_blob.o
        $GCC32 -O2 -c j2me/flint/miniz.c -o build/obj32/miniz.o
        $GXX32 -std=c++20 -g -O2 -fno-exceptions -fno-rtti -fpermissive \
            -Ij2me/flint/vm/inc -Ij2me/flint/native_base/inc \
            -Ij2me/flint/native_common/inc -Ij2me/flint/native_draw/inc \
            -Ij2me/flint/j2me -Ij2me/flint -Ij2me/src -Isrc/include \
            j2me/flint/vm/src/*.cpp \
            j2me/flint/native_base/src/*.cpp \
            j2me/flint/native_common/src/*.cpp \
            j2me/flint/native_draw/src/*.cpp \
            j2me/flint/j2me/j2me_jar.cpp \
            j2me/flint/j2me/flint_native_png.cpp \
            j2me/flint/j2me/flint_native_pix.cpp \
            j2me/src/flint_system_host.cpp j2me/src/flint_io_host.cpp \
            j2me/src/flint_thread_host.cpp j2me/src/os_ui.cpp \
            j2me/src/j2me_embed.cpp \
            build/obj32/*.o \
            -o build/mosemu.exe -static -static-libgcc -luser32 -lgdi32 -lole32
        # No "rm -f build/mosemu" here: on MSYS/Git Bash that name also matches
        # and deletes the mosemu.exe we just linked (coreutils strips the
        # .exe suffix), which is why the emulator went missing after builds.
        cp j2me/lib/java.base.jar j2me/lib/flint.io.jar j2me/lib/flint.net.jar \
           j2me/lib/flint.drawing.jar j2me/lib/midp.jar build/
    fi
fi

echo "== tests =="
$ZIG $CFLAGS -o build/mostest $COMMON tests/test_main.c

# MCR has its own suite: it builds VXP images in memory and drives the runtime
# end to end, so a regression in MCR cannot hide behind the OS tests.
$ZIG $CFLAGS -o build/mcrtest $COMMON tests/mcr/mcr_test.c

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

echo "== ARM payload =="
ARMFLAGS="-target arm-freestanding-eabi -mcpu=cortex_a7 -marm -mfloat-abi=soft \
          -ffreestanding -fno-builtin -fno-pic -fno-stack-protector \
          -nostdlib -DMOS_FREESTANDING -O2 -Isrc/include"
$ZIG $ARMFLAGS -Wl,-T,src/boot/link.ld -Wl,--gc-sections \
     -o build/masstelos.elf src/boot/start_arm.S $COMMON src/platform/arm/arm_main.c
$PY tools/elf2bin.py build/masstelos.elf build/masstelos.bin
# The phone's loaders expect a 0x200-byte DHTB header and enter at +0x200.
$PY tools/mkdhtb.py build/masstelos.bin build/masstelos.dhtb

echo "== game image =="
# SNAKE is the one game written for this VM's subset (static ints + natives).
$PY tools/mkgame.py --out build/games/snake.class
$PY tools/mkimage.py --out build/games.img \
    --game "SNAKE:build/games/snake.class" \
    --game "SAMPLE:tests/data/sample.class" \
    --game "NOENTRY:tests/data/noentry.class"

echo "== tests =="
./build/mostest
./build/mcrtest
./build/mcrpacktest

echo "== ui frame =="
./build/moshost --image build/games.img --ppm build/frame.ppm >/dev/null
$PY tools/fb2png.py build/frame.ppm build/frame.png

echo "== j2me player =="
# Optional: needs the portable MinGW-w64 in .tools (see docs/J2ME.md). The OS
# itself builds without it.
if [ -x .tools/mingw32/mingw32/bin/g++.exe ]; then
    ./j2me/build_j2me.sh
else
    echo "skip: .tools/mingw32 not installed"
fi

echo "OK: build/masstelos.dhtb, build/games.img, build/frame.png"
