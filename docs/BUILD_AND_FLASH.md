# Build and flash

## Toolchain

No system compiler is required. `build.sh` uses Zig (which ships clang) installed
as a Python package into the project:

```bash
python -m pip install --target .tools/py ziglang
```

`.tools/` is git-ignored. Versions used for the checked build: Zig 0.17.1
(clang 22.1.8), Python 3.12, Windows + Git Bash.

Targets:

- host: `x86_64-unknown-windows-gnu` (the default Zig target)
- payload: `arm-freestanding-eabi`, `-mcpu=cortex_a7`, `-marm`, soft float,
  `-nostdlib`

The ARM CPU name is written `cortex_a7` (underscore) because that is Zig's target
syntax; `-mcpu=cortex-a7` is rejected. Soft float is intentional: the payload
never enables the VFP unit, and floating point is not used.

## Build

```bash
./build.sh
```

Steps and outputs:

| Step | Output |
| --- | --- |
| `tools/mkclass.py` | `tests/data/sample.class`, `tests/data/noentry.class` |
| host runner | `build/moshost` |
| tests | `build/mostest` (runs at the end: 132 checks) |
| ARM payload | `build/masstelos.elf` → `build/masstelos.bin` → `build/masstelos.dhtb` |
| game image | `build/games.img` |
| UI frame | `build/frame.ppm` → `build/frame.png` |

`tools/elf2bin.py` refuses an ELF that is not ARM, not ELF32/LE, has no loadable
segments, or whose entry point is outside the loaded image, and warns if the load
base is not `0x80100200`.

### Why `0x80100200` and a DHTB header

The phone's loaders put the image at `0x80100000` and branch to **base + 0x200**.
That 0x200 bytes is a DHTB header (`magic "DHTB"`, `version 1`, payload size at
`0x30`), which `tools/mkdhtb.py` prepends, so the code is linked at `0x80100200`.
Uploading the flat `.bin` instead would start execution 0x200 bytes into the
program; `tools/flash.py` rejects it. `link.ld` also declares an explicit
`PHDRS` block so the linker keeps the ELF headers out of the image — without it
the ELF header is mapped at `0x80100000` and overwrites the code start.

`make` is optional (`Makefile` wraps the same commands); `build.sh` is canonical
because it works without make installed.

## Testing on the PC

```bash
./build/mostest
./build/moshost --image build/games.img --ppm build/frame.ppm
./build/moshost --image build/games.img --keys down,down,ok --ppm frame.ppm
./build/moshost --class tests/data/sample.class
python tools/fb2png.py build/frame.ppm build/frame.png
```

`moshost` writes a P6 PPM; `fb2png.py` converts it without Pillow.

## Trying it in a window

```bash
./run.sh                                       # builds if needed, runs the launcher
./build/mosemu --image build/games.img         # same thing, directly
./build/mosemu --class tests/data/sample.class # one class file, then exit
```

`mosemu` (Windows, `src/platform/win32/win32_main.c`) is the same `src/ui` and
`src/jvm` code as the payload, with a GDI window instead of the stubs: the
240×320 RGB565 framebuffer is stretched to the window and `WM_KEYDOWN`/`WM_CHAR`
fill the key queue. It is skipped by `build.sh` on non-Windows hosts.

Keyboard mapping: arrows = directional keys, Enter/Space = OK, Backspace/Esc =
BACK, `0`–`9`, `*`, `#` = the numeric keypad. Logs go to the terminal it was
started from. After a game returns, its last frame stays on screen until a key is
pressed or 4 s pass.

This runs the OS logic natively; it does not emulate the ARM payload. Running
`build/masstelos.bin` under QEMU needs a `virt` port of `src/platform/arm`
(PL011 UART and a ramfb framebuffer), which is not in the tree yet.

## Importing a real J2ME game

```bash
python tools/jar2blob.py game.jar --class-out build/import/game.class
python tools/midlet_scan.py game.jar --json build/import/game_api.json
./build/mosemu --class build/import/game.class

# Or put it in the launcher next to the sample entries (./build.sh resets the image)
python tools/mkimage.py --out build/games.img \
    --game "SAMPLE:tests/data/sample.class" \
    --game "NOENTRY:tests/data/noentry.class" \
    --game "GOD OF WAR:build/import/game.class"
```

### The game that actually runs: SNAKE

No downloaded J2ME game runs on this VM (they are MIDlets: objects, arrays and
MIDP). `tools/mkgame.py` emits one that does — classic Nokia snake, written for
the supported subset (static int fields, integer bytecode, `mos/native`), and
included in `build/games.img` as the first entry by `./build.sh`:

```bash
python tools/mkgame.py --out build/games/snake.class   # 2.7 KB, class "Snake"
./build/mosemu --image build/games.img                  # pick SNAKE, Enter

# headless run: the snake heads right, hits the wall, prints its score
./build/moshost --class build/games/snake.class
python tools/mkgame.py --out /tmp/f.class --food-x 12 --food-y 12  # food in the path
```

