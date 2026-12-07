# J2ME games on MasstelOS

MasstelOS carries a real J2ME runtime: the **Flint JVM** (a CLDC Java VM in C++) plus the
**MIDP/CLDC class library** from the [ESP32-J2ME](https://github.com/bbnmn4800/ESP32-J2ME)
project (both MIT, see `j2me/UPSTREAM_LICENSE.txt`). Games run as unmodified `.jar` files —
no recompilation of the game, no emulator on top of an emulator.

The phone build of this runtime is the same C++ code with a different platform layer, so the
PC player is also the reference for the Nokia port.

```
   game.jar (unchanged)
        │
   ┌────▼───────────────────────────────┐
   │ MIDP / CLDC shim (Java)            │  j2me/java/midp  -> j2me/lib/midp.jar
   │ lcdui, lcdui.game, midlet, rms,    │
   │ media, io + board.* natives        │
   └────┬───────────────────────────────┘
        │ flint.drawing (RGB565 raster)
   ┌────▼───────────────┐   ┌───────────▼──────────────────────────┐
   │ Flint JVM (C++)    │   │ Platform layer (this port)           │
   │ j2me/flint         │   │ j2me/src: window, keys, files,       │
   │ + java.base (Java) │   │ threads, time, board.Lcd/Touch/Sys   │
   └────────────────────┘   └──────────────────────────────────────┘
```

## Play a game

From the S60 menu (the normal way):

```bash
./run.sh        # build/mosemu --image build/games.img
```

The games live in the OS's **`build/games/`** folder, next to the OS binaries:
`./build.sh` copies every `.jar` from `sdcard/games` there, and also packs the same
set into one `MOSIMG01` image embedded in the OS binary (`build/jars.img` +
`build/jars_blob.S`, `.incbin`). The menu is built from the embedded image, so it
works even if the folder is deleted\*, and on start the OS writes back any jar that
is missing from `build/games/`. All 100 games are browsable with the arrow keys and
3x3 pages; OK runs `build/j2merun.exe build\games\<name>.jar --scale 2` (the
launcher window hides while the game window is up and returns when it closes).
Startup and player state are logged to stderr, and a missing player shows a panel.

\* deleted files come back on the next start, because the embedded copy is the
source of truth.

To change the game set, add/remove files in `sdcard/games` and rerun `./build.sh`
(both the folder and the jar image are rebuilt every time).

Directly, without the menu:

```bash
./play.sh sdcard/games/RetroSnake.jar   # one game
./play.sh                               # pick from sdcard/games
```

Keys (PC → phone):

| PC | Phone |
|----|-------|
| arrows | 2 / 4 / 6 / 8 (D-pad) |
| Enter, Space, 5 | select / fire |
| 0–9 | keypad |
| Esc, F1 | left soft key |
| Backspace, F2 | right soft key |

Any `.jar` works if it is CLDC 1.0/1.1 + MIDP 2.0 (the usual Nokia/Sony-Ericsson era
games). Copy it anywhere and pass the path; the player repacks it into a stored zip under
`build/cache/` the first time (Flint's class loader seeks into the file, so it cannot read
deflated entries directly). Save data (RMS) lands in `build/saves/<vendor>_<name>/`.

`sdcard/games/` ships the 100 MIT-licensed games from
[agneay/j2me-100-games](https://github.com/agneay/j2me-100-games) as test material
(`RetroSnake`, `BlockFall`, `BrickBuster`, …); `./play.sh` lists them.

## Build

```bash
./j2me/build_j2me.sh          # build/j2merun.exe + the jars it needs
./j2me/build_j2me.sh --jars   # also rebuild java.base/midp from j2me/java (needs a JDK 17+)
./build.sh                    # the OS itself; also builds the player when MinGW is present
```

The VM stores object references in 32-bit slots (`uint32_t` in `flint_fields_data.h`), so the
host build is **32-bit** even on a 64-bit PC. Two portable toolchains are used, both unpacked
under `.tools/` (not installed system-wide):

* `.tools/mingw32/mingw32/bin/g++.exe` — GCC 16 (i686, UCRT). GCC is required because the VM
  uses the GNU extension of a flexible array member at the end of a base class
  (`uint8_t data[]` in `JObject`); clang rejects it.
* `.tools/jdk/jdk-21.0.13.1+2` — only needed with `--jars`, to compile `j2me/java`.

The prebuilt jars (`j2me/lib/java.base.jar`, `flint.*.jar`, `midp.jar`) are stored zip entries
(`jar c0f`), which is what Flint can load.

## How the platform layer works (`j2me/src`)

| File | What it provides |
|------|------------------|
| `flint_system_host.cpp` | `FlintAPI::System`: malloc/free, time (QPC), console, class path, object-heap arena, and the `board.Lcd/Touch/Sys` natives |
| `flint_io_host.cpp` | `FlintAPI::IO`: files and directories on the Win32 CRT |
| `flint_thread_host.cpp` | `FlintAPI::Thread`: Win32 threads + condition variables for `Object.wait/notify` |
| `host_ui.cpp` | the 240×320 RGB565 panel in a GDI window and the keyboard queue |
| `j2me_host_main.cpp` | boot: class path, jar repack, `j2me/GameBoot` as main class |

Two details matter for correctness:

* **Object heap arena.** The heap finds a chunk's page table by address (`ObjHeap::newChunk`),
  assuming chunks are contiguous within a 64 MB window. `mallocPages()` therefore carves
  128 KB chunks out of one 32 MB `VirtualAlloc` arena instead of calling `_aligned_malloc`.
* **32-bit pointers.** `FieldValue`/`NativeMethod` keep pointers in `uint32_t`. Do not build
  the VM 64-bit; a 64-bit ARM/RISC-V port needs the VM sources widened first.

## Porting to the phone (UMS9117 / TA-1272)

The Java side and the VM are portable as they are; only `j2me/src` is PC-specific. On the
phone, implement the same five files against the payload's own services:

1. `FlintAPI::System` — malloc from the OS heap, `millis`/`nanos` from the timer, console to
   the debug UART, `getClassPath()` returning the internal jar paths, and the object-heap
   arena as one contiguous 32 MB region of RAM.
2. `FlintAPI::IO` — the FAT filesystem (or the raw flash partition) for `saves/` and the jars.
3. `FlintAPI::Thread` — the phone's RTOS threads and wait/notify primitives.
4. `board.Lcd` — blit the big-endian RGB565 frame to the 240×320 panel; `board.Touch.poll()`
   and `board.Lcd.readKey()` return ASCII key codes (`'2'`, `'4'`, `'5'`, …, `-6`, `-7`).
5. Boot — `Flint::setProgram(jar)`, `Flint::setMainClass("j2me/GameBoot")`, `Flint::start()`.

Then the S60 launcher only has to list the jars and hand the chosen path to that boot, which
is exactly what `j2me_host_main.cpp` does on the PC.

## Limits of this port

* Sound: `board.Audio` natives are absent, so games that need MIDI/WAV tones run silently
  (they still run — a game calling a missing native throws `UnsatisfiedLinkError` only if it
  actually calls it).
* M3G (JSR-184 3D) is not included.
* Networking (`flint.net`) is compiled out of this host build.
* Widescreen/large-screen games designed for 176×208 or 128×128 still run; they draw in their
  own coordinate space and the MIDP shim maps the canvas to 240×320.
* The 1.9 MB jar image is linked into the PC OS binaries (`build/mosemu`). The ARM payload
  (`build/masstelos.dhtb`) still excludes it: add `build/jars_blob.o` to the ARM link when the
  J2ME runtime itself is ported, otherwise it is 1.9 MB of unreachable data on the phone.
