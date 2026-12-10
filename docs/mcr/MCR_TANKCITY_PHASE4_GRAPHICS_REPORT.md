# Phase 4 — Host framebuffer and real graphics (Tank City 240x320 VXP)

*As of 2026-12-10 · MasstelOS MCR host diagnostics*

Status: done for the calls this app actually makes. Pixels now change for a
measured, verifiable reason. Nothing was committed or pushed. The VXP file was
read only; its SHA-256 is unchanged.

Scope warning: this is a PC-side diagnostic run under Unicorn with a host
framebuffer. It is not a phone run and says nothing about the TA-1272 panel.

## 1. Repository audit

| Item | Result |
|---|---|
| Repo | `MasstelOS` (worktree copy of `C:\Users\Admin\.config\freebuff-desktop\local-projects\...\MasstelOS`) |
| Branch / HEAD | `main`, `ffc1812`; all Phase 4 work is uncommitted |
| Existing harness | `tools/mcr_host/mcr_host.py` (VXP parse, guest map, import bridge, API stubs, semihosting, timers) |
| Existing graphics code in repo | none usable on the host; the firmware repo has no GDI implementation to reuse |
| Existing C parser | untouched |
| New files | `tools/mcr_host/mcr_gfx.py`, `tools/mcr_host/test_gfx.py`, this report, `docs/mcr/diagnostics/frames/*.png`, `docs/mcr/diagnostics/graphics_trace.json` |
| Changed files | `tools/mcr_host/mcr_host.py` (graphics backend hook + resource offset fix) |
| Build | `./build.sh` exit 0, three C suites still pass |

Reused rather than rewritten: the container parser, guest memory map, import
bridge, register capture and report writer of the existing harness.

## 2. Source references

| Source | Use | Confidence |
|---|---|---|
| `gtrxAC/mre-makefile`, `sdk/include/vmgraph.h` (fetched 2026-12-10) | exact prototypes and struct layouts | `VERIFIED_MRE_SDK` |
| Same file, `VM_GDI_SUCCEED` (last enum value), `VM_NO_TRANS_COLOR = -1` | return codes | `VERIFIED_MRE_SDK` |
| `XimikBoda/MREmu` commit `48a30d3` | bridge/ABI cross-check (from Phase 2) | `VERIFIED_MREMU` (not firmware) |
| `nectvety-software/VXPEngine`, `raspiduino/mre-sdk` | not needed this phase: the SDK header answered every question | n/a |
| LPCWiki / MobileUniverse MRE pages | background only | `INFERRED` |

Exact prototypes used (no invention):

```
VMINT  vm_graphic_setcolor(vm_graphic_color* color);                       // vmgraph.h:1265
void   vm_graphic_fill_rect_ex(VMINT handle, VMINT x, VMINT y, VMINT w, VMINT h);  // :1440
void   vm_graphic_rect_ex(VMINT handle, VMINT x, VMINT y, VMINT w, VMINT h);       // :1368
void   vm_graphic_set_clip(VMINT x1, VMINT y1, VMINT x2, VMINT y2);        // :1011
VMINT  vm_graphic_active_layer(VMINT handle);                              // :410
VMINT  vm_graphic_draw_image_from_memory(VM_GDI_HANDLE dest_layer_handle,
        VMINT x, VMINT y, VMUINT8* img_data, VMINT img_len);               // :1884

typedef struct _vm_graphic_color { VMUINT vm_color_565; VMUINT vm_color_888; };  // :275-279
```

Two of these take a fifth argument that arrives on the stack under AAPCS:
`fill_rect_ex` height and `draw_image_from_memory` `img_len`. The harness reads
argument 5 from `[sp]` and the trace marks `stack_args_used: true` for them.

## 3. Graphics API audit (what the binary really calls)

Eleven graphics calls in one startup + one timer round. All parameter
meanings below are confirmed by the SDK prototype **and** by the ABI state at
the call, not by the shape of the numbers.