Grid 20x24 of 12 px cells, 10 cells/s, arrows steer, food lengthens the snake
and scores a point, walls and the snake's own body end the run. The body lives in
20 static int fields (`y * 20 + x`), because the VM has no arrays.

`jar2blob.py` reads `MIDlet-1` from the manifest and extracts the main class;
`midlet_scan.py` lists the classes and methods that class needs from a J2ME
runtime. Expect `mosemu` to stop with `MIDlet: needs the MIDP class library`:
real games are MIDlets (`startApp()` on a `Canvas`/`GameCanvas`) and additionally
need objects, arrays, `String`, threads and `javax/microedition/lcdui`. Until
those exist only the tree's own `run()I` / `main()V` test classes can execute.

The test suite covers: string/printf truncation, font coverage and fallbacks,
framebuffer clipping, image header validation (bad magic, size mismatch,
out-of-range entries), class parsing (valid, bad magic, truncated), bytecode
execution (loop, recursion, statics, natives, missing method), the game runner
(entry point selection, drawing, garbage input) and launcher state (scrolling,
wrapping, empty state).

## Flashing: read this before touching the phone

`tools/flash.py` is a front-end for
[spreadtrum_flash](https://github.com/ilyakurdyukov/spreadtrum_flash). It does not
implement USB itself, and its argument templates are **not verified against every
upstream release** — run `spreadtrum_flash --help` and adjust `BACKUP_TEMPLATE`,
`LOAD_TEMPLATE` and `EXEC_TEMPLATE` at the top of the script if your build uses
different sub-commands.

Rules the script enforces:

1. `backup` first. It reads all four partitions (`boot0`, `boot1`, `kernel`,
   `user`) into `dumps/`.
2. `payload` refuses to upload when `dumps/` lacks any of the four files, unless
   you pass `--allow-no-backup`.
3. Nothing writes flash. Only `write_memory` + `exec` into RAM.
4. Without `--run`, every command is printed, not executed.

```bash
# 1. See exactly what will run
python tools/flash.py backup --out dumps
python tools/flash.py payload --bin build/masstelos.dhtb --image build/games.img --execute

# 2. Do it (phone in download mode: battery in, hold the boot key while plugging USB)
python tools/flash.py backup --out dumps --run
python tools/flash.py payload --bin build/masstelos.dhtb --image build/games.img --execute --run
```

Expected on the phone today: the payload starts, builds the launcher in RAM,
logs to the RAM ring buffer — and the screen stays dark, because the panel driver
is not written yet. A battery pull returns to stock firmware.

### Risk summary

- Secure Boot protects flash, but a payload can still hang the bootloader session
  or leave the phone needing a battery pull. Always have a full `dumps/` before
  experimenting.
- Do not attempt `write_flash` (or any partition write) from this tree. It is not
  implemented, and it is the step that can make the phone unbootable.
- The `exec` address and upload addresses come from the Phase 1 report
  (`0x80100000`, FDL2). They are consistent with fpdoom on the TA-1278; the
  TA-1272 has not been tested.

## Install routes (flash, not just RAM)

Reading a RAM payload every boot is not an install. The UMS9117 boot chain can be
opened, and it has been verified on hardware on the Nokia 235 (TA-1614, same
chip family) — see
[Bloxmine/mocor-builder NOTES.md](https://github.com/Bloxmine/mocor-builder/blob/main/NOTES.md):

| Route | Writes flash | Needs | State |
| --- | --- | --- | --- |
| USB payload (`flash.py payload`) | no | download mode, boot key | works on this tree's side, untested on TA-1272 |
| boot0 payload key | yes (boot0 + payload blocks) | patched boot0 with a key hook | verified on the 235 with key `0`, payload from free MMIRes blocks |
| Replace kernel / MMI app | yes | patched boot0 + boot1 + kernel checks | unsigned code boots on the 235 |

The hole: the BootROM accepts a **type-0** certificate signed with *any* key (it
computes the key hash and never compares it), and boot0 only compares the
next stage's hash against the one in its own certificate. So: re-sign boot0 as
type 0 with your own key, patch out its boot1 check; patch boot1's kernel check;
patch the kernel's app check. After that the app slot (and whatever boot0 loads)
runs unsigned. Recovery stays possible because download mode lives in the
BootROM, so a bad write is always restorable over USB from `dumps/`.

What is still per-model and needs the TA-1272 dump before any of it: the patch
offsets, which partition blocks are free, and the panel/keypad pin maps.
`tools/flash.py` deliberately does **not** implement any partition write yet; on
this tree the only write step that exists is the documented `write_memory`.


## Next hardware step

Dump the firmware (`read_flash` of the four partitions) and reverse the LCD, UART
and keypad setup from the stock boot code. Only then fill in
`src/platform/arm/arm_main.c`. Until that happens the payload is verifiable on the
PC only, which is what the host tests are for.
