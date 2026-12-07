# MasstelOS architecture

## Payload now, flash later

The TA-1272 runs S30+ on Mocor with Secure Boot: every boot stage is signature
checked. The boot chain can be opened — verified on hardware on the Nokia 235
(TA-1614, same UMS9117 family), see `docs/BUILD_AND_FLASH.md`, "Install routes" —
but that needs the TA-1272 dump first. Until then the working path is the one
fpdoom proved on the sibling TA-1278: the PC talks to the bootloader over USB,
uploads an image into RAM and jumps to it. Nothing is written to flash, and a
battery pull returns the phone to stock.

```
PC                          phone (UMS9117, 64 MB LPDDR2)
─────────────               ─────────────────────────────────────────────
spreadtrum_flash  ──USB──▶  FDL1 (SRAM) → FDL2 (SDRAM)
                            FDL2 writes 0x80100000, enters +0x200     ← masstelos.dhtb
                            0x80800000 … game image                    ← games.img
```

The image starts with a 0x200-byte DHTB header (`tools/mkdhtb.py`); code is
linked at `0x80100200` because that is the address every loader enters.
`tools/flash.py` drives that flow (dry-run by default, refuses to upload without
a backup of the four partitions).

## Memory map

| Address | Size | Contents |
| --- | --- | --- |
| `0x80100000` | 0x200 | DHTB header (`tools/mkdhtb.py`), not part of the ELF |
| `0x80100200` | ~22 KB now | payload: `.text`, `.rodata`, `.data`, `.bss`, 16 KB stack |
| `0x8025xxxx` | 150 KB | framebuffer (240×320×16bpp), in `.bss` of the payload |
| `0x80800000` | ≤ 8 MiB | `MOSIMG01` game image (classes, later JARs) |

The payload's linker script caps the image at 32 MiB — a safety bound, not a
measurement of free RAM.

## Layers

```
                ┌────────────────────────────────────────────┐
                │ launcher (src/ui)   home screen + input    │
                ├────────────────────────────────────────────┤
                │ game runner (src/jvm/game.c)               │
                │ class blob → VM → natives → framebuffer    │
                ├───────────────────┬────────────────────────┤
                │ classfile parser  │ interpreter (vm.c)      │
                ├───────────────────┴────────────────────────┤
                │ framebuffer / font / image format           │
                ├────────────────────────────────────────────┤
                │ mos_platform hooks (uart, panel, keys,      │
                │ millis, halt)  ← the only hardware contact  │
                └────────────────────────────────────────────┘
```

Both `src/platform/host` and `src/platform/arm` implement the same
`mos_platform` struct, so the launcher and the JVM are byte-identical on the PC
and on the phone. The host build is not a simulator of the UI — it *is* the UI.

## Boot sequence on the phone

1. `_start` (ARM, interrupts masked) sets `sp`, zeroes `.bss`, calls `kmain`.
2. `kmain` attaches the framebuffer, logs a banner and draws the splash.
3. It validates a `MOSIMG01` header at `0x80800000` (size capped at 8 MiB, so an
   uninitialised RAM word cannot make it walk off the end).
4. Launcher draws; the main loop polls a virtual key queue and redraws.
5. `OK` on an entry passes the blob to `mos_game_run_blob`.

## Module notes

**Framebuffer (`src/ui/fb.c`).** RGB565, all primitives clip against bounds.
Text is a 5×7 uppercase font (59 glyphs, `font5x7.c`), drawn at scale 1 or 2.
Unsupported characters render as a hollow box instead of disappearing, which
makes missing glyphs visible during development.

**Image format (`src/ui/image.c`).** 24-byte header (`MOSIMG01`, version, count,
entry table offset, total size) followed by 40-byte entries (32-byte name, offset,
size). The total-size field must match the buffer, so a truncated upload is
rejected instead of producing a half-loaded game list.

**Class parser (`src/jvm/classfile.c`).** Bounds-checked reads for every field.
UTF-8 constants are copied into a per-class arena and NUL-terminated (class files
store them length-prefixed; comparing them with `strcmp` on the raw bytes reads
into the next constant pool tag). Accepts major versions 45–69, refuses unknown
constant pool tags because their width is unknown.

**Interpreter (`src/jvm/vm.c`).** Integer-only stack machine: constants, loads and
stores, arithmetic, shifts, comparisons, `goto`, `iinc`, static fields,
`invokestatic` (into loaded classes or C natives), `ireturn`/`return`. Every
branch target is validated before jumping. Depth is capped at 24 frames, so
runaway recursion faults instead of smashing the stack.

Not implemented, deliberately: objects, arrays, `String`, exceptions, `long`,
`float`, `invokevirtual`/`invokeinterface`, monitor enter/exit. `ldc` of a
constant that is not an integer is reported as unsupported rather than faked.

**Natives (`src/jvm/natives.c`).** Java sees `mos/native` with
`clear(I)`, `fillRect(IIIII)`, `frame(IIIII)`, `print(I)`, `ticks()I`, `key()I`,
`rand()I`, `present()`, `exit()`. Everything is integer-only and bounded work per
call, so a game cannot stall the panel from inside a native.

**Game entry convention.** `static int run()` or `static void main()`. This is a
placeholder for MIDP's `startApp()`/`pauseApp()`/`destroyApp()` and will change
when the class library exists.

## Hardware stubs (Phase 3 work)

`src/platform/arm/arm_main.c` implements every hook as a no-op or RAM-backed
stand-in:

| Hook | Today | Needed |
| --- | --- | --- |
| `uart_write` | ring buffer `g_log_ring` (read via debugger) | UART base + clock setup from the dump |
| `panel_present` | nothing | SPI LCD init + flush (GC9305 on TA-1278; TA-1272 unknown) |
| `key_poll` | virtual queue, `arm_key_push()` for a future ISR | keypad matrix/EIC configuration |
| `millis` | increments once per main-loop pass | a hardware timer |
| `halt` | `wfi` loop | — |

Writing a guessed register address here is how phones get bricked or hang on the
bus, so all of them stay empty until the values come out of a firmware dump.
