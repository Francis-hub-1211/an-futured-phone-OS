#!/usr/bin/env bash
# Play a J2ME (.jar) game in the PC J2ME player.
#
#   ./play.sh sdcard/games/RetroSnake.jar
#   ./play.sh                    pick one of the jars in sdcard/games
#
# Keys: arrows / 2 4 6 8 = directions, Enter or 5 = select,
#       0-9 = keypad, Esc/F1 = left soft key, Backspace/F2 = right soft key.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

JAR="${1:-}"
if [ -z "$JAR" ]; then
    shopt -s nullglob
    games=(sdcard/games/*.jar)
    shopt -u nullglob
    if [ "${#games[@]}" -eq 0 ]; then
        echo "No .jar files in sdcard/games/ - copy a J2ME game there." >&2
        exit 1
    fi
    echo "J2ME games:"
    for i in "${!games[@]}"; do
        printf '  %2d) %s\n' "$((i + 1))" "$(basename "${games[$i]}" .jar)"
    done
    printf 'Pick a number [1-%d]: ' "${#games[@]}"
    read -r choice
    if ! [[ "$choice" =~ ^[0-9]+$ ]] || [ "$choice" -lt 1 ] || [ "$choice" -gt "${#games[@]}" ]; then
        echo "No such game." >&2
        exit 1
    fi
    JAR="${games[$((choice - 1))]}"
fi

if [ ! -f "$JAR" ]; then
    echo "error: no such file: $JAR" >&2
    exit 1
fi

if [ ! -x build/j2merun.exe ]; then
    ./j2me/build_j2me.sh
fi

# j2merun runs with the build directory as its working directory, so hand it an
# absolute path in the form the Windows CRT understands.
if command -v cygpath >/dev/null 2>&1; then
    ABS="$(cygpath -w "$(cd "$(dirname "$JAR")" && pwd)/$(basename "$JAR")")"
else
    ABS="$(cd "$(dirname "$JAR")" && pwd)/$(basename "$JAR")"
fi

exec ./build/j2merun.exe "$ABS" --scale 2
