#!/usr/bin/env bash
# Builds the browser emulator: the OS + MCR runtime compiled to WebAssembly
# (src/platform/web/web_main.c) and packed into one self-contained page,
# build/francis-os.html, with the wasm and build/games.img inlined.
#
#   PRELOAD_DIR=dir OUT=build/test.html tools/mkweb.sh
#       also puts every file of dir on the page's virtual memory card the
#       first time the page opens (each file once: one the user deletes stays
#       deleted). For a private test copy only: never point it at third-party
#       games for a page that will be shared or committed.
#
#   ./build.sh && tools/mkweb.sh        # needs clang with the wasm32 target + wasm-ld
#
# The OS sources are the same ones the ARM payload uses; only the platform
# file differs, so nothing here changes what runs on the phone.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
CC="${CC:-clang}"
PY="${PY:-python3}"
mkdir -p build

MCR_SRC=$(sed -n '/^MCR_SRC="/,/"$/p' build.sh | tr -d '\\"' | sed 's/MCR_SRC=//')
COMMON=$(sed -n '/^COMMON="/,/"$/p' build.sh | tr -d '\\"' | sed 's/COMMON=//; s/\$MCR_SRC//')

# 32 MiB linear memory: 8 MiB guest backing + 4 MiB for the opened .vxp + stack.
$CC --target=wasm32 -std=c11 -O2 -Wall -Wextra -ffreestanding -fno-builtin -nostdlib \
    -DMOS_FREESTANDING -Isrc/include \
    -Wl,--no-entry -Wl,--export-dynamic -Wl,--initial-memory=33554432 \
    -Wl,-z,stack-size=1048576 \
    -o build/francis-os.wasm $COMMON $MCR_SRC src/platform/web/web_main.c

if [ ! -f build/games.img ]; then
    echo "error: build/games.img missing, run ./build.sh first" >&2
    exit 1
fi

PRELOAD_DIR="${PRELOAD_DIR:-}" OUT="${OUT:-build/francis-os.html}" $PY - <<'PYEOF'
import base64, json, os, re
page = open("tools/web/shell.html", encoding="utf-8").read()
pre = []
d = os.environ.get("PRELOAD_DIR", "")
if d:
    for f in sorted(os.listdir(d)):
        path = os.path.join(d, f)
        if os.path.isfile(path):
            name = re.sub(r"^[0-9a-f]{8}-", "", f)    # upload prefixes
            pre.append({"n": name, "b": base64.b64encode(open(path, "rb").read()).decode()})
assert page.count("__PRELOAD__") == 1
page = page.replace("__PRELOAD__", json.dumps(pre))
wasm = base64.b64encode(open("build/francis-os.wasm", "rb").read()).decode()
img = base64.b64encode(open("build/games.img", "rb").read()).decode()
assert page.count("__WASM_B64__") == 1 and page.count("__IMG_B64__") == 1
page = page.replace("__WASM_B64__", wasm).replace("__IMG_B64__", img)
out = os.environ["OUT"]
open(out, "w", encoding="utf-8").write(page)
print("%s: %d bytes (wasm %d, %d preloaded file(s))" % (out, len(page), len(wasm) * 3 // 4, len(pre)))
PYEOF