| seq | API | Arguments as received | Reading |
|---|---|---|---|
| 361 | `active_layer` | r0=0 | handle 0 = base layer |
| 362 | `set_clip` | r0..r3 = 0,0,239,319 | full screen, inclusive |
| 798 | `active_layer` | r0=0 | repeat |
| 799 | `set_clip` | 0,0,239,319 | repeat |
| 806 | `setcolor` | r0=`0x0210FF8C` -> `{565=0xFFFF, 888=0xFFCE58}` | colour = `(255,206,88)` |
| 807 | `fill_rect_ex` | r0=0, r1=0, r2=0, r3=240, [sp]=320 | clear full screen |
| 816 | `active_layer` | r0=0 | repeat |
| 817 | `set_clip` | 38,119,200,199 | region 163x81 |
| 818 | `draw_image_from_memory` | r0=0, r1=38, r2=119, r3=`0x04011838`, [sp]=1760 | draw PNG at (38,119) |
| 819 | `active_layer` | r0=0 | restore |
| 820 | `set_clip` | 0,0,239,319 | restore |

`0x0210FF8C` is on the guest stack, `0x04011838` is in the guest heap (`region:
heap`), and 1760 equals the size of resource `5.dat` that the harness returned
to `vm_load_resource`. No parameter was assumed from its value.

Return values: `VM_GDI_SUCCEED` (1) for every implemented call, except an
unknown layer handle (`VM_GDI_FAILED`). These are the harness's answers, but
they follow the SDK enum, not an invented number.

## 4. Resource 5.dat analysis (the key finding)

Earlier phases read the resource directory entries as **file** offsets. They
are offsets **relative to the resource-area base**, `info.res_off`. Proof: the
last entry's end equals `info.res_size` exactly (`0x3FE57 = 261719`), and the
directory itself sits at `res_off + 0`. The old code therefore served bytes
from the compressed RO stream, and every resource looked like noise.

After the fix (`abs_off = res_off + off`) the resources are ordinary files:

| Resource | Size | Type | Evidence |
|---|---:|---|---|
| `1.dat` | 309 | PNG | magic `89 50 4E 47 0D 0A 1A 0A` |
| `2.dat` | 308 | MRE-specific table | no image magic; `06 00 02 01 ...` pattern |
| `3.dat` | 418 | MRE-specific table | same pattern |
| `4.dat` | 585 | PNG | PNG magic |
| `5.dat` | 1760 | **PNG, 163x81, 8-bit palette** | `IHDR` w=0xA3, h=0x51, depth 8, colour type 3; `PLTE` present; `tEXt(Software=Adobe ImageReady)` |
| `6.dat` | 50946 | RIFF/WAVE | `RIFF....WAVEfmt ` |
| `7.dat` | 1522 | GIF89a, 146x27 | `GIF89a 92 00 1b 00` |
| `8.dat` | 458 | MRE-specific table | `02 00 02 01` repeated |

Resource `5.dat` SHA-256: `9fc8107570ca911fbd8e4de9d22d23204d11c91b4ceb99f9cf583009b72a30d4`.

So no proprietary decoder was needed and none was written. The bytes are a
standard PNG; Pillow decodes it. The image is the FunCarrier splash logo:
yellow-orange field `(255,206,88)` with a white panel and the logo.

`2/3/8.dat` are not images and were not decoded; their structure is
`UNVERIFIED` and is not needed for this phase.

## 5. Pixel format verification

| Layer | Format | Status |
|---|---|---|
| Resource `5.dat` | PNG, 8-bit palette (colour type 3), PLTE | `VERIFIED` by `IHDR`/`PLTE` parse |
| Resource `1/4.dat` | PNG | `VERIFIED` by magic (not decoded this phase) |
| `7.dat` | GIF89a | `VERIFIED` by magic |
| `vm_graphic_color` | two u32: 565 word, 888 word | `VERIFIED_MRE_SDK`; both words observed in memory |
| Colour used for drawing | 888 word `0xFFCE58` when non-zero, else 565 expanded | choice documented; the fill colour matches the PNG background exactly, which supports the 888 path |
| Host canvas | RGBA8888, row-major, no padding | harness choice, not a MRE format |
| Phone panel format | not established | `UNKNOWN` — not claimed |

