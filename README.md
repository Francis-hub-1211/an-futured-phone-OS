# MasstelOS — Gaming Edition

A payload OS for the Nokia 215 4G (TA-1272, Unisoc UMS9117) aimed at running games
on a 240×320 feature phone: a launcher UI, a game image format, and a small
class-file VM for the demo games.

**Status: source-complete skeleton, builds and is tested on the PC; nothing has
been run on a phone yet.** The two reasons are in
[docs/hardware/MASSTELOS_HARDWARE_REPORT.md](docs/hardware/MASSTELOS_HARDWARE_REPORT.md):
the phone's S30+/Mocor firmware has no runtime to reuse, and Secure Boot
means a self-built image cannot boot as-is. The RAM-payload route works today;
installing into flash means opening the boot chain, which is possible (verified
on the sibling Nokia 235, same UMS9117 family) and needs the TA-1272 dump first —
see [docs/BUILD_AND_FLASH.md](docs/BUILD_AND_FLASH.md), "Install routes".

## What works today

| Piece | State |
| --- | --- |
| Build (host + ARM), tests | ✅ `./build.sh` → 793 + 1804 + 46 checks, 0 failures |
| Launcher UI (240×320, RGB565, Symbian S60 style 3×3 grid) | ✅ renders (`build/frame.png`) |
| Game image format + packer | ✅ `tools/mkimage.py` |
| Class file parser | ✅ constant pool, fields, methods, `Code` |
| Bytecode interpreter | ✅ int/static subset, recursion, `invokestatic` |
| Java → C natives (`mos/native`) | ✅ clear/fillRect/frame/present/ticks/key/rand/print/exit |
| Payload upload helper | ✅ `tools/flash.py` (template, dry-run first) |
| DHTB image for the phone's loaders | ✅ `tools/mkdhtb.py`, code linked at `0x80100200` |
| UART / LCD / keypad drivers | ❌ stubs — need a firmware dump |
| MIDP class library, objects, arrays, strings | ❌ roadmap |

The ARM build is a real ARMv7-A ELF linking at `0x80100000` (FDL2's payload
address). It boots, draws into a RAM framebuffer and logs to a RAM ring buffer,
but the panel stays dark: **no hardware address in this tree is guessed.**

## Quick start

```bash
python -m pip install --target .tools/py ziglang   # toolchain (no admin needed)
./build.sh                                         # host runner, tests, payload, image
./run.sh                                           # the OS in a window, real keyboard
./build/mostest                                    # 793 checks
./build/moshost --image build/games.img --ppm build/frame.ppm
python tools/fb2png.py build/frame.ppm build/frame.png
```

## Try it in a window (no phone)

`./run.sh` opens `build/mosemu`: the launcher and the JVM running in a 240×320
window, with the PC keyboard standing in for the keypad. Nothing is written to
the phone, so this is the safe way to try the OS first.

| Phone key | PC key |
| --- | --- |
| up / down / left / right | arrow keys |
| OK (centre) | Enter or Space |
| BACK / right soft key | Backspace or Esc |
| 0–9, `*`, `#` | the same character keys |

Press OK on a game to run it; its framebuffer stays on screen until you press a
key (or 4 s pass), then the launcher comes back. `./run.sh --class tests/data/sample.class`
runs a single class file instead of the image.

This is the native (`x86_64`) build of the same `src/ui` + `src/jvm` code with a
Win32 front end in `src/platform/win32`, not an ARM emulator: QEMU is not part of
the build and the payload's own platform hooks are still stubs.

Outputs:

- `build/moshost` — the launcher/JVM running natively, for UI work
- `build/mosemu` — the same code in a window with live keyboard input (`./run.sh`)
- `build/masstelos.elf` / `.bin` / `.dhtb` — the ARM payload (`dhtb` = the flashable/uploadable image)
- `build/games.img` — the game image (`MOSIMG01`), loaded at `0x80800000`
- `build/frame.png` — a screenshot of the launcher

## Tree

```
src/boot/        start_arm.S, link.ld (payload at 0x80100000)
src/core/        freestanding string/printf/log
src/ui/          framebuffer, 5x7 font, launcher, image reader
src/jvm/         class file parser, interpreter, natives, game runner
src/platform/    host runner (PC), win32 emulator window, arm payload (phone, stubs)
tools/           mkclass, mkimage, elf2bin, flash, fb2png, mcr_host (Python)
tests/           host test suite + generated class fixtures
docs/            architecture, build/flash, MCR (MRE/VXP), hardware report
```

## Read next

1. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — memory map, boot flow, module layers
2. [docs/BUILD_AND_FLASH.md](docs/BUILD_AND_FLASH.md) — toolchain, tests, flashing
3. [docs/mcr/MCR_ARCHITECTURE.md](docs/mcr/MCR_ARCHITECTURE.md) — the MRE/VXP runtime (MCR)
4. [docs/mcr/MCR_TANKCITY_PHASE4_GRAPHICS_REPORT.md](docs/mcr/MCR_TANKCITY_PHASE4_GRAPHICS_REPORT.md) — Tank City on the host harness
5. [docs/hardware/MASSTELOS_HARDWARE_REPORT.md](docs/hardware/MASSTELOS_HARDWARE_REPORT.md) — Phase 1 research and blockers
