#!/usr/bin/env bash
# MRE runtime benchmark: how fast the MCR interpreter runs game code, and how
# fast the runtime's own graphics paths are.
#
#   tools/mrebench.sh            # build guest + host, run, print the table
#   FRAMES=200 tools/mrebench.sh
#
# The guest workload (tools/mrebench/game.c) is compiled for ARMv5TE as ARM and
# as Thumb with clang + ld.lld (like tools/mkarmprog.sh), and natively into the
# benchmark as the reference: every guest frame is checked pixel for pixel
# against the native one, so a faster interpreter that computes a wrong answer
# fails here instead of looking good.
#
# The OS sources are built like the payload (-ffreestanding -fno-builtin) and
# with auto-vectorizing off, because the phone (ARM, no NEON) and wasm32 run
# them scalar. Numbers are host x86 time: compare runs with each other, not
# with the phone.
set -euo pipefail
cd "$(dirname "$0")/.."
CC=${CC:-clang}
OBJCOPY=${OBJCOPY:-llvm-objcopy}
READELF=${READELF:-llvm-readelf}
# KEEP=dir keeps the build there (for a profiler); otherwise a temp dir.
if [ -n "${KEEP:-}" ]; then
    OUT="$KEEP"; rm -rf "$OUT"; mkdir -p "$OUT"
else
    OUT=$(mktemp -d)
    trap 'rm -rf "$OUT"' EXIT
fi
G="$OUT/guest"
mkdir -p "$G"

GFLAGS="--target=armv5te-none-eabi -mfloat-abi=soft -O2 -ffreestanding -fno-pic \
        -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-stack-protector \
        -Itests/mcr/armprog"
GLDFLAGS="--target=armv5te-none-eabi -nostdlib -fuse-ld=lld -Wl,-T,tools/mrebench/link.ld -Wl,-e,0"
for mode in arm thumb; do
    $CC $GFLAGS -m$mode -c tools/mrebench/game.c -o "$G/g_$mode.o"
    $CC $GFLAGS -m$mode -c tests/mcr/armprog/rt.c -o "$G/rt_$mode.o"
    $CC $GFLAGS -m$mode -c tools/mrebench/rt_extra.c -o "$G/rx_$mode.o"
    $CC $GLDFLAGS -o "$G/$mode.elf" "$G/g_$mode.o" "$G/rt_$mode.o" "$G/rx_$mode.o"
    $OBJCOPY -O binary "$G/$mode.elf" "$G/$mode.bin"
    $READELF -s "$G/$mode.elf" > "$G/$mode.sym"
done
python3 - "$G" <<'EOF'
import sys, os
out = sys.argv[1]
def sym(mode, name):
    for line in open(os.path.join(out, mode + ".sym")):
        p = line.split()
        if len(p) == 8 and p[3] == "FUNC" and p[7] == name:
            return int(p[1], 16)
    raise SystemExit("missing " + name)
L = []
for mode in ("arm", "thumb"):
    data = open(os.path.join(out, mode + ".bin"), "rb").read()
    L.append("static const unsigned char guest_%s[] = {%s};" % (mode, ",".join(str(b) for b in data)))
    L.append("#define GUEST_%s_INIT 0x%08xu" % (mode.upper(), sym(mode, "game_init")))
    L.append("#define GUEST_%s_FRAME 0x%08xu" % (mode.upper(), sym(mode, "game_frame")))
open(os.path.join(out, "guest.h"), "w").write("\n".join(L) + "\n")
EOF

FILES=$(python3 - <<'EOF'
import re
s = open('build.sh').read()
common = re.search(r'COMMON="(.*?)"', s, re.S).group(1)
mcr = re.search(r'MCR_SRC="(.*?)"', s, re.S).group(1)
print(' '.join(common.replace('$MCR_SRC', mcr).replace('\\', ' ').split()))
EOF
)
for f in $FILES; do
    $CC -std=c11 -O2 ${EXTRA_CFLAGS:-} -ffreestanding -fno-builtin -fno-vectorize -fno-slp-vectorize -Isrc/include \
        -c "$f" -o "$OUT/$(echo "$f" | tr / _).o" &
done
wait
$CC -std=c11 -O2 -fno-vectorize -fno-slp-vectorize -c tools/mrebench/game.c -o "$OUT/native_game.o"
$CC -std=gnu11 -O2 -Isrc/include -I"$G" -c tools/mrebench.c -o "$OUT/mrebench.o"
$CC -o "$OUT/mrebench" "$OUT"/*.o
"$OUT/mrebench"