RGB565 expansion used when only the 565 word is present:
`(r<<3)|(r>>2)`, `(g<<2)|(g>>4)`, `(b<<3)|(b>>2)`.

## 6. Framebuffer architecture

Files follow the existing harness layout (Python, one package directory):

| Module | File | Contents |
|---|---|---|
| framebuffer + clip + colour | `tools/mcr_host/mcr_gfx.py` | `Framebuffer`, `ClipRegion`, `color_from_struct` |
| image decoder | same file | `decode_image()` (Pillow; reports format/mode/size/frames) |
| graphics API | same file | `GraphicsBackend` (setcolor, set_clip, active_layer, create/delete layer, fill_rect, rect_ex, draw_image_from_memory) |
| PNG export | same file | `Framebuffer.save_png`, snapshot ring with cap |
| trace | same file + harness | per-call record in `graphics_trace.json` |
| ABI read | `mcr_host.py` | `_arg()` (r0-r3 then stack), `_gfx_call()` |

Canvas: 240x320 RGBA, `bytearray`, 4 bytes per pixel. Clip is inclusive and
intersected with the canvas; an empty clip blocks all drawing. Layer handles
are tracked but drawing always targets the host canvas (the app only uses
handle 0), and this is stated in the trace.

Performance choices: one reusable canvas, decoded image cached by content, no
PNG written per instruction (only per graphics call, capped at 40 + initial and
final), one digest per draw for before/after comparison.

## 7. API implementation status

| API | Status | Pixel effect |
|---|---|---|
| `vm_graphic_setcolor` | implemented | none (sets colour) |
| `vm_graphic_set_clip` | implemented | none (sets clip) |
| `vm_graphic_active_layer` | implemented | none |
| `vm_graphic_fill_rect_ex` | implemented | 76.800 px |
| `vm_graphic_rect_ex` | implemented, edge rule `UNVERIFIED` | not called by app |
| `vm_graphic_draw_image_from_memory` | implemented (PNG/GIF via Pillow) | 13.203 px |
| `vm_graphic_create_layer` / `delete_layer` | handle bookkeeping only | not called by app |
| `vm_graphic_flush_layer` | still a stub | not called |
| text APIs (`set_font`, `get_string_baseline`, `get_character_*`) | still stubs | the app measures text; no text is drawn this phase |

## 8. PNG output

Directory `docs/mcr/diagnostics/frames/`, 240x320, unscaled, no antialiasing:

| File | After | SHA digest (canvas) |
|---|---|---|
| `frame_000.png` | initial canvas (black) | `7818f5542a040415` |
| `frame_005.png` | `setcolor` | `7818f5542a040415` (no pixel change) |
| `frame_006.png` | `fill_rect_ex` full screen | `1c2acdd33b76df59` |
| `frame_009.png` | `draw_image_from_memory` | `a5d32172664b1ab5` |
| `frame_012.png` | final | `a5d32172664b1ab5` |

`frame_009.png` shows the orange field with the white FunCarrier panel and logo
at (38,119), exactly the clipped region. No pixel outside the region changed:
the draw's dirty rect is `(38,119)-(201,200)`.

## 9. Graphics call trace

`docs/mcr/diagnostics/graphics_trace.json`, 11 records. Each record has: seq,
API, caller LR, all five arguments, stack-argument flag, pixels changed,
return value, clip state, dirty rect, before/after canvas digest, decoded image
properties, and the snapshot file.

Pixel accounting: 76.800 + 13.203 = **90.003** pixels written; the summary
reports the same number. Nine calls changed no pixel, and the trace says why
(`pixels_changed: 0`, state-only call).

