#!/usr/bin/env bash
# Builds and runs tools/bench.c. The OS sources are compiled the way the ARM
# payload and the web build compile them (-ffreestanding -fno-builtin), so the
# compiler cannot replace our loops with the host libc, and with auto-vectorizing
# off, since the ARM payload (soft-float, no NEON) and wasm32 (no SIMD) run these
# loops scalar. bench.c alone uses libc.
set -e
cd "$(dirname "$0")/.."
CC=${CC:-clang}
OUT=$(mktemp -d)
FILES=$(python3 - <<'EOF'
import re
s = open('build.sh').read()
common = re.search(r'COMMON="(.*?)"', s, re.S).group(1)
mcr = re.search(r'MCR_SRC="(.*?)"', s, re.S).group(1)
print(' '.join(common.replace('$MCR_SRC', mcr).replace('\\', ' ').split()))
EOF
)
for f in $FILES; do
    $CC -std=c11 -O2 -ffreestanding -fno-builtin -fno-vectorize -fno-slp-vectorize -Isrc/include -c "$f" \
        -o "$OUT/$(echo "$f" | tr / _).o"
done
$CC -std=gnu11 -O2 -Isrc/include -c tools/bench.c -o "$OUT/bench.o"
$CC -o "$OUT/bench" "$OUT"/*.o
"$OUT/bench"
rm -rf "$OUT"
