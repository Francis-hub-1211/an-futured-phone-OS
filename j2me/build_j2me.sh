#!/usr/bin/env bash
# Build the PC J2ME player: Flint JVM + MIDP shim + the MasstelOS Win32 platform.
#
#   j2me/build_j2me.sh          -> build/j2merun.exe (+ the jars it needs next to it)
#   j2me/build_j2me.sh --jars   -> also rebuild java.base/midp from j2me/java (needs a JDK)
#
# The VM keeps object references in 32-bit slots (uint32_t), so the host build is
# 32-bit. The compiler is a portable MinGW-w64 in .tools/mingw32 (no system install).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BUILD_JARS=0
[ "${1:-}" = "--jars" ] && BUILD_JARS=1

GXX="${GXX:-$ROOT/.tools/mingw32/mingw32/bin/g++.exe}"
GCC="${GCC:-$ROOT/.tools/mingw32/mingw32/bin/gcc.exe}"
if [ ! -x "$GXX" ]; then
    echo "error: MinGW-w64 not found at $GXX" >&2
    echo "  see docs/J2ME.md for how it is installed" >&2
    exit 1
fi

# ---- Java libraries (only when asked; the jars are part of the project) ----
if [ "$BUILD_JARS" = "1" ]; then
    JDK="${JDK:-$ROOT/.tools/jdk/jdk-21.0.13.1+2}"
    if [ ! -x "$JDK/bin/javac.exe" ] && [ ! -x "$JDK/bin/javac" ]; then
        echo "error: JDK 17+ not found at $JDK (set JDK=...)" >&2
        exit 1
    fi
    JAVAC="$JDK/bin/javac"
    JAR="$JDK/bin/jar"
    mkdir -p j2me/lib
    echo "== java.base =="
    rm -rf j2me/java/FlintJDK/bin/run
    mkdir -p j2me/java/FlintJDK/bin/run
    for m in java.base flint.io flint.net flint.drawing; do
        "$JAVAC" -nowarn -XDstringConcat=inline --release 17 -encoding UTF-8 \
            -d j2me/java/FlintJDK/bin/run --module "$m" --module-source-path j2me/java/FlintJDK/src
        "$JAR" --create --file "j2me/lib/$m.jar" --manifest j2me/java/FlintJDK/META-INF/MANIFEST.MF \
            -0 -C "j2me/java/FlintJDK/bin/run/$m" .
    done
    echo "== midp =="
    rm -rf j2me/java/midp/bin
    mkdir -p j2me/java/midp/bin
    "$JAVAC" -nowarn -g -XDstringConcat=inline --system=none -encoding UTF-8 \
        --module-path j2me/lib/java.base.jar -cp "j2me/lib/*" -d j2me/java/midp/bin \
        $(find j2me/java/midp -name '*.java')
    "$JAR" c0f j2me/lib/midp.jar -C j2me/java/midp/bin .
fi

# ---- the player ----
INC="-Ij2me/flint/vm/inc -Ij2me/flint/native_base/inc -Ij2me/flint/native_common/inc \
     -Ij2me/flint/native_draw/inc -Ij2me/flint/j2me -Ij2me/flint -Ij2me/src"

FLINT_SRCS="j2me/flint/vm/src/*.cpp \
            j2me/flint/native_base/src/*.cpp \
            j2me/flint/native_common/src/*.cpp \
            j2me/flint/native_draw/src/*.cpp \
            j2me/flint/j2me/j2me_jar.cpp \
            j2me/flint/j2me/flint_native_png.cpp \
            j2me/flint/j2me/flint_native_pix.cpp"
# The standalone player uses host_ui.cpp (its own window) and j2me_host_main.cpp.
# os_ui.cpp and j2me_embed.cpp are the in-OS backend, linked into the emulator by
# build.sh instead, so they are not part of this link.
HOST_SRCS="j2me/src/flint_system_host.cpp j2me/src/flint_io_host.cpp \
           j2me/src/flint_thread_host.cpp j2me/src/host_ui.cpp \
           j2me/src/j2me_host_main.cpp"

echo "== j2merun (32-bit) =="
mkdir -p build
# miniz is C: g++ would compile .c as C++ and reject its tentative definitions.
$GCC -O2 -c j2me/flint/miniz.c -o build/miniz.o
$GXX -std=c++20 -g -O2 -fno-exceptions -fno-rtti -fpermissive \
     $INC $FLINT_SRCS $HOST_SRCS build/miniz.o \
     -o build/j2merun.exe -static -static-libgcc \
     -luser32 -lgdi32 -lole32 2>&1 | tail -40

# The jars live next to the exe: the class path is resolved from there.
cp j2me/lib/java.base.jar j2me/lib/flint.io.jar j2me/lib/flint.net.jar \
   j2me/lib/flint.drawing.jar j2me/lib/midp.jar build/

echo "OK: build/j2merun.exe"