## 10. Test results

| Test | Command | Result |
|---|---|---|
| Framebuffer / clip / colour / PNG / decoder unit tests | `MCR_VXP="D:/Downloads/Tank City 240x320.vxp" PYTHONPATH=.tools/py py -3 tools/mcr_host/test_gfx.py` | **25 checks, 0 failed** |
| Harness self-test | `... mcr_host.py --selftest` | 5 PASS, 0 FAIL |
| Tank City run | `... --gfx --events 1` | 171.009 instructions, 820 calls, 0 faults, 0 SVC |
| Build | `./build.sh` | exit 0 |

Unit tests cover: clear, colour 565 and 888 paths, fill with bounds clipping,
out-of-canvas clip, rect outline and interior, PNG round-trip, PNG decode of a
synthetic image, rejection of garbage, 5.dat decode (type/size/mode/frames),
and blit transparency.

Tank City before/after comparison (resource fix + graphics backend):

| Metric | Phase 3 | Phase 4 |
|---|---|---|
| Instructions | 171.009 | 171.009 |
| API calls / unique | 820 / 21 | 820 / 21 |
| Stack used | 612 B | 612 B |
| Heap | 73.584 B, 0 failures | 73.584 B, 0 failures |
| Stop | returned to idle | returned to idle |
| Faults / SVC | 0 / 0 | 0 / 0 |
| Pixels | none | 90.003 |

The guest behaves the same; only the graphics backend is new. The resource
offset fix changed what the app receives (a real PNG instead of noise) without
changing instruction or call counts in this window.

## 11. Known limitations

1. The host canvas is not the phone's panel; its format, stride and rotation
   are `UNKNOWN`.
2. `rect_ex` edge rule (inside/outside the rect, inclusive width) is not pinned
   down by the header; the implementation draws a 1-px outline inside the rect
   and marks it `UNVERIFIED`. The app never calls it, so nothing depends on it yet.
3. Alpha blending is source-over on an opaque canvas; MRE may use a transparent
   colour key instead. `5.dat` is fully opaque, so this did not affect the frame.
4. Layer handles are bookkeeping only. If the app later draws to a created
   layer, pixels currently still land on the base canvas.
5. Text is measured but not rendered: `set_font`, `get_string_baseline`,
   `get_character_width/height` still return stubs, so no string can be drawn.
6. `vm_get_time` and `vm_get_tick_count` are still stubs (carried over from
   Phase 3).
7. Only one timer round was fired; no keyboard, pen or system event was sent,
   because event ids are still unknown. The game beyond the splash is not shown.
8. `2.dat`, `3.dat`, `8.dat` are not images and were not decoded.

## 12. Unverified assumptions

| Assumption | Why it is not verified |
|---|---|
| 888 word takes priority over 565 word | the observed fill matches the PNG background, which supports it, but only one colour sample exists |
| `set_clip` coordinates are inclusive | consistent with 239/319 and with the 163x81 draw, but the header does not say "inclusive" |
| `fill_rect_ex` height is argument 5 on the stack | matches the prototype and the 320 value; one sample |
| `draw_image_from_memory` returns `VM_GDI_SUCCEED` on success | SDK enum named; real firmware may return other codes |
| Resource `2/3/8.dat` are not images | only their leading bytes were inspected |

## 13. Next steps

1. Render text: implement `set_font`/`get_character_*`/`get_string_baseline`
   and a bitmap font only if the app asks for text drawing; the current trace
   shows measurement only.
2. Read the sysevt handler (`0x11933C`) statically to learn the event ids, then
   deliver events; only after that will the game go past the splash.
3. Add `vm_get_time`/`vm_get_tick_count` real values so timing logic works.
4. Decode `2/3/8.dat` only if a call needs them.
5. Keep the native-executor question separate: this phase gives no reason to
   put an executor on the phone.
