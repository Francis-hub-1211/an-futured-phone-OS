#!/usr/bin/env bash
# Build (if needed) and run MasstelOS in a window on this PC, with real keys.
#
#   ./run.sh                     launcher + build/games.img
#   ./run.sh --class game.class  run one class file directly
#
# Keys: arrows move, Enter/Space = OK, Backspace/Esc = BACK, 0-9 * # = keypad,
#       F1 = left softkey (Options), F2 = right softkey.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

if [ ! -x build/mosemu.exe ]; then
    ./build.sh
fi

if [ ! -f build/games.img ]; then
    echo "error: build/games.img missing, run ./build.sh" >&2
    exit 1
fi

exec ./build/mosemu.exe --image build/games.img "$@"
