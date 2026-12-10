# MCR — Tank City 240x320 deep research (merged report)

Status: research only. No code changed, no executor written, nothing committed. Date: 2026-12-10. Device target: Nokia 215 4G TA-1272 (UMS9117, Cortex-A7

|  |  |
| --- | --- |
|  |  |
|  |  |

This is the single merged report. It contains five parts:

1. ARM32 analysis of the binary (30 instructions, ARM/Thumb, SVC, registers, code/data map).
2. Deep research on the table at offset 0x38710.
3. MRE entry ABI: MREmu source vs the Tank City binary.
4. Executor architecture research (native, interpreter, JIT).
5. Source cross-reference (commits, licences, files read, confidence).
6. SVC / ARM semihosting verification (SYS_EXIT, SYS_WRITEC, trapping).
7. The seven missing vm_* APIs and their prototypes.
8. Cortex-A7 native execution and the MasstelOS gaps.
9. API implementation matrix for the 59 imports.
10. Executor reassessment after Phase 2.
11. Phase 3: host-side diagnostic harness, implementation and run.

Confidence labels used: VERIFIED_TANKCITY, VERIFIED_MRE_SDK, VERIFIED_MREMU,
VERIFIED_ARM_STANDARD, VERIFIED_ADS_DOCUMENTATION, INFERRED, UNKNOWN,
CONFLICTING, BLOCKED.

---

## Part 1 — ARM32 analysis


Status: research only. No code was changed, no executor was written, nothing was
committed. Analysis is static (no execution of the VXP, no device).

Date: 2026-12-10
Analyst toolchain: Capstone 5.0.7 (Python binding, installed in `.tools/py`),
Python 3, hexdump/struct on the already-extracted RO image.

Input binary:

| Property | Value | Evidence |
|---|---|---|
| Container | `D:/Downloads/Tank City 240x320.vxp`, 358.250 B | file size |
| Container SHA-256 | `d0f3f6cc9338e0a3a9627fa0873d103121b5277eedef6cee4dd1039bb0c5ac2b` | `sha256sum` |
| Extracted RO image | `build/tank_ro.bin`, 231.244 B = `0x3874C` | `mcrprobe --dump-ro` |
| RO SHA-256 | `444f318c3ac9bbd7c7118dbb3af7d1a8a2ad4d3083c28336bc38514f57936b37` | Python `hashlib` + MCR probe, two independent runs |
| Second zlib stream | 43 B -> 76 B | container map, `docs/mcr/` earlier reports |
| Declared RW size | 76 B = `0x4C` | 36-byte info block, field `rw_size` |
| Declared ZI size | 5.360 B = `0x14F0` | 36-byte info block, field `zi_size` |

All addresses below are **file offsets inside the RO image**, not virtual
addresses and not load addresses. The image contains no ELF header, no section
table and no symbol table (`e_ident` absent; first word `c8808fe2` is an ARM
instruction, not `0x464C457F`). `VERIFIED_TANKCITY`.

## 1. First 30 instructions (offset 0)

Decoded with `CS_ARCH_ARM`, `CS_MODE_ARM`, detail mode. `r=` / `w=` are the
registers the instruction reads / writes (from Capstone operand access flags);
`mem=` is the memory operand. `VERIFIED_TANKCITY` (bytes and decode).

| Offset | Bytes | Instruction | Read | Write | Memory | Evidence |
|---|---|---|---|---|---|---|
| 0x0000 | c8808fe2 | `add r8, pc, #0xc8` | pc | r8 | – | bytes; PC reads as 0x8 -> r8 = 0xD0 |
| 0x0004 | 030098e8 | `ldm r8, {r0, r1}` | r8 | r0,r1 | [0xD0..0xD7] | loads 0x00038640, 0x00038664 |
| 0x0008 | 080080e0 | `add r0, r0, r8` | r0,r8 | r0 | – | r0 = 0x38710 |
| 0x000c | 081081e0 | `add r1, r1, r8` | r1,r8 | r1 | – | r1 = 0x38734 |
| 0x0010 | 01b040e2 | `sub fp, r0, #1` | r0 | fp(r11) | – | fp = 0x3870F (flag-0 base) |
| 0x0014 | 010050e1 | `cmp r0, r1` | r0,r1 | – | – | loop test |
| 0x0018 | 1300000a | `beq #0x6c` | – | – | – | exit of copy loop |
| 0x001c | 7000b0e8 | `ldm r0!, {r4, r5, r6}` | r0 | r0,r4,r5,r6 | [r0] | 3-word record |
| 0x0020 | 050054e1 | `cmp r4, r5` | r4,r5 | – | – | unused for these records |
| 0x0024 | faffff0a | `beq #0x14` | – | – | – | loops while equal |
| 0x0028 | 010014e3 | `tst r4, #1` | r4 | – | – | flag bit 0 of dest |
| 0x002c | 0b408410 | `addne r4, r4, fp` | r4,fp | r4 | – | when bit0: += 0x3870F |
| 0x0030 | 010015e3 | `tst r5, #1` | r5 | – | – | flag bit 0 of 2nd field |
| 0x0034 | 0b508510 | `addne r5, r5, fp` | r5,fp | r5 | – | – |
| 0x0038 | 020015e3 | `tst r5, #2` | r5 | – | – | flag bit 1 |
| 0x003c | 09508510 | `addne r5, r5, sb` | r5,sb(r9) | r5 | – | when bit1: += sb (data base) |
| 0x0040 | 0350c5e3 | `bic r5, r5, #3` | r5 | r5 | – | align down to 4 |
| 0x0044 | 106056e2 | `subs r6, r6, #0x10` | r6 | r6 | – | byte count, 16 at a time |
| 0x0048 | 8c10b428 | `ldmhs r4!, {r2, r3, r7, ip}` | r4 | r4,r2,r3,r7,ip | [r4] | copy chunk |
| 0x004c | 8c10a528 | `stmhs r5!, {r2, r3, r7, ip}` | r5,r2,r3,r7,ip | r5 | [r5] | copy chunk |
| 0x0050 | fbffff8a | `bhi #0x44` | – | – | – | 16-byte loop |
| 0x0054 | 866eb0e1 | `lsls r6, r6, #0x1d` | r6 | r6 | – | test bits 0..2 of count |
| 0x0058 | 0c00b428 | `ldmhs r4!, {r2, r3}` | r4 | r4,r2,r3 | [r4] | 4-byte tail |
| 0x005c | 0c00a528 | `stmhs r5!, {r2, r3}` | r5,r2,r3 | r5 | [r5] | 4-byte tail |
| 0x0060 | 04709444 | `ldrmi r7, [r4], #4` | r4 | r7,r4 | [r4] | 4-byte tail |
| 0x0064 | 04708544 | `strmi r7, [r5], #4` | r7,r5 | r5 | [r5] | 4-byte tail |
| 0x0068 | e9ffffea | `b #0x14` | – | – | – | next record |
| 0x006c | 082098e5 | `ldr r2, [r8, #8]` | r8 | r2 | [r8+8] | 0x38664 + 0xD0 = 0x38734 |
| 0x0070 | 0c3098e5 | `ldr r3, [r8, #0xc]` | r8 | r3 | [r8+0xC] | 0x3867C + 0xD0 = 0x3874C |

Full listing of the whole image is reproducible with
`/tmp/tank_disasm.py` (scratch script, not in repo).

## 2. Structure of the entry region

**0x0000–0x0068 — copy pass.** Uses the pair at `0xD0` = `(0x38640, 0x38664)`,
which after `+0xD0` is `(0x38710, 0x38734)`, i.e. the record area itself
(Section 4). 3-word records `(dest, second, len)`; flag bit 0 adds
`fp = table_addr - 1`, flag bit 1 adds `sb` (r9); destination is aligned down to
4; copies `len` bytes in 16/4/1-byte steps. Observed effective behaviour on the
two live records: copy 76 bytes (`0x4C`) from `image + 0x3874C` to `sb + 0x0`.
`VERIFIED_TANKCITY` for the code, `INFERRED` for the "copy RW image" reading
(see `Part 2`).

**0x006C–0x00CC — zero pass.** Uses the pair at `0xD4` = `(0x38664, 0x3867C)`,
i.e. `(0x38734, 0x3874C)`. 2-word records `(dest, count)`; writes zero bytes
(`stm` of `r0, r6, r7, fp`, all zero at that point: `0x84/0x88/0x8C`). When the
pointer reaches the end (`cmp r2, r3`, `0x90`), it executes `streq sb, [sb]`
(0x94) and `bleq 0x3232c` (0x98) — i.e. calls the C-library entry function.
Final record zeroes 5.360 bytes (`0x14F0`) at `sb + 0x4C`.
`VERIFIED_TANKCITY` for code; `INFERRED` for ZI clear.

**0x00D0–0x00DF — data, not code.** Four words: `0x00038640, 0x00038664,
0x00038664, 0x0003867C`. They are the table pointers used by the two passes.
`VERIFIED_TANKCITY` (they are consumed by `ldm`/`ldr` as data).

**0x00E0–0x011F — ADS C-library helper.** `push {r4,lr}`; four `bl` calls to
0x34044 / 0x34054 / 0x34064 / 0x3406C and one to 0x12C; stores the returns into
`[sb + disp]` slots; returns 0. 0x34044 returns `[sb - 0x7C]`, 0x34054 returns
`[sb - 0x80]`, 0x34064 returns `sb - 0x80`, 0x3406C sets `sp` from `[sb - 0x80]`.
This is the point where the image touches the loader-provided block at
`data_base - 0x80`. `VERIFIED_TANKCITY`.

**0x0120–0x012B — data.** `0x00000008, 0x0000004C` (literal pool for 0xE8/0xF8).
**0x0128 — code:** `b 0xCE3C`.
**0x012C — function** containing PC-relative string references (`add r0, pc, #..`,
`bl 0xE158`).

**0x3232C — C-library start.** `bl 0x331C8`, `bl 0x32FD8`, `bl 0xE0`
(the helper above), `b 0x32FC0`. `VERIFIED_TANKCITY`.
**0x32350** `b 0x332C4` — one of the heap-info paths.
**0x332C4** `mov r0,#0x18; ldr r1,[pc,#8]; svc #0x123456; mov pc,lr`.

## 3. ARM vs Thumb

- Entry point offset 0 decodes coherently as ARM: a Thumb decode of the same
  bytes produces `lsls r0, r1, #3` etc. and the following instructions would not
  form a consistent relocation loop. Conclusion: entry is ARM-state.
  `VERIFIED_TANKCITY` (decode coherence) / `INFERRED` (state at entry).
- The first 30 instructions contain no `BX`, no `BLX` and no `LDR pc,`; all
  returns seen in the touched functions are `pop {.., pc}` or `mov pc, lr`, which
  keep the current state. `VERIFIED_TANKCITY` for the listed range only.
- A full ARM/Thumb interworking determination for the whole 231.244 B is
  **UNKNOWN**: no complete control-flow reconstruction exists, and Thumb
  detection requires a worklist over all valid entry points, which is not
  possible without the import/export tables. The two semihosting stubs in
  Section 3.1 are ARM (`mov pc, lr` return).
- No veneers (`ldr pc, [pc, #-4]` pattern) were observed in the entry region;
  a global veneer scan was **not** performed -> `BLOCKED`.

## 3.1 SVC scan

Method: (a) linear sweep of the whole image with Capstone, ARM mode, with data
skipping enabled — 57.811 decoded instructions, last address `0x38748`;
(b) raw word scan for `(word & 0x0F000000) == 0x0F000000` at every 4-byte offset.

| Offset | Raw bytes | Mode | Decoded | Neighbourhood | Reachable | Label |
|---|---|---|---|---|---|---|
| 0x332CC | `563412ef` | ARM | `svc #0x123456` | inside function: `0x332C4 mov r0,#0x18`, `0x332C8 ldr r1,[pc,#8]`, `0x332D0 mov pc,lr` | probably yes: `0x32350 b 0x332C4` | `VERIFIED_TANKCITY` (bytes/decode), `POSSIBLE_OPCODE` for reachability |
| 0x33788 | `563412ef` | ARM | `svc #0x123456` | `0x33778 push {r3,lr}`, `0x33780 mov r0,#3`, `0x33784 mov r1,sp`, `0x3378C pop {r3,pc}` | not established | `VERIFIED_TANKCITY` (bytes/decode), `POSSIBLE_OPCODE` |

- Raw scan found 552 words matching the mask. Only these two are decoded as SVC
  by the linear sweep; the other 550 sit at offsets where the linear decoder is
  in data or produces a different instruction, so they are `DATA_PATTERN`, not
  opcodes. The mask alone is not evidence (it also matches words with the top
  nibble in the condition field), so no conclusion is drawn from the raw count.
- Immediate `0x123456` is the value used by ARM *semihosting* (SVC with
  `0x123456`, function number in `r0`). The surrounding code matches that
  convention: `r0 = 0x18` (SYS_EXIT) with reason code `0x20026` in `r1` (application exit; corrected in Part 6), and
  `r0 = 3` with the byte on the stack (write-character request). Label:
  `INFERRED`. The ARM semihosting specification was **not** fetched in this
  session, so this is not `VERIFIED_ARM_STANDARD`.
- Consequence for MCR: this is *not* an MRE API dispatch mechanism. No
  `svc`-based import mechanism is visible. If MCR ever executes this path, it
  must trap SVC and emulate semihosting, or the path must never be taken.
  Whether the real firmware traps it is `UNKNOWN`.
- The executable path that reaches `0x332C4` goes through the C library heap
  setup (`0x3232C -> ... -> 0x32350`). Whether the library calls it depends on
  the context block at `data_base - 0x80` and on runtime flags that this static
  analysis cannot resolve: `UNKNOWN` / `BLOCKED` (needs a run under a harness).

## 4. Register usage relevant to the loader

| Register | Evidence | Conclusion |
|---|---|---|
| r8 | `0x0000 add r8, pc, #0xc8` | points at the table word pair at 0xD0; PC-relative, position independent |
| r11/fp | `0x0010 sub fp, r0, #1`; used at 0x2C/0x34 | temporary base for flag-bit-0 addresses; not an incoming ABI value |
| r9/sb | read at 0x3C (`addne r5, r5, sb`), 0x34048 (`sub r1, sb, #0x7C`), 0x34058 (`sub r1, sb, #0x80`), 0x34064, 0x34070, 0x34074 | **the image requires r9 = data base at entry**; `VERIFIED_TANKCITY` |
| sp | first stack use is `push {r4, lr}` at 0xE0; `0x1DC sub sp, sp, #0x18`; `sp` is reloaded from `[sb - 0x80]` at 0x34074 | a valid SP must exist at entry and is later replaced from the context block |
| lr | `0x34050 pop {r1, pc}`, `0x34068 mov pc, lr`, `0x34078 pop {r0, pc}` | functions return normally; entry LR value not observable statically |

No instruction in the whole linear sweep dereferences `r9` with a negative
offset other than `-0x7C` / `-0x80`; in particular offsets `-0x78`, `-0x74`,
`-0x70` (context words 2..4) were not seen. `UNKNOWN` whether they are used
indirectly (computed pointer), but there is no direct evidence.

## 5. Code / data map (evidence-based, not complete)

| Range | Content | Label |
|---|---|---|
| 0x0000–0x00CF | startup: copy pass, zero pass, helper prologue | `VERIFIED_TANKCITY` |
| 0x00D0–0x00DF | table pointers (4 words) | `VERIFIED_TANKCITY` |
| 0x00E0–0x011F | import/context helper | `VERIFIED_TANKCITY` |
| 0x0120–0x012B | literal pool | `VERIFIED_TANKCITY` |
| 0x012C–0x3232B | code + inline literal pools + string fragments (not separated) | `INFERRED` |
| 0x3232C–0x3235B | C-library start / heap-info / exit stubs | `VERIFIED_TANKCITY` |
| 0x332C4–0x332D0 | semihosting heap-info stub | `VERIFIED_TANKCITY` |
| 0x33778–0x3378C | semihosting write-char stub | `VERIFIED_TANKCITY` |
| 0x34044–0x3407B | context accessors (`sb-0x7C`, `sb-0x80`) | `VERIFIED_TANKCITY` |
| 0x38620–0x3870F | C/C++ runtime message strings (`Illegal address`, `Stack overflow`, `Out of heap memory`, `Pure virtual fn called`, `C++ library exception`, ...) | `VERIFIED_TANKCITY` |
| 0x38710–0x3874B | startup record tables (Section 4 of the relocation doc) | `VERIFIED_TANKCITY` |
| 0x3874C (end) | RW image starts here in memory (76 B), then ZI (5.360 B) | `INFERRED` from the record values |

Code/data boundary in the range 0x012C–0x3232B is **not** fully resolved:
Capstone decodes 57.811 instructions linearly, which necessarily decodes literal
pools and strings as instructions. No claim is made about individual functions
in that range beyond the offsets quoted above. `BLOCKED` for a complete map
(requires the import table / symbol information that this container does not
carry).

## 6. What was not done

- No dynamic execution (no Unicorn/QEMU run of the image), no device, no flash.
- No ARM/Thumb interworking map, no veneer scan, no full CFG.
- No proof that the firmware entry ABI equals MREmu's (see Part 3).

---

## Part 2 — Relocation at 0x38710


Status: research only. No code change, no executor, no commit.
Date: 2026-12-10. Evidence is static; the game was not executed.

The name "relocation" in this document is a working label for the table at
`0x38710`, not a classification. Section 8 lists what the table is *not*
proven to be.

## 1. Raw region

RO image 231.244 B; the table sits at the very end. Hex of
`0x386F0..0x3874C` (92 B):

```
2063616c 6c656400 432b2b20 6c696272
61727920 65786365 7074696f 6e000000
00000000 0000003d 00000002 0000004c
00000089 0000004e 00000000 00000000
00000000 0000004e 00000000 0000004e
000014f0
```

Word view (`VERIFIED_TANKCITY`, Python `struct.unpack('<I')`):

| Offset | Word | Interpretation candidate |
|---|---|---|
| 0x386F0 | 0x6C616320 | ASCII ` cal` (tail of `Pure virtual fn called`) |
| 0x386F4 | 0x0064656C | ASCII `led\0` |
| 0x386F8 | 0x202B2B43 | ASCII `C++ ` |
| 0x386FC..0x3870C | "library exception\0" + zero pad | string table end |
| 0x38710 | 0x00000000 | record 1 field A |
| 0x38714 | 0x00000000 | record 1 field B |
| 0x38718 | 0x00000000 | record 1 field C |
| 0x3871C | 0x0000003D | record 2 field A |
| 0x38720 | 0x00000002 | record 2 field B |
| 0x38724 | 0x0000004C | record 2 field C |
| 0x38728 | 0x00000089 | record 3 field A |
| 0x3872C | 0x0000004E | record 3 field B |
| 0x38730 | 0x00000000 | record 3 field C |
| 0x38734 | 0x00000000 | zero-pass record 1 A |
| 0x38738 | 0x00000000 | zero-pass record 1 B |
| 0x3873C | 0x0000004E | zero-pass record 2 A |
| 0x38740 | 0x00000000 | zero-pass record 2 B |
| 0x38744 | 0x0000004E | zero-pass record 3 A |
| 0x38748 | 0x000014F0 | zero-pass record 3 B |

Alignment: every record field is 4-byte aligned and 4 bytes wide (not bytes,
not 16-bit). All values fit in 32 bits and are small offsets, not addresses.
`VERIFIED_TANKCITY`.

## 2. The two consumers

Entry code uses two descriptors at 0xD0:

```
0xD0: 0x00038640 0x00038664   -> +0xD0 = 0x38710 .. 0x38734
0xD8: 0x00038664 0x0003867C   -> +0xD0 = 0x38734 .. 0x3874C
```

`0x0 add r8,pc,#0xC8` (r8 = 0xD0), `ldm r8,{r0,r1}`, `add r0,r0,r8`,
`add r1,r1,r8`: both pairs are self-relative (value + 0xD0), so the loops work
at any load base. `VERIFIED_TANKCITY`.

### 2.1 Copy pass 0x0000–0x0068 (3-word records)

```
r0 = table_base + 0x38710, r1 = table_base + 0x38734, fp = r0-1
loop:  ldm r0!, {r4,r5,r6}
       if r4 == r5 -> restart loop (no-op record)
       if r4 & 1: r4 += fp          ; base-1
       if r5 & 1: r5 += fp
       if r5 & 2: r5 += sb          ; data base
       r5 &= ~3
       copy r6 bytes from r4 to r5  ; 16-byte chunks, then 4, then 1
```

Effective evaluation of the only live record (record 2):

| Field | Raw | Flag handling | Effective |
|---|---|---|---|
| A (source) | 0x3D | bit0 set: `0x3D + (0x38710-1)` = `0x3874C` | source = end of RO image |
| B (dest) | 0x02 | bit1 set: `0x02 + sb`, then `&~3` | dest = `sb + 0x0` |
| C (length) | 0x4C | none | 76 bytes |

`0x4C` = 76 = **exactly the `rw_size` field** of the 36-byte container info
block and exactly the size of the second zlib stream's output (43 B -> 76 B).
`VERIFIED_TANKCITY` for the arithmetic and for the size equality;
`INFERRED` for "copy the RW image".

Records 1 (`0,0,0`) and 3 (`0x89, 0x4E, 0`) have no effect: record 1 hits the
`r4 == r5` shortcut, record 3 has length 0. `VERIFIED_TANKCITY`.

### 2.2 Zero pass 0x006C–0x00CC (2-word records)

```
r2 = base + 0x38734, r3 = base + 0x3874C, ip = r2-1
loop:  if r2 == r3: str sb,[sb] ; bl 0x3232C (C-library start)
       ldm r2!, {r4,r5}
       if r4 & 1: r4 += ip
       if r4 & 2: r4 += sb
       r4 &= ~3
       write r5 zero bytes at r4 (16/4/1)
```

Live record: `(0x4E, 0x14F0)` -> dest `0x4E + sb` aligned down = `sb + 0x4C`,
length `0x14F0` = 5.360 = **exactly the `zi_size` field**.
`VERIFIED_TANKCITY` for arithmetic and size equality; `INFERRED` for "clear ZI".

Chained result: RW at `sb + 0x0 .. sb + 0x4B` (76 B), ZI at
`sb + 0x4C .. sb + 0x4C + 0x14F0`. This matches the container's declared
`rw_size`/`zi_size` pair and the contiguous layout that MREmu uses
(`ArmApp.cpp`: `heap_base = data_base + rw_size + zi_size`).

## 3. Record table

| Record | Raw bytes | Offset | Candidate type | Target after flags | Evidence | Confidence |
|---|---|---|---|---|---|---|
| copy 1 | `00 00 00 00 / 00 00 00 00 / 00 00 00 00` | 0x38710 | no-op (dest == 2nd field) | – | 0x20/0x24 compare-and-skip | `VERIFIED_TANKCITY` |
| copy 2 | `3D 00 00 00 / 02 00 00 00 / 4C 00 00 00` | 0x3871C | byte copy, source in RO tail, dest at `sb` | src `0x3874C`, dst `sb+0`, len 76 | flags 0x2C/0x3C; 76 = rw_size | `VERIFIED_TANKCITY` (fields), `INFERRED` (role) |
| copy 3 | `89 00 00 00 / 4E 00 00 00 / 00 00 00 00` | 0x38728 | zero-length record | – | length 0 | `VERIFIED_TANKCITY` |
| zero 1 | `00 / 00` | 0x38734 | no-op (count 0) | – | 0xB4 subs -> 0 | `VERIFIED_TANKCITY` |
| zero 2 | `4E / 00` | 0x3873C | no-op (count 0) | – | count 0 | `VERIFIED_TANKCITY` |
| zero 3 | `4E / F0 14 00 00` | 0x38744 | zero-fill | dst `sb+0x4C`, len 5360 | 0x14F0 = zi_size | `VERIFIED_TANKCITY` (fields), `INFERRED` (role) |

## 4. What the table is not (evidence against alternatives)

| Hypothesis | Evidence for | Evidence against | Verdict |
|---|---|---|---|
| ELF relocation table (`R_ARM_*`) | numeric offsets, 4-byte fields | no ELF header anywhere in the image; no section/symbol table; no `r_offset/r_info/r_addend` triples with symbol indices; values are small file offsets (0x3D, 0x4E), no addends; field widths 4/4/4 and 2/2 do not match Elf32_Rel (8 B) or Rela (12 B) records; the code treats them as copy/zero descriptors, not as typed relocations | **rejected** (`VERIFIED_TANKCITY`) |
| ADS scatter-loading table | ADS images have load/exec regions with RO/RW/ZI | no scatter file text, no region names, no `__scatterload` signature; the table carries no addresses, only offsets; the consumer is a hand-written loop at offset 0, not `__scatterload_copy` | **not supported**; concept only (`UNKNOWN`) |
| Dynamic loader / DLL import table | imports exist elsewhere (vm_* names, context+4 pointer) | the table has no name pointers, no ordinal/hash fields, no string references | **rejected** for this table (`VERIFIED_TANKCITY`) |
| Copy/zero descriptor table for RW+ZI initialisation | exact match of 0x4C/0x14F0 with `rw_size`/`zi_size`; byte-copy loop followed by a zero loop; both tables terminate exactly at 0x3874C = end of RO | record 1 and record 3 are degenerate; zero-pass first record has dest 0 and is skipped only because count is 0 (not by the `dest == 2nd` shortcut) | **best-supported** (`INFERRED`) |

No relocation *type* is named in this document. The ARM ELF ABI relocation
types were used only as a checklist of what to look for; the table does not
match them.

## 5. Base-relative or fixed?

- The startup arithmetic is position independent: table pointers are
  `value + 0xD0` with `0xD0` computed from the PC.
- But the *record* arithmetic for flag-bit 0 uses `table_addr - 1`, so the
  effective source is `image_base + 0x3874C` only because the table happens to
  sit at `0x38710` and the value is `0x3D`. If the image were loaded at a base,
  this still yields `base + 0x3874C` correctly. `VERIFIED_TANKCITY` (the
  arithmetic), `INFERRED` (base independence).
- Therefore the table does **not** appear to be a base-relocation mechanism
  (it does not rewrite pointers). Base relocation, if needed, must be done by
  the loader or by other code. `UNKNOWN` whether any other mechanism exists:
  a global scan for "pointer-looking" words in the writable range was not done.

## 6. Cross-check with the container info block

| Value | From container info (36 B at 0x574DC) | From table | Match |
|---|---|---|---|
| rw_size | 76 (`0x4C`) | 0x4C | yes |
| zi_size | 5360 (`0x14F0`) | 0x14F0 | yes |
| ro_size | 231.244 (`0x3874C`) | source offset 0x3D -> 0x3874C | yes (boundary) |

Cross-check with the second zlib stream: 43 B compressed -> 76 B, which equals
`rw_size`; the stream is stored in the container, not in the RO image, so the
loader must place it at `image + 0x3874C` before entry, otherwise the copy pass
reads uninitialised memory. `INFERRED` (loader contract), `VERIFIED_TANKCITY`
for the sizes.

## 7. Comparison with ADS documentation (concept level)

ADS/RVCT scatter-loading describes load regions (what the loader copies) and
execution regions (RO/RW/ZI, optionally with `+0`/`EMPTY` zero-init). The table
at 0x38710 expresses the same *idea* (copy initialised RW, zero ZI) with a
compressed, relative encoding. This is a functional analogy, not an
identification: no ADS-generated scatter table format is documented to look like
this, and the 36-byte info block is an MRE container field, not an ADS
structure. Label: `INFERRED` (analogy), `UNKNOWN` (provenance).

Note on sources: the ADS/RVCT manuals were not fetched in this session, so no
claim here is `VERIFIED_ADS_DOCUMENTATION`.

## 8. Open questions (must stay open)

1. Why record 3 of the copy pass has a non-zero source (`0x89`) but zero length.
   `UNKNOWN`.
2. Which flag bits beyond 0 and 1 exist; the loops test only bits 0 and 1, so
   values with bit 2+ would be treated as plain offsets. `UNKNOWN`.
3. Whether the zero-pass first record (`dest 0, count 0`) is a terminator
   convention or a padding artefact. `UNKNOWN`.
4. Whether the firmware patches or skips this startup code (some MRE loaders
   relocate/load differently). `BLOCKED` without device firmware.
5. Whether `sb` may be non-4-aligned; the code aligns down, so unaligned `sb`
   would silently shift the data area. `UNKNOWN`.

## 9. Reproducibility

Scratch scripts used (not in repo): `/tmp/tank_disasm.py`, `/tmp/tank_cfg.py`,
`/tmp/tank_cfg2.py`. The only inputs are `build/tank_ro.bin` and Capstone 5.0.7
in `.tools/py`. No file in the repo was modified to produce this document.

---

## Part 3 — MRE entry ABI


Status: research only; no code, no executor, no commit. Date: 2026-12-10.

Two tables are kept separate on purpose. Table A is emulator source. Table B is
what the Tank City binary itself proves. No value is copied from A to B.

## Table A — MREmu (verified from source)

Pinned commit: `48a30d32cafbfd5ff4300106212ae04c0dfcb2bb`
(`https://github.com/XimikBoda/MREmu`), files re-downloaded 2026-12-10.
License: GPL-2.0 (read-only use; no code copied into MasstelOS).

| Item | Value | Evidence |
|---|---|---|
| r9 | `data_base` | `MREngine/Bridge.cpp:569` `write_reg(uc, UC_ARM_REG_R9, data_base);` |
| context block | `data_base - 0x80` | `Bridge.cpp:571` `uint32_t base_it = data_base - 0x80;` |
| context words | 5 x 32-bit | `Bridge.cpp:578-583` |
| context[0] | stack pointer (`current_sp`) | `Bridge.cpp:576,578` |
| context[1] | `vm_get_sym_entry` function pointer | `Bridge.cpp:579` |
| context[2] | `heap_base` | `Bridge.cpp:580` |
| context[3] | `heap_limit` | `Bridge.cpp:581` |
| context[4] | `stack_size` | `Bridge.cpp:582` |
| context write loop | `*(uint32_t*)ADDRESS_FROM_EMU(base_it) = args[i]; base_it += 4;` | `Bridge.cpp:586-589` |
| push order | `put_to_reg(idle_p); put_to_reg(0);` | `Bridge.cpp:573-574` |
| resulting stack | `[SP] = 0`, `[SP+4] = idle_p` | `put_to_reg` at `Bridge.cpp:65-70` decrements SP by 4 then writes |
| LR | `idle_p` | `Bridge.cpp:607` `write_reg(uc, UC_ARM_REG_LR, (uint64_t)idle_p);` |
| idle code | Thumb `0xE7FE` (`b .`), pointer tagged with bit 0 | `Bridge.cpp:39, 557` `idle_p = ... | 1;` |
| entry | `run_cpu(entry, 0)` — PC = entry, no fixed CPSR write in this path | `Bridge.cpp:568, 591` |
| data_base formula | `offset_mem + segments_size + 0x80` | `ArmApp.cpp:257` |
| heap_base | `data_base + rw_size + zi_size` | `ArmApp.cpp:261-262` |
| heap_limit | `heap_base + 2 KiB` | `ArmApp.cpp:18, 263` |
| stack_size argument | 3072 B | `ArmApp.cpp:19, 266` |
| emulator stack allocation | 128 KiB | `Cpu.cpp:22` `size_t stack_size = 128 * 1024;` |
| shared allocation alignment | 8 | `Memory.h:66` default `align = 8` |
| reserved block | `0x80 + rw_size + zi_size + 2 KiB`, then rounded to 8 | `ArmApp.cpp:236-243` |

`VERIFIED_MREMU` for every row.

## Table B — Tank City (verified from the binary)

All offsets are RO-image file offsets. `sb` = r9.

| Question | Answer | Evidence | Label |
|---|---|---|---|
| Does the image read r9? | Yes, as a data base, including negative offsets | `0x3C addne r5,r5,sb`; `0x34048 sub r1, sb, #0x7C`; `0x34058 sub r1, sb, #0x80`; `0x34064`; `0x34070`; `0x34074` | `VERIFIED_TANKCITY` |
| Does it read context word 0 (`sb-0x80`)? | Yes (stack pointer) | `0x34054` returns `[sb-0x80]`; `0x3406C` loads `sp` from `[sb-0x80]` at `0x34074` | `VERIFIED_TANKCITY` (read), `INFERRED` (meaning = SP, from usage `mov sp, r0`) |
| Does it read context word 1 (`sb-0x7C`)? | Yes, as a pointer value | `0x34044 sub r1,sb,#0x7C; ldr r0,[r1]`; result stored at `0xE8-0xF0` | `VERIFIED_TANKCITY` (read), `INFERRED` (= `vm_get_sym_entry`, by analogy with Table A only) |
| Does it read context words 2/3/4 (`-0x78/-0x74/-0x70`)? | No direct reference found | full linear sweep: only `-0x7C` and `-0x80` negative r9 offsets | `UNKNOWN` (absence of direct evidence, not proof of absence) |
| Does it set r11 itself? | Yes; `r11` is used as a temporary base, not as an incoming ABI value | `0x0010 sub fp,r0,#1`; used at `0x2C/0x34`; overwritten at `0x008C mov fp,#0` | `VERIFIED_TANKCITY` |
| Does it use the stack before establishing its own? | Yes: `push {r4,lr}` at `0x00E0` runs before `sp` is reloaded at `0x34074` | `0xE0`, `0x3406C-0x34078` | `VERIFIED_TANKCITY` |
| Does it use SVC? | Yes, two ARM semihosting-style SVCs in library stubs | `0x332CC`, `0x33788`, both `svc #0x123456` | `VERIFIED_TANKCITY` (bytes), `INFERRED` (semihosting) |
| Does it call APIs through a stub? | Not through SVC; it obtains a function pointer from the context block and stores it, and resolves more through a helper | `0xE0-0x0118` (four `bl` to context accessors, stores to `[sb+disp]`), `0x012C` (`bl 0xE158`) | `VERIFIED_TANKCITY` (code shape), `INFERRED` (import resolution) |
| ARM/Thumb interworking needed? | Entry is ARM; no BX/BLX in the entry path; the rest is `UNKNOWN` | see Part 1 §3 | `UNKNOWN` |
| Special registers | r8 = table pointer (set by code), r9 = data base (must be provided), sp must be valid; r11 is scratch | see Part 1 §4 | `VERIFIED_TANKCITY` |

### Entry instruction sequence that touches the ABI

```
0x00E0  push {r4, lr}          ; requires valid SP
0x00E4  bl   0x34044           ; r0 = [sb-0x7C]
0x00E8  ldr  r1,[pc,#0x30]     ; slot offset
0x00EC  add  r1,r1,sb
0x00F0  str  r0,[r1]           ; store pointer into data area
0x00F4  bl   0x34054           ; r0 = [sb-0x80]
0x00F8  ldr  r4,[pc,#0x24]
0x00FC  add  r4,r4,sb
0x0100  str  r0,[r4]
0x0104  bl   0x34064           ; r0 = sb-0x80
0x0108  str  r0,[r4,#4]
0x010C  bl   0x12C
0x0110  ldr  r0,[r4]
0x0114  bl   0x3406C           ; mov sp,r0 ; sp = [sb-0x80] ; pop {r0,pc}
0x0118  mov  r0,#0
0x011C  pop  {r4,pc}
```

`0x34044`: `push {r1,lr}; sub r1,sb,#0x7C; ldr r0,[r1]; pop {r1,pc}`
`0x34054`: `push {r1,lr}; sub r1,sb,#0x80; ldr r0,[r1]; pop {r1,pc}`
`0x34064`: `sub r0,sb,#0x80; mov pc,lr`
`0x3406C`: `mov sp,r0; sub r1,sb,#0x80; ldr sp,[r1]; pop {r0,pc}`

`VERIFIED_TANKCITY` (bytes and decode).

## Comparison and differences

| Aspect | MREmu | Tank City evidence | Status |
|---|---|---|---|
| data base register | r9 | r9 used as `sb` in the same negative-offset pattern | consistent; `VERIFIED_TANKCITY` for the use, `INFERRED` for the equality of meaning |
| context location | `data_base-0x80` | reads `sb-0x80` and `sb-0x7C` | consistent layout at words 0 and 1 (`VERIFIED_TANKCITY` side B) |
| context word 0 | SP | loaded into SP | consistent (`INFERRED`) |
| context word 1 | `vm_get_sym_entry` | read as a pointer and stored | consistent (`INFERRED`) |
| words 2..4 | heap_base, heap_limit, stack_size | no direct use found | `UNKNOWN` |
| initial SP | `stack_top - 8`, `[SP]=0`, `[SP+4]=idle_p` | not observable statically; code only needs *a* valid SP | `UNKNOWN` |
| initial LR | `idle_p` (Thumb `b .`) | not observable; `pop {pc}` returns require a sane LR only on first return | `UNKNOWN` |
| initial CPSR | ARM state for entry (MREmu starts at `entry` untagged) | ARM decode is coherent | consistent; `INFERRED` |
| API dispatch | bridge stubs call C++ handlers | function pointer from context + direct calls | different mechanism at the ABI level; `INFERRED` |
| SVC | not used as API mechanism | two semihosting SVCs exist in library code | `CONFLICTING` only if one assumes "MRE never uses SVC"; the two facts are compatible: MREmu does not implement semihosting, the app carries the stubs |

Important: none of Table B proves that the *firmware* passes the same values
that MREmu does. The binary proves only which registers and memory locations it
consumes. Whether MediaTek's loader provides `r9` and the 5-word block is
`UNKNOWN` (no firmware image, no device). MREmu's author chose this ABI because
it works with real VXP files; that is supporting but not conclusive evidence.

## Consequences for MCR (analysis only, not implemented)

1. A loader must place `r9` = data base before the first instruction, because
   `0x3C` and `0x34048`/`0x34058` read it with no prior initialisation.
2. The 5-word block must exist at `data_base-0x80`, at least words 0 and 1.
   Word 1 must be a valid function pointer (`vm_get_sym_entry`-like), because it
   is stored and later used.
3. Initial SP must be valid and 4-byte aligned; word 0 of the context is later
   used as the new SP, so it must point into a real, writable stack.
4. RW (76 B) must be present at `image+0x3874C` before entry, and the ZI area
   (5.360 B) must be writable.
5. If the library's heap-info path is taken, SVC `0x123456` will execute. MCR
   must either emulate it or guarantee that the path is not taken (`UNKNOWN`
   whether it is taken with a valid context; needs a run).

## Open items

- Exact firmware behaviour for words 2..4: `BLOCKED` (no firmware/dump).
- Whether the app ever calls the pointer stored from context+4: the store is
  verified; a call site was not identified with certainty -> `UNKNOWN`.
- Whether initial LR/CPSR matter for this image: no static evidence that the
  entry code reads LR before writing it -> `UNKNOWN`.

---

## Part 4 — Executor architecture


Status: research only. No executor, no code change, no commit. Date: 2026-12-10.

This document compares three ways to execute the Tank City ARM32 image on a
Nokia 215 4G (Unisoc UMS9117, Cortex-A7, 64 MB RAM, 240x320) under MasstelOS.
All numbers are estimates unless marked; no benchmark was run.

## 0. Requirements derived from the binary (evidence-based)

| Requirement | Evidence |
|---|---|
| Load a raw ARM32 image at a chosen base; no ELF | no ELF header; `Part 1` §0 |
| Provide `r9` = data base before the first instruction | `0x3C`, `0x34048`, `0x34058` |
| 5-word block at `data_base-0x80`, word 0 = SP, word 1 = function pointer | `0x34044`, `0x34054`, `0x3406C` |
| RW image (76 B) at `image+0x3874C`, ZI (5.360 B) writable | `Part 2` §2 |
| Valid initial SP; stack is later replaced from context[0] | `0x00E0 push`, `0x34074 ldr sp,[sb-0x80]` |
| Trap or avoid SVC `0x123456` (ARM semihosting) | `0x332CC`, `0x33788` |
| Import dispatch: app reads a pointer from context+4 | `0x34044` + `0xE0-0x0118` |
| ARM-state entry; Thumb interworking unknown | ARM32 analysis §3 |

## 1. Memory budget (arithmetic, `VERIFIED_TANKCITY` inputs)

| Item | Bytes |
|---|---|
| RO image | 231.244 |
| RW image | 76 |
| ZI | 5.360 |
| Context block + alignment | 128 |
| App-visible stack (MREmu reports 3.072) | 3.072 |
| Framebuffer 240x320x16bpp (if the runtime owns one) | 153.600 |
| **Subtotal without framebuffer** | **~239.880 (~234 KiB)** |
| **Subtotal with one framebuffer** | **~393.480 (~384 KiB)** |

Against 48 MB and 64 MB this is negligible; RAM is not the constraint. Flash is:
MCR currently has ~44 KB of ARM code for inflate+container. CPU time for
startup copies is 76 B + 5.360 B = trivial.

## 2. Option A — native ARM execution

Run the image directly on the Cortex-A7 in ARM state at a chosen base, with a
small loader that maps memory, writes the context block, sets `r9`/SP, and
installs trampolines for `vm_*` imports.

| Aspect | Assessment | Label |
|---|---|---|
| CPU cost | ~1x (native) | `INFERRED` |
| RAM cost | image + stack only (~240 KB) | arithmetic above |
| Flash cost | loader + import stubs only (small) | `INFERRED` |
| Code size | smallest of the three | `INFERRED` |
| ARM/Thumb | CPU handles both; no decode work | `VERIFIED_ARM_STANDARD` (architecture fact) |
| SVC | needs a vector/trap path: on bare metal the SVC vector is whatever MasstelOS installs; semihosting must be emulated or the path avoided | `INFERRED` |
| Relocation | none needed beyond placing RW/ZI; startup does its own copies | Tank City §2 |
| Debugging | hardest: a fault shows as a data abort/undefined instruction with no decode context | `INFERRED` |
| Memory protection | needs the image mapped executable; on a freestanding OS this is a page-table/MPU decision, not a given | `UNKNOWN` (MasstelOS mapping not inspected) |
| Compatibility with real firmware | closest: same instruction set, same timing class | `INFERRED` |
| Freestanding fit | best if an MMU/MPU can mark RX; no JIT cache maintenance | `INFERRED` |
| Risk | a bad app pointer corrupts the OS, because there is no sandbox between app and kernel | `INFERRED` |

Blocking question: can MasstelOS map a region as user-executable and enter it
with a controlled `r9`/SP? `UNKNOWN` — the HAL (`mos_plat`) has no documented
API for this in the material read so far.

## 3. Option B — ARM interpreter

Decode each ARM/Thumb instruction in software, update a register file, and call
host functions for memory access and imports.

| Aspect | Assessment | Label |
|---|---|---|
| CPU cost | roughly 10x-50x native for a straightforward switch-based interpreter | `INFERRED` (typical range; not measured) |
| RAM cost | image + stack + decoded state (~KB) | arithmetic |
| Flash cost | interpreter core for the used instruction subset: tens of KB; full ARMv7-A subset plus Thumb-2: much larger | `INFERRED` |
| Code size | medium to large | `INFERRED` |
| ARM/Thumb | must implement state switching, PC bias, IT blocks if Thumb-2 is needed | ARM32 analysis §3 (`UNKNOWN` whether needed) |
| SVC | trivial: intercept the instruction | `INFERRED` |
| Relocation | same loader work as A | – |
| Debugging | best: full register/instruction trace, breakpoints, watchpoints | `INFERRED` |
| Sandboxing | strong: every memory access goes through the interpreter, so bounds checks are possible | `INFERRED` |
| Compatibility | good for integer code; NEON/VFP and unaligned/rare instructions need explicit work; self-modifying code is expensive to support | `INFERRED` |
| Freestanding fit | good: pure C, no cache maintenance | `INFERRED` |
| Risk | speed: a 240x320 game that redraws per frame may not reach playable frame rate on a Cortex-A7 at interpreter speed | `INFERRED`, needs measurement |

This is the only option that can be developed and debugged without an
executable-memory facility, which makes it the natural *first* target if native
mapping is unavailable.

## 4. Option C — dynamic translation / JIT

Translate basic blocks to host ARM code at run time and execute the translations.

| Aspect | Assessment | Label |
|---|---|---|
| CPU cost | potentially close to native after warm-up; translation overhead per block, plus invalidation | `INFERRED` |
| RAM cost | image + stack + translation cache (hundreds of KB to MB, tunable) | `INFERRED` |
| Flash cost | translator + back-end: large | `INFERRED` |
| ARM/Thumb | must handle both, block boundaries, PC-relative literals, IT blocks | `INFERRED` |
| SVC | intercept in translated blocks | `INFERRED` |
| Relocation | same loader work | – |
| Debugging | hardest: mapping translated code back to source offsets | `INFERRED` |
| Freestanding fit | requires writable+executable memory and instruction-cache maintenance after every translation | `INFERRED` |
| Cortex-A7 specifics | separate L1 I/D caches; written code must be cleaned to PoU and the I-cache invalidated before execution | `VERIFIED_ARM_STANDARD` (architectural requirement) |
| Risk | on this target the app is already ARM code: translating ARM to ARM adds cost and bugs for little gain | `INFERRED` |

A JIT only pays off when the guest ISA differs from the host (e.g. x86 guest on
ARM host). Here guest and host are both ARM32, so Option C is the weakest
candidate.

## 5. Comparison summary

| Criterion | A native | B interpreter | C JIT |
|---|---|---|---|
| RAM | lowest | low | highest |
| CPU | best | worst | good after warm-up |
| Flash | lowest | medium | highest |
| Debuggability | low | highest | lowest |
| Sandboxing | none | strong | medium |
| SVC handling | needs trap | easy | easy |
| Needs executable mapping | yes | no | yes (+ cache maintenance) |
| Freestanding fit | good if RX mapping exists | best | poor |
| Time to first working run | medium (loader + stubs + mapping) | high (decoder + all used instructions) | highest |

## 6. Recommendation (for the next task, not implemented here)

1. **Primary target: Option A (native)**, because the guest is ARM32 and the
   host is ARM32; the binary's startup already performs its own RW/ZI setup, and
   the only loader obligations are memory placement, `r9`, the 128-byte context
   block and a valid SP.
2. **Build Option B first as a diagnostic harness** (host-side only, not in the
   firmware), to answer the open questions that static analysis cannot: does the
   app call context[1], is the semihosting path taken, which `vm_*` names are
   actually resolved at runtime. An interpreter is the cheapest way to get those
   answers and it never needs executable memory.
3. **Do not build Option C** unless measurement shows that native execution is
   impossible on the target (no RX mapping) *and* the interpreter is too slow.
4. Whatever is chosen, the import bridge must be able to answer 55 unresolved
   `vm_*` names; currently 6 are implemented (`mcr_api.c`, count asserted by
   tests). Running the game is `BLOCKED` on those 55 regardless of executor.

## 7. Fit against 48 MB and 64 MB

- 48 MB: the ~240 KB image plus a 3-16 KB stack and a 150 KB framebuffer fits
  with large margin; the JIT cache is affordable in RAM but not justified.
- 64 MB: no difference in the decision; margin grows.
- The real limits are flash (MCR on ARM is ~44 KB today) and CPU, not RAM.
  Exact flash/RAM figures for the final executor are `UNKNOWN` because it does
  not exist.

## 8. Explicit non-actions

- No executor code was written, no `vm_*` stub was added, no parser was changed.
- No Unicorn/QEMU run of the game was performed.
- No claim is made that any option has been measured on the device.

---

## Part 5 — Source cross-reference


Status: research only; no code, no executor, no commit. Date: 2026-12-10.
Every source below was accessed on 2026-12-10 unless stated.

Legend for the "used in" column: A = `Part 1`,
R = `Part 2`,
E = `Part 3`,
X = `Part 4`.

## 1. MREmu

| Field | Value |
|---|---|
| URL | `https://github.com/XimikBoda/MREmu` |
| Commit | `48a30d32cafbfd5ff4300106212ae04c0dfcb2bb` |
| Branch | not recorded (`raw.githubusercontent.com` at the pinned commit) |
| License | GPL-2.0 (repository license; read-only use, no code copied) |
| Files read | `MREngine/Bridge.cpp` (full, re-read 2026-12-10), `MREngine/ArmApp.cpp` (lines 1-40, 225-271, plus earlier full read), `MREngine/Cpu.cpp` (lines 1-40), `MREngine/Memory.h` (full), `MREngine/Memory.cpp` (earlier read) |
| Functions read | `Bridge::ads_start` (`Bridge.cpp:568-591`), `put_to_reg` (`:65-70`), `run_cpu` (`:593-...`, LR write at `:607`), `ArmApp::start` (`ArmApp.cpp:252-268`), `ArmApp::check_format` (`:32-40`), memory reservation (`ArmApp.cpp:236-243`) |
| Conclusions taken | entry ABI Table A (r9, SP layout, 5-word context, LR idle, heap/stack sizes), contiguous RW/ZI layout, `compress_ads_elf_info` field list |
| Used in | E (primary), R §2.2 (layout cross-check), A §2 |
| Confidence | `VERIFIED_MREMU` for code behavior; not evidence for firmware |

Explicit limitation: MREmu emulates with Unicorn; it is *not* MediaTek
firmware. No conclusion about TA-1272 firmware is drawn from it.

## 2. MRE SDK headers

| Field | Value |
|---|---|
| Source | `https://github.com/gtrxAC/mre-makefile`, directory `sdk/include` |
| Commit | `UNKNOWN` — GitHub API metadata was rate-limited during the session; files were fetched from `main` raw URLs |
| License | repository declares MIT for its own files; the headers under `sdk/include` carry MediaTek copyright notices and no explicit redistribution license in the files read. Treated as reference documentation only; no header copied into MasstelOS. |
| Files read | `vmgraph.h`, `vmio.h`, `vmsys.h`, `vmstdlib.h`, `vmtimer.h`, `vmlog.h`, `vm4res.h`, `vmres.h` |
| Access date | 2026-12-10 |
| Confidence | `VERIFIED_MRE_SDK` for the prototypes actually quoted |

Prototypes verified (file:line, exact text):

| Name | Prototype | Location |
|---|---|---|
| `vm_graphic_create_layer` | `VMINT vm_graphic_create_layer(VMINT x, VMINT y, VMINT width, VMINT height, VMINT trans_color);` | vmgraph.h:382 |
| `vm_graphic_flush_layer` | `VMINT vm_graphic_flush_layer(VMINT* layer_handles, VMINT count);` | vmgraph.h:452 |
| `vm_graphic_get_layer_buffer` | `VMUINT8* vm_graphic_get_layer_buffer (VMINT handle);` | vmgraph.h:424 |
| `vm_graphic_create_canvas` | `VMINT vm_graphic_create_canvas(VMINT width, VMINT height);` | vmgraph.h:726 |
| `vm_graphic_get_screen_width/height` | `VMINT vm_graphic_get_screen_width(void);` / `..._height(void);` | vmgraph.h:338, 351 |
| `vm_graphic_blt` | `void vm_graphic_blt(VMBYTE *dst_disp_buf, VMINT x_dest, ...);` | vmgraph.h:833 |
| `vm_graphic_set_pixel` | `void vm_graphic_set_pixel(VMUINT8 *buf, VMINT x, VMINT y, VMUINT16 color);` | vmgraph.h:558 |
| `vm_graphic_set_clip` | `void vm_graphic_set_clip(VMINT x1, VMINT y1, VMINT x2, VMINT y2);` | vmgraph.h:1011 |
| `vm_reg_keyboard_callback` | `void vm_reg_keyboard_callback(vm_key_handler_t handler);` | vmio.h:771 |
| `vm_file_open` | `VMFILE vm_file_open(const VMWSTR filename, VMUINT mode, VMUINT binary);` | vmio.h:862 |
| `vm_file_write` | `VMINT vm_file_write(VMFILE handle, void * data, VMUINT length, VMUINT * written);` | vmio.h:905 |
| `vm_main` | `void vm_main(void);` | vmsys.h:480 |
| `vm_exit_app` | `void vm_exit_app(void);` | vmsys.h:580 |
| `vm_get_tick_count` | `VMINT vm_get_tick_count(void);` | vmsys.h:604 |
| `vm_get_time` | `VMINT vm_get_time(vm_time_t* time);` | vmsys.h:154 |
| `vm_get_malloc_stat` | `malloc_stat_t* vm_get_malloc_stat(void);` | vmsys.h:373 |
| `vm_calloc` / `vm_realloc` / `vm_free` | `void *vm_calloc(int size);` / `void *vm_realloc(void* p, int size);` / `void vm_free(void* ptr);` | vmsys.h:397, 410, 420 |
| `vm_create_timer` | `VMINT vm_create_timer(VMUINT32 millisec, VM_TIMERPROC_T timerproc);` | vmtimer.h:72 |
| `vm_load_resource` | `VMUINT8* vm_load_resource(char* res_name, VMINT* res_size);` | vmres.h:62 |
| `vm_load_resource_from_file` | `VMUINT8* vm_load_resource_from_file(VMWSTR filename, char *res_name, VMINT *res_size);` | vmres.h:78 |
| `vm_get_resource_offset` | `VMUINT vm_get_resource_offset(char *res_name);` | vmres.h:121 |
| `vm_get_resource_offset_from_file` | `VMUINT vm_get_resource_offset_from_file(VMWSTR filename, char *res_name);` | vmres.h:135 |
| `vm_load_resource_use_outside_memory` | `VMBOOL vm_load_resource_use_outside_memory(VMWSTR filename, char *res_name, void* buffer, VMINT buffer_size, vm_res_read_hint_struct* hint);` | vmres.h:153 |

Programmatic match against the 59 names extracted from the Tank City binary:
**52 of 59** resolved to a full prototype; 7 have no prototype in the header set
read:

| Name | Status |
|---|---|
| `vm_app_log` | not in headers read -> `UNKNOWN_SIGNATURE` |
| `vm_ascii_to_ucs2` | not in headers read -> `UNKNOWN_SIGNATURE` |
| `vm_audio_play_bytes` | not in headers read -> `UNKNOWN_SIGNATURE` |
| `vm_audio_stop` | not in headers read -> `UNKNOWN_SIGNATURE` |
| `vm_midi_play_by_bytes` | not in headers read -> `UNKNOWN_SIGNATURE` (audio headers absent from this SDK drop) |
| `vm_midi_stop` | not in headers read -> `UNKNOWN_SIGNATURE` |
| `vm_vibrator_once` | not in headers read -> `UNKNOWN_SIGNATURE` |

No prototype is invented for those 7. `vm_audio*`/`vm_midi*` are likely in a
header this SDK copy does not contain (`vmaudio.h`, `vmmidi.h` returned HTTP 404
on the raw path); `BLOCKED` until a source with those headers is found.

Caution recorded: a name in the binary is evidence of a name, not of a
signature. Only the 52 matched rows above are `VERIFIED_MRE_SDK`.

## 3. Capstone

| Field | Value |
|---|---|
| URL | `https://github.com/capstone-engine/capstone` |
| Version used | 5.0.7, installed in `.tools/py` |
| License | not verified in this session (repo license not fetched) |
| Use | ARM32 decode, detail mode (register read/write, memory operands), `skipdata` for linear sweep |
| Files/APIs | Python binding `Cs`, `CS_ARCH_ARM`, `CS_MODE_ARM`, `CS_OP_IMM/REG/MEM`, operand `access` flags |
| Conclusions taken | 30-instruction table, SVC hits, `sb` usage, code/data boundaries at the image tail |
| Confidence | tool output, cross-checked against raw hex (`struct.unpack`) for every quoted word |

Limits: Capstone is a decoder, not a validator. A linear sweep necessarily
decodes data as instructions; the docs mark which results rely on context
(alignment, surrounding prologue/epilogue, consumption as data).

## 4. Unicorn / QEMU

| Field | Value |
|---|---|
| URLs | `https://github.com/unicorn-engine/unicorn`, `https://github.com/qemu/qemu` |
| Read in this session | nothing (repository code or docs not fetched) |
| Use in these documents | background only, for the definition of "interpreter vs dynamic translation" |
| Confidence | no claim in A/R/E/X depends on these sources |

Status: `BLOCKED` for any licence or API statement about them.

## 5. ARM architecture and ABI documents

| Document | Read this session | Use |
|---|---|---|
| ARM ELF ABI `aaelf32` | no | relocation checklist only (R_ARM record sizes/fields used as "what to look for", not as a claim about the Tank City table) |
| ARM AAPCS32 `aapcs32` | no | not used for any conclusion; explicitly *not* used as proof of the MRE ABI |
| ARM Exception Handling ABI | no | not used |
| ARMv7-A ARM (DDI0406) | no | architectural statements about I/D cache maintenance and ARM/Thumb state are marked `VERIFIED_ARM_STANDARD` only where they are architectural facts (SVC encoding, cache maintenance requirement); no page/section numbers are claimed |
| ADS/RVCT linker & armasm guides | no | scatter-loading concept only, marked `INFERRED`; no `VERIFIED_ADS_DOCUMENTATION` claim is made |
| fromELF guide | no | not used |

This is a deliberate limitation: no PDF page numbers are cited because no PDF
was opened. If a later task needs `VERIFIED_ADS_DOCUMENTATION` or
`VERIFIED_ARM_STANDARD` with page-level citations, those documents must be read
and the claims re-labelled.

## 6. Other repositories named in the task

| Repository | What was read | License | Status |
|---|---|---|---|
| `nectvety-software/VXPEngine` | `README.md` only (describes an IDE/SDK with `arm-none-eabi`, 240x320/320x240, VXPEmu, MRE headers and import libraries) | no `LICENSE` file at `main` root (HTTP 404) | source not read -> no conclusion; license `UNKNOWN` |
| `Xendale0/MediaTek-MRE` | nothing (GitHub API returned no metadata during the session) | `UNKNOWN` | `BLOCKED`; not used |
| `XimikBoda/CmakeMreTemplate` | nothing | `UNKNOWN` | `BLOCKED`; not used |
| `mobileuniverse.miraheze.org` MediaTek MRE page | nothing | community wiki | not used |
| `lpcwiki` MediaTek MRE page | nothing | community wiki | not used |
| `emulation.gametechwiki.com` MAUI/MRE entry | nothing | community wiki | not used |

No community wiki text is quoted, and no conclusion rests on community
documentation.

## 7. Tank City binary (primary source)

| Field | Value |
|---|---|
| Path | `D:/Downloads/Tank City 240x320.vxp` (read-only; never modified) |
| Size | 358.250 B |
| SHA-256 (container) | `d0f3f6cc9338e0a3a9627fa0873d103121b5277eedef6cee4dd1039bb0c5ac2b` |
| RO image | `build/tank_ro.bin`, 231.244 B, SHA-256 `444f318c3ac9bbd7c7118dbb3af7d1a8a2ad4d3083c28336bc38514f57936b37` |
| Derived data used | 36-byte info block (`rw_size` 76, `zi_size` 5360), 55-entry resource directory, 20 tags, `VDE10` trailer |
| Tools | `build/mcrprobe --dump-ro`, Python 3 + `struct`, Capstone 5.0.7 |
| Access date | 2026-12-10 |

No file of the game is stored in the repository. Only offsets, byte strings
needed as evidence (short hex runs) and derived measurements are quoted.

## 8. Cross-check matrix for the main conclusions

| Conclusion | Source 1 | Source 2 | Agreement |
|---|---|---|---|
| Table at 0x38710 holds 3-word copy records and 2-word zero records | binary decode (A §2, R §2) | container sizes 76/5360 match record fields | consistent |
| `sb` = data base at entry | binary (`0x34048`/`0x34058`/`0x34074`) | MREmu sets r9 = data_base (E Table A) | consistent; firmware still `UNKNOWN` |
| Context block at `data_base-0x80` is read by the app | binary (`0x34044`/`0x34054`/`0x3406C`) | MREmu writes it (`Bridge.cpp:571-589`) | consistent |
| Two SVCs exist, semihosting-style | binary decode (`0x332CC`, `0x33788`) | ARM semihosting convention (not fetched this session) | `INFERRED` |
| No ELF relocation records | binary (no ELF structures; record shape mismatch) | ARM ELF ABI record layout (not fetched) | `INFERRED` (shape argument is self-contained) |
| 52 of 59 `vm_*` names have real prototypes | SDK headers (52 rows) | binary name list (59 names) | counts match by construction; 7 remain `UNKNOWN_SIGNATURE` |

## 9. What this source set does not support

- Any statement about MediaTek firmware behavior on TA-1272.
- Any statement about how many `vm_*` imports the app actually calls at run
  time (only names present in the binary are known).
- Any performance measurement of native/interpreter/JIT.
- Any licence conclusion for Unicorn, QEMU, VXPEngine, MediaTek-MRE or the
  MediaTek SDK headers beyond what is written above.

---

## Part 6 — SVC / ARM semihosting

Status: research only. No code, no executor, no commit, no game run. Date: 2026-12-10.
All binary offsets are RO-image offsets (`build/tank_ro.bin`, 231.244 B).

This document corrects one statement in the merged report
`MCR_TANKCITY_DEEP_RESEARCH.md`: operation `0x18` is **not** heap-info.
The official specification says `SYS_HEAPINFO` is `0x16` and `SYS_EXIT` is
`0x18`. See §3 and §7.

## 1. Source actually read

| Field | Value |
|---|---|
| Document | *Semihosting for AArch32 and AArch64*, release 2025Q4, issued 23 January 2026 |
| URL | `https://github.com/ARM-software/abi-aa/blob/main/semihosting/semihosting.rst` |
| Repository | `ARM-software/abi-aa` (branch `main`, file `semihosting/semihosting.rst`) |
| Commit | not resolved in this session (raw `main` fetch only) -> `UNKNOWN` |
| Licence | CC-BY-SA-4.0 with additional patent licence (stated in the document's "Licence" section) |
| Sections read | "The semihosting interface", "Semihosting Trap Instructions and Encodings" table, "Registers and field size" table, operation-number allocation, `SYS_EXIT (0x18)`, `SYS_HEAPINFO (0x16)`, `SYS_WRITEC (0x03)`, `SYS_WRITE0 (0x04)` |
| Label | `VERIFIED_SEMIHOSTING_DOCUMENTATION` for everything quoted from it |

Secondary source read (Arm documentation site, not the normative spec):
`https://support.arm.com/documentation/dui0471/m/what-is-semihosting-/the-semihosting-interface`
("SVC 0x123456 ... in ARM state for all architectures", operation number in
`R0`, parameters in a block pointed to by `R1`). Label:
`VERIFIED_ADS_DOCUMENTATION` (Arm C library / semihosting user guide, DUI0471).

## 2. Question 1 — what does immediate 0x123456 mean?

The specification's trap table gives one exact row for A32:

| Profile | Instruction set | Instruction | Opcode |
|---|---|---|---|
| A+R | A32 | `SVC #0x123456` | `0xEF123456` |

`VERIFIED_SEMIHOSTING_DOCUMENTATION` ("Semihosting Trap Instructions and
Encodings" table).

Binary check:

| Offset | Bytes | Word | Match |
|---|---|---|---|
| 0x332CC | `56 34 12 ef` | `0xEF123456` | exact |
| 0x33788 | `56 34 12 ef` | `0xEF123456` | exact |

`VERIFIED_TANKCITY`.

So the immediate is not an MRE API number and not an OS syscall number. It is
the fixed A32 semihosting marker. The operation number is a separate value in
`R0`.

## 3. Question 2 — how are operations passed?

From the "Registers and field size" table (32-bit column):

| Role | Register |
|---|---|
| OPERATION NUMBER REGISTER | `R0` |
| PARAMETER REGISTER | `R1` |
| RETURN REGISTER | `R0` |

Operation numbers `0x00-0x31` are allocated to Arm; `0x100-0x1FF` to user
applications. `VERIFIED_SEMIHOSTING_DOCUMENTATION`.

Result: the RETURN REGISTER `R0` holds either an explicit value or a pointer to
a data block; "if no result is returned, assume that the RETURN REGISTER is
corrupted". `VERIFIED_SEMIHOSTING_DOCUMENTATION` ("The semihosting interface").

## 4. Question 3 — are 0x18 and 3 heap-info and write-character?

| R0 | Spec name | Meaning | Spec section |
|---|---|---|---|
| `0x18` | `SYS_EXIT` | report an exception/exit to the debugger; usual reason `ADP_Stopped_ApplicationExit` (`0x20026`) | `SYS_EXIT (0x18)` |
| `0x03` | `SYS_WRITEC` | write one character byte, pointer in `R1`, to the debug channel | `SYS_WRITEC (0x03)` |
| `0x16` | `SYS_HEAPINFO` | fill a four-field block (heap_base, heap_limit, stack_base, stack_limit); `R1` = address of a **pointer** to that block | `SYS_HEAPINFO (0x16)` |

`VERIFIED_SEMIHOSTING_DOCUMENTATION`.

Therefore: `0x18` is **exit**, not heap-info. The earlier merged report said
"heap-info request"; that statement was wrong and is corrected here.

### 4.1 Stub at 0x332C4 (contains the SVC at 0x332CC)

Decoded from the image (`VERIFIED_TANKCITY`):

```
0x332C4  mov  r0, #0x18
0x332C8  ldr  r1, [pc, #8]      ; PC = 0x332D0, so address 0x332D8
0x332CC  svc  #0x123456         ; bytes 56 34 12 ef
0x332D0  mov  pc, lr
0x332D4  .word 0x00000204       ; literal, unused by this path
0x332D8  .word 0x00020026       ; ADP_Stopped_ApplicationExit
```

`0x00020026` is exactly the reason code the spec names for
`ADP_Stopped_ApplicationExit` (`VERIFIED_SEMIHOSTING_DOCUMENTATION`,
`SYS_EXIT (0x18)` software reason-code table; `VERIFIED_TANKCITY` for the
literal bytes `26 00 02 00`).

Reading: this is the C library's `exit()`/`__rt_exit` stub. It asks the
semihosting host to stop the application with "application exit". The spec says
no return is expected; if the debugger resumes execution, it continues with the
registers as at entry, which is why the stub ends with `mov pc, lr`. Label for
the function identity: `INFERRED` (matches the ADS C-library exit path shape;
not proven by a symbol table, because the image has none).

### 4.2 Stub at 0x33778 (contains the SVC at 0x33788)

```
0x33778  push {r3, lr}
0x3377C  strb r0, [sp]          ; character placed in the stack slot
0x33780  mov  r0, #3            ; SYS_WRITEC
0x33784  mov  r1, sp            ; pointer to the character
0x33788  svc  #0x123456
0x3378C  pop  {r3, pc}
```

`VERIFIED_TANKCITY`. This matches `SYS_WRITEC` exactly: `R1` points to the byte.
Identity: a `putchar`-style character output used by the library's debug or
printf path. `INFERRED`.

## 5. Question 4 — how is the result returned?

- `SYS_EXIT`: no result. `R0` is not defined on return, because no return is
  expected. If the debugger resumes, registers are as on entry.
- `SYS_WRITEC`: no result; the spec says the RETURN REGISTER is corrupted.
- `SYS_HEAPINFO`: returns nothing in `R0`; the four-word block is filled and
  `R1` is unchanged.

`VERIFIED_SEMIHOSTING_DOCUMENTATION`.

Consequence for MCR: after trapping `SYS_WRITEC`, MCR must not assume `R0`
survived. A trap handler that returns must restore or accept `R0` clobber, the
same as a real semihosting agent.

## 6. Question 5 — what happens without semihosting support?

- The specification states semihosting needs a host: "The host must be running
  the emulator, or a debugger that is attached to the ARM target"
  (`VERIFIED_SEMIHOSTING_DOCUMENTATION`, Introduction). Without a semihosting
  implementation, the trap is just an exception that nobody services.
- On ARMv7-A the `SVC` instruction raises a Supervisor Call exception taken
  through the SVC vector. Where that vector points depends on `VBAR`/high-vectors
  configuration, i.e. on the OS. `VERIFIED_ARM_STANDARD`
  (DDI0406, "Exceptions" / vector table; the exact page was not opened this
  session, so treat the page citation as `BLOCKED`).
- In MasstelOS today there is no vector table installed and no CP15/VBAR setup:
  `src/boot/start_arm.S` only does `cpsid if`, sets `sp`, zeroes `.bss` and calls
  `kmain`; no `mrc`/`mcr` exists anywhere in `src/` (grep over `*.c`, `*.h`,
  `*.S`). `VERIFIED_TANKCITY`-style evidence about MasstelOS: this is source
  evidence, label `VERIFIED_MASSTELOS_SOURCE` (new label used only here).
- Therefore: if Tank City executes this path inside MasstelOS, the CPU takes an
  SVC exception to an address that MCR cannot predict from the current source.
  Result: `UNKNOWN` today; likely fatal. Not tested.

## 7. Question 6 — must MCR trap SVC?

Conditional yes:

1. The two SVCs are real code, not data. They sit in functions with correct
   prologues/epilogues and are the canonical Arm semihosting encodings
   (`VERIFIED_TANKCITY` + `VERIFIED_SEMIHOSTING_DOCUMENTATION`).
2. At least the exit path is reachable statically: `0x98 bleq 0x3232C`
   (C-library start), `0x32350 b 0x332C4` (after `mvn r0,#-1` at `0x3234C`).
   So an SVC can execute without any host-side intervention.
   `VERIFIED_TANKCITY` for the branch instructions; reachability of `0x32350`
   from `0x3232C` internally was not fully traced -> `INFERRED`.
3. No static evidence was found that the writec stub `0x33778` is called;
   its caller is not identified -> `UNKNOWN`.
4. If MCR runs the image natively or in an interpreter, it must either
   (a) decode SVC and emulate the needed operations (`0x18` -> stop the app;
   `0x03` -> write one byte to the MCR log; `0x16` -> return a heap block), or
   (b) prove that no executed path reaches an SVC, which static analysis cannot
   prove here.

So: MCR needs an SVC policy before it executes this image. Implementation is
out of scope for this task; nothing was added.

## 8. Question 7 — can static analysis find the execution paths?

Partly.

| What static analysis can show | Result |
|---|---|
| Byte-level identity of the two SVCs | yes, `0xEF123456` at `0x332CC`, `0x33788` |
| Their operation numbers and literals | yes (`0x18` + `0x20026`; `0x03` + stack byte) |
| Direct branch sources | `0x32350 -> 0x332C4`; `0x98 -> 0x3232C` (conditional, EQ) |
| Full path from entry | no. The image has no symbols; indirect calls through the context pointer (`sb-0x7C`) and through stored function pointers cannot be resolved. `BLOCKED` |
| Whether the exit/writec path runs with a valid MRE context | no. Needs a run under a harness. `UNKNOWN` |

## 9. Practical notes for a later task (analysis only)

- Trap handler must read the immediate to confirm `0x123456`; other SVC numbers
  (if any appear later) are not semihosting.
- For `SYS_EXIT` with `0x20026`: the app is finished. MCR should stop the app,
  not return into the library.
- For `SYS_WRITEC`: write the byte from `R1` to the MCR log, then clobber `R0`
  (do not pretend a result exists).
- For `SYS_HEAPINFO` (if ever hit): the block layout is four 32-bit fields:
  heap_base, heap_limit, stack_base, stack_limit; `R1` points to a pointer to
  that block, so the indirection must be handled correctly.
- Do not treat SVC as the MRE import mechanism. Imports are resolved through
  the context pointer, not through SVC.

## 10. Labels used here

`VERIFIED_SEMIHOSTING_DOCUMENTATION`, `VERIFIED_ADS_DOCUMENTATION`,
`VERIFIED_TANKCITY`, `VERIFIED_ARM_STANDARD` (one statement, page `BLOCKED`),
`VERIFIED_MASSTELOS_SOURCE`, `INFERRED`, `UNKNOWN`, `BLOCKED`.


---

## Part 7 — The seven missing vm_* APIs

Status: research only. No code, no prototype invented, no commit. Date: 2026-12-10.

Result in one line: **6 of the 7 names now have real prototypes** from the
MediaTek MRE SDK headers shipped in `gtrxAC/mre-makefile`. Only `vm_app_log`
remains `UNKNOWN_SIGNATURE`.

Root cause of the earlier count: the first pass read 8 header files only
(`vmgraph`, `vmio`, `vmsys`, `vmstdlib`, `vmtimer`, `vmlog`, `vm4res`, `vmres`).
The audio/MIDI/vibrator and character-set APIs live in `vmmm.h` and `vmchset.h`,
which were not in that list.

## 1. Sources searched

| Source | Version/commit | Result | Licence |
|---|---|---|---|
| `gtrxAC/mre-makefile`, `sdk/include/*.h` | commit `ca2c07b569fe1c855aaea6ab4920c0d927fce46a` (branch `main`) | 6 prototypes found | repo MIT; headers themselves carry a MediaTek copyright/"confidential" notice |
| `nectvety-software/VXPEngine`, `engine/coremre/sdk/mre/include` | zip of `main`, downloaded 2026-12-10 (no tag) | same 6 header files as above minus `vmmm.h`/`vmchset.h`; `vmmm.h` absent, so it adds nothing for these 6 | repo licence not verified (`LICENSE` 404 at root) |
| `raspiduino/mre-sdk` | release 1.0.0, commit `232c2080049c4103473d57032b69f536d8786f5a` | only README/FAQ/links; no headers in the repo | not stated in the repo root |
| `Xendale0/MediaTek-MRE` | zip of `main` | no `vm*.h` with these names | not verified |
| `UstadMobile/ustadmobile-mre` | zip of `master` | no `vm_app_log` match (app code, not SDK headers) | not verified |
| `XimikBoda/MREmu` | commit `48a30d32cafbfd5ff4300106212ae04c0dfcb2bb` | no headers for these names (emulator may call them internally; not searched this pass) | GPL-2.0 |

All zips were unpacked into the system temp folder, not into the repo.
No header file is copied into MasstelOS.

Important licence note: the MediaTek SDK headers say the software is
"protected by Copyright and the information contained herein is confidential"
and may not be copied or disclosed without written permission. MCR therefore
takes **only the factual signature** (types and parameters) with a citation; it
does not vendor the header text or the import libraries.

## 2. Verified prototypes

| API | Prototype (exact) | Header:line | Label |
|---|---|---|---|
| `vm_ascii_to_ucs2` | `VMINT vm_ascii_to_ucs2(VMWSTR dst, VMINT size, VMSTR src);` | `vmchset.h:114` | `VERIFIED_MRE_SDK` |
| `vm_audio_play_bytes` | `VMINT vm_audio_play_bytes(void *audio_data, VMUINT len, VMUINT8 format, VMUINT start_time, VMUINT path, void (*f)(VMINT result));` | `vmmm.h:254` | `VERIFIED_MRE_SDK` |
| `vm_audio_stop` | `VMINT vm_audio_stop(void (*f)(VMINT result));` | `vmmm.h:326` | `VERIFIED_MRE_SDK` |
| `vm_midi_play_by_bytes` | `VMINT vm_midi_play_by_bytes( VMUINT8 * midibuf, VMINT len, VMINT repeat, void (*f)(VMINT handle, VMINT event) );` | `vmmm.h:487` | `VERIFIED_MRE_SDK` |
| `vm_midi_stop` | `void vm_midi_stop(VMINT handle);` | `vmmm.h:574` | `VERIFIED_MRE_SDK` |
| `vm_vibrator_once` | `void vm_vibrator_once(void);` | `vmmm.h:591` | `VERIFIED_MRE_SDK` |

Return types are `VMINT` (32-bit signed) for five of them and `void` for
`vm_midi_stop` and `vm_vibrator_once`. Calling convention: the headers are
plain C, compiled for the MRE ABI; no `__stdcall`/`pcs` attribute appears on
these declarations. `VERIFIED_MRE_SDK` for the declarations; the ABI mapping to
registers is AAPCS32 by construction (`INFERRED`).

### 2.1 Parameter notes taken from the header comments

- `vm_audio_play_bytes`: buffer, length, format ("only support mp3 and aac"),
  start time, output path device bitmask, completion callback. Return
  `VM_AUDIO_FAILED` / `VM_AUDIO_SUCCEED`. (`vmmm.h` comment block above line
  254.)
- `vm_audio_stop`: callback only; returns the same success/failure enum.
- `vm_midi_play_by_bytes`: buffer, length, repeat count, callback
  `(handle, event)`; returns a MIDI handle or `VM_MIDI_FAILED`.
- `vm_midi_stop`: takes the handle returned by the play call; no return.
- `vm_vibrator_once`: "vibrator on 1 second then off"; no parameters, no return.
- `vm_ascii_to_ucs2`: destination wide buffer, size in bytes, source ASCII;
  returns 0 on success, -1 on failure.

These comments are documentation inside the header; they are quoted as facts
about the SDK, not as proof of device behaviour.

## 3. The remaining one: `vm_app_log`

Status: `UNKNOWN_SIGNATURE`.

Evidence collected:

- No `vm_app_log` declaration in any header of the four header sets above.
- The name *does* appear as a symbol inside the import library
  `sdk/lib/percommon.a` (binary match; `grep -rn vm_app_log sdk` reports the
  archive as a binary match). That proves the name is part of the SDK's import
  surface, not that a public prototype exists in these headers.
- The Tank City image contains the NUL-terminated string `vm_app_log`
  (`VERIFIED_TANKCITY`, string scan of `build/tank_ro.bin`).

Why no prototype is guessed: a symbol name and an import-library entry say
nothing about the return type or the number and types of arguments. Writing
`int vm_app_log(...)` would be fabrication.

Possible next places to look (not done, `BLOCKED` on availability):
MRE SDK 3.0 installer archive (`MRE_SDK_3.0.00.20_Normal_Eng_0.zip`, referenced
by `UstadMobile/ustadmobile-mre` README), or a firmware dump with a matching
`vmlog`/`vmapp` header. Both are outside this session's safe scope.

## 4. Effect on the API matrix

Before: 52 of 59 names had prototypes (7 unknown).
After: **58 of 59** names have prototypes (1 unknown: `vm_app_log`).

The count of implemented functions does not change: 6. No new API was added to
MCR, and this document does not modify `src/mcr/api/mcr_api.c`; its note texts
for `vm_load_resource`, `vm_audio_play_bytes` etc. are now out of date and
should be updated in a later, separate task.

## 5. Labels

`VERIFIED_MRE_SDK` (declarations and their line numbers),
`VERIFIED_TANKCITY` (string presence in the image),
`INFERRED` (calling convention), `UNKNOWN_SIGNATURE` (`vm_app_log`),
`BLOCKED` (SDK 3.0 archive not available).


---

## Part 8 — Cortex-A7 native execution

Status: research only. No executor, no code change, no commit. Date: 2026-12-10.
Device: Nokia 215 4G TA-1272, Unisoc UMS9117, ARM Cortex-A7.

This document answers the Phase 2 questions C.1–C.15 and records what MasstelOS
actually contains today. Where a statement needs the ARM ARM page and the page
was not opened, the page citation is marked `BLOCKED` instead of invented.

## 0. What MasstelOS is today (source evidence)

| Fact | Evidence | Label |
|---|---|---|
| Entry stub is ARM state, 16 instructions | `src/boot/start_arm.S`, `_start` | `VERIFIED_MASSTELOS_SOURCE` |
| Interrupts are masked and never unmasked | `cpsid if` in `_start`; no `cpsie` in `src/` | `VERIFIED_MASSTELOS_SOURCE` |
| No CP15 access anywhere in `src/` | grep for `mrc`/`mcr`/`cp15`/`vbar` over `*.c`, `*.h`, `*.S` returns only comments | `VERIFIED_MASSTELOS_SOURCE` |
| No MMU setup, no page tables, no cache maintenance | same grep; no `TTBR`, `SCTLR`, `DCIMVAC`, `ICIMVAU` | `VERIFIED_MASSTELOS_SOURCE` |
| No exception vector table installed | `start_arm.S` comment: "nothing has installed vectors yet" | `VERIFIED_MASSTELOS_SOURCE` |
| Single flat address space, one segment with RWX | `src/boot/link.ld`: `PHDRS { payload PT_LOAD FLAGS(7); }`, one `PAYLOAD (rwx)` region, 32 MiB bound | `VERIFIED_MASSTELOS_SOURCE` |
| Stack is one 16 KiB region at `_stack_top` | `link.ld` `.stack (NOLOAD) { . += 16K; _stack_top = .; }` | `VERIFIED_MASSTELOS_SOURCE` |
| Payload link base 0x80100200 (DHTB header before it) | `link.ld` `ORIGIN = 0x80100200`; comment about `0x80100000` + 0x200 | `VERIFIED_MASSTELOS_SOURCE` |
| Game image slot at 0x80800000 | `src/platform/arm/arm_main.c` `MOS_IMAGE_BASE 0x80800000u` | `VERIFIED_MASSTELOS_SOURCE` |
| Project states the phone has no MMU isolation | `src/include/mos_vm.h:8` ("the phone has no MMU isolation"), `src/include/mcr_mem.h:11`, `docs/J2ME_ROADMAP.md:65` | `VERIFIED_MASSTELOS_SOURCE` |
| No task/context-switch code | grep for `context_switch`/`scheduler`/`cpsr` in `src/` finds nothing | `VERIFIED_MASSTELOS_SOURCE` |

Conclusion: MasstelOS is a single-threaded, privileged, flat-memory payload with
no MMU, no vectors and no isolation. `VERIFIED_MASSTELOS_SOURCE`.

## 1. ARMv7-A execution state

- ARMv7-A has A32 (ARM) and T32 (Thumb) instruction sets; the T bit in CPSR
  selects the state; `BX`/`BLX`/`POP {pc}` with bit 0 set switch state.
  `VERIFIED_ARM_STANDARD` (AAPCS32 "Interworking" section describes the same
  mechanism; ARM ARM page `BLOCKED`).
- Tank City entry is ARM state and its startup uses no `BX`/`BLX`
  (merged report Part 1 §3). `VERIFIED_TANKCITY`.

## 2. Privileged vs User mode

- PL0 = User mode = unprivileged; every other mode is PL1 in Non-secure state.
  Unprivileged software cannot change most configuration. `VERIFIED_ARM_STANDARD`
  (DDI0406, "Processor privilege levels, execution privilege, and access
  privilege", Application-Level Architecture chapter).
- MasstelOS never changes mode: whatever mode the loader used is kept, and
  `cpsid if` is legal only at PL1. So the payload runs privileged.
  `VERIFIED_MASSTELOS_SOURCE`.

## 3. MMU and page permissions

- `AP[2:0]` in the short-descriptor translation table gives the permission pair
  (privileged, user): `000` no access, `001` privileged RW / user none, `010`
  privileged RW / user RO, `011` full, `101` privileged RO / user none, `11x`
  read-only. `VERIFIED_ARM_STANDARD` (DDI0406 B, "Access permissions",
  Table 12.4).
- `XN` in the descriptor makes a region non-executable for instruction fetch;
  `PXN` does the same at PL1. `VERIFIED_ARM_STANDARD` (DDI0406 C,
  "Execute-never restrictions on instruction fetching").
- MasstelOS has no translation tables, so these bits are not in use; if the MMU
  is off, permission and XN checks do not apply. Whether the bootloader leaves
  the MMU off is `UNKNOWN` (no firmware dump).

## 4. Writable and executable memory

- With the MMU off, all memory is flat and executable (subject to
  implementation-defined behaviour); W^X is impossible to enforce.
  `INFERRED` (architectural consequence).
- With the MMU on, W^X needs two mappings of the same physical page (one RW,
  one RX) or XN on data pages; that requires a page-table design MasstelOS does
  not have. `INFERRED`.
- Current MasstelOS segment is `FLAGS(7)` = RWX (`link.ld`).
  `VERIFIED_MASSTELOS_SOURCE`.

## 5. SVC exception

- `SVC` raises a Supervisor Call exception, taken through the SVC vector.
  Entry to the handler is in Supervisor mode, `SPSR_svc`/`LR_svc` hold the
  return state/address. `VERIFIED_ARM_STANDARD` (DDI0406, Exceptions chapter;
  page `BLOCKED`).
- Arm semihosting uses `SVC #0x123456` in A32, exact opcode `0xEF123456`
  (`Part 6` §2). Tank City contains two such instructions.
- With no vector table and unknown `VBAR`/high-vectors state in MasstelOS, the
  target of that exception is `UNKNOWN`; it is almost certainly not a handler
  that returns safely. `UNKNOWN`/`INFERRED`.

## 6. Data Abort and Undefined Instruction

- A bad load/store or a bad instruction raises Data Abort / Undefined
  Instruction, both taken through their vectors with a fault status register.
  `VERIFIED_ARM_STANDARD` (DDI0406, fault handling; page `BLOCKED`).
- No vectors exist in MasstelOS, so a fault today either hangs, escalates to the
  bootloader, or resets the phone. Which one happens on TA-1272 is `UNKNOWN`
  (no device test; the project forbids flashing).

## 7. IRQ/FIQ

- Masks are set and never cleared (`cpsid if`); no GIC/timer driver exists.
  `VERIFIED_MASSTELOS_SOURCE`.
- For MRE, input and timers arrive through callbacks (`vm_reg_keyboard_callback`,
  `vm_create_timer`), so an app that blocks waiting for a key would need an
  interrupt or a cooperative poll loop. Tank City calls
  `vm_reg_keyboard_callback` (`VERIFIED_TANKCITY` string list), so a callback
  model is enough in principle, but it needs an event source. `INFERRED`.

## 8. ARM/Thumb interworking

- AAPCS32 requires all call/return sequences to support interworking; use `BX`
  and keep bit 0 of function pointers meaningful. `VERIFIED_ARM_STANDARD`
  (AAPCS32 "Interworking").
- For MCR this matters when MCR calls an app function pointer or the app calls
  an MCR stub: the stub address must have the correct state bit. Because the
  app is ARM-state at entry, MCR stubs should be ARM or reached through `BX`
  with a proper pointer. `INFERRED`.
- Whether Tank City ever calls a Thumb function: `UNKNOWN` (no full CFG).

## 9. Instruction and data caches

- If code is written to memory and then executed, the data must be cleaned to
  the point of unification and the instruction cache invalidated for that range.
  `VERIFIED_ARM_STANDARD` (DDI0406, cache maintenance; page `BLOCKED`).
- Native execution of a pre-built image does not need I-cache maintenance,
  because the image is loaded before it runs. `INFERRED`.
- MasstelOS never enables or maintains caches (`src/` has no CP15 code), so
  whether caches are on is `UNKNOWN` (bootloader state). This matters for
  self-modifying code and for DMA to the panel, not for plain native execution.

## 10. Context switching and register preservation

- AAPCS32: a subroutine must preserve `r4-r8`, `r10`, `r11`, SP (and `r9` when
  the platform defines `r9` as `v6`); `r0-r3`, `r12`, `r14` are scratch;
  `r9` (`SB`) is platform-specific and may be a static base or thread register.
  `VERIFIED_ARM_STANDARD` (AAPCS32 "Core registers and AAPCS usage").
- `SP mod 8 = 0` at every public interface; `SP mod 4 = 0` at all times.
  `VERIFIED_ARM_STANDARD` (AAPCS32 "Universal stack constraints" and "Stack
  constraints at a public interface").
- Tank City needs `r9` = data base (merged report Part 3), which is exactly the
  platform-register role AAPCS32 allows. `VERIFIED_TANKCITY` + `VERIFIED_ARM_STANDARD`.
- MasstelOS has no context switch, so "switch to app and back" must be
  hand-written: save callee-saved registers and SP, set `r9`, set SP to the app
  stack, branch to entry. There is no code for this today.
  `VERIFIED_MASSTELOS_SOURCE` (absence) / `INFERRED` (requirement).

## 11. Isolating the app from the kernel

Options and their cost in the current code base:

| Option | Needs | Status in MasstelOS |
|---|---|---|
| MMU with User-mode app, XN on data, SVC gate for imports | page tables, vector table, mode switch, fault recovery | none of it exists -> `BLOCKED` |
| MPU regions (Cortex-A7 has an optional MPU; whether UMS9117 configures it is `UNKNOWN`) | MPU driver, fault handlers | not present; availability `UNKNOWN` |
| No isolation: run app privileged in the same address space | nothing new; trust the app | possible today; a bad pointer can corrupt or hang the OS |
| Interpreter with bounds-checked memory | decode loop + memory callbacks | the only design that gives isolation without MMU |

`INFERRED` for the requirements, `VERIFIED_MASSTELOS_SOURCE` for the absences.

## 12. App termination

- Tank City's exit path is semihosting `SYS_EXIT` (`0x18` with `0x20026`) in
  the C library stub at `0x332C4` (`Part 6` §4.1).
  `VERIFIED_TANKCITY`.
- Native execution cannot "return" from that stub safely: the app's stack and
  registers belong to the app. MCR needs a controlled re-entry point: the
  initial LR (idle loop) or an SVC trap that regains control.
  `INFERRED`.
- Without a trap, the only terminal state is `SYS_EXIT` going to an unknown
  vector -> `UNKNOWN`.

## 13. Minimum requirements for safe native execution

| # | Requirement | Why | MasstelOS status |
|---|---|---|---|
| 1 | A defined load address for RO, RW and ZI, with RW/ZI separate from MCR data | image writes to `sb+0..sb+0x14F0` | `UNKNOWN` mapping policy |
| 2 | `r9` = data base, 5-word context at `data_base-0x80` | app reads both | `VERIFIED_TANKCITY` need; MCR code absent |
| 3 | Valid initial SP, 8-byte aligned, inside a dedicated app stack | AAPCS32 + `push` at `0xE0` | not implemented |
| 4 | Defined LR / idle target for the first return | startup returns via `pop {pc}` | not implemented |
| 5 | SVC policy (trap or guaranteed-unreachable) | two semihosting sites | not implemented |
| 6 | Fault policy (data abort, undefined, prefetch) | no vectors today | `BLOCKED` |
| 7 | Import thunks for `vm_*`, reachable from ARM code | app resolves via context pointer | 6 of 59 implemented |
| 8 | A way to stop the app (exit, timeout, fault) and reclaim RAM | app can loop forever | not implemented |
| 9 | Optional: MMU/MPU isolation and XN | protect kernel from app | `BLOCKED` |

Until 4, 5, 6 and 8 exist, native execution is not safe even though the CPU can
execute the instructions. `INFERRED`.

## 14. What was not verified

- Cortex-A7 TRM specifics (cache line sizes, MPU presence on UMS9117, VBAR
  reset value): not read; `UNKNOWN`/`BLOCKED`.
- ARM ARM page numbers for exceptions, faults and cache maintenance: not read;
  citations marked `BLOCKED`.
- No device test, no flash, no execution of the VXP.


---

## Part 9 — API implementation matrix

Status: research only. No code change; the table below is generated from the
binary and from the current source, not hand-edited. Date: 2026-12-10.

## 1. How the numbers fit together

| Number | Meaning | Evidence |
|---|---|---|
| **59** | distinct `vm_*` strings in the Tank City code blob | regex `vm_[a-z0-9_]{2,40}` over `build/tank_ro.bin` -> exactly 59 names (`VERIFIED_TANKCITY`) |
| **58** | of those 59, names with a real prototype in the MRE SDK headers | `gtrxAC/mre-makefile` `sdk/include/*.h`, commit `ca2c07b5...` (`VERIFIED_MRE_SDK`) |
| **1** | names still without prototype: `vm_app_log` | `UNKNOWN_SIGNATURE` |
| **6** | implemented in MCR (`MCR_API_IMPLEMENTED`, `implemented=1`) | `src/mcr/api/mcr_api.c` table, asserted by `tests/mcr/mcr_test.c` (`mcr_api_implemented_count()==6`, `api.implemented=6`) |
| **53** | binary names not implemented = 59 - 6 | arithmetic |
| **61** | rows in the MCR API table | 59 binary names + `vm_file_read` + `vm_timer_create`, which MCR lists but Tank City does not import |
| **55** | "missing" figure used in the architecture report | 61 rows - 6 implemented; it counts the two extra rows. It is **not** 59 - 6 |
| **0** | APIs observed running | no execution was performed in this or the earlier research tasks |

So: 59 = 6 implemented + 53 not implemented; 55 = 53 + 2 extra table rows.
Both numbers are correct for what they count; they must not be mixed.
`VERIFIED_TANKCITY` + `VERIFIED_MRE_SDK` + source.

## 2. Matrix (59 rows)

Columns: binary presence, SDK prototype (header:line), MCR implementation,
runtime observation. "Runtime observed" is `none` for every row because the game
has never been executed under MCR.

| API | In binary | SDK prototype | Implemented in MCR | Runtime observed | Status |
|---|---|---|---|---|---|
| `vm_app_log` | yes | none | no | none | UNKNOWN_SIGNATURE |
| `vm_ascii_to_ucs2` | yes | `vmchset.h:114` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_audio_play_bytes` | yes | `vmmm.h:254` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_audio_stop` | yes | `vmmm.h:326` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_calloc` | yes | `vmsys.h:397` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_create_timer` | yes | `vmtimer.h:72` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_exit_app` | yes | `vmsys.h:580` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_file_commit` | yes | `vmio.h:918` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_file_open` | yes | `vmio.h:862` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_file_write` | yes | `vmio.h:905` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_font_set_font_style` | yes | `vmgraph.h:1651` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_free` | yes | `vmsys.h:420` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_get_malloc_stat` | yes | `vmsys.h:373` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_get_tick_count` | yes | `vmsys.h:604` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_get_time` | yes | `vmsys.h:154` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_active_layer` | yes | `vmgraph.h:410` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_blt` | yes | `vmgraph.h:833` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_canvas_set_trans_color` | yes | `vmgraph.h:1712` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_create_canvas` | yes | `vmgraph.h:726` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_create_layer` | yes | `vmgraph.h:382` | yes | none | IMPLEMENTED |
| `vm_graphic_create_layer_ex` | yes | `vmgraph.h:1133` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_delete_layer` | yes | `vmgraph.h:395` | yes | none | IMPLEMENTED |
| `vm_graphic_draw_image_from_memory` | yes | `vmgraph.h:1884` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_fill_rect_ex` | yes | `vmgraph.h:1440` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_fill_roundrect_ex` | yes | `vmgraph.h:1423` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_flush_layer` | yes | `vmgraph.h:452` | yes | none | IMPLEMENTED |
| `vm_graphic_get_canvas_buffer` | yes | `vmgraph.h:755` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_character_height` | yes | `vmgraph.h:873` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_character_width` | yes | `vmgraph.h:888` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_img_property` | yes | `vmgraph.h:796` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_img_property_ex` | yes | `vmgraph.h:2024` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_layer_buffer` | yes | `vmgraph.h:424` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_pixel` | yes | `vmgraph.h:541` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_screen_height` | yes | `vmgraph.h:351` | yes | none | IMPLEMENTED |
| `vm_graphic_get_screen_width` | yes | `vmgraph.h:338` | yes | none | IMPLEMENTED |
| `vm_graphic_get_string_baseline` | yes | `vmgraph.h:1681` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_get_string_width` | yes | `vmgraph.h:901` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_line_ex` | yes | `vmgraph.h:1312` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_load_image` | yes | `vmgraph.h:780` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_mirror` | yes | `vmgraph.h:1093` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_rect_ex` | yes | `vmgraph.h:1368` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_release_canvas` | yes | `vmgraph.h:741` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_rotate` | yes | `vmgraph.h:1068` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_roundrect_ex` | yes | `vmgraph.h:1350` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_set_clip` | yes | `vmgraph.h:1011` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_set_font` | yes | `vmgraph.h:955` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_set_pixel` | yes | `vmgraph.h:558` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_set_pixel_ex` | yes | `vmgraph.h:1296` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_setcolor` | yes | `vmgraph.h:1265` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_graphic_textout_to_layer` | yes | `vmgraph.h:1669` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_load_resource` | yes | `vmres.h:62` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_main` | yes | `vmsys.h:480` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_midi_play_by_bytes` | yes | `vmmm.h:487` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_midi_stop` | yes | `vmmm.h:574` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_realloc` | yes | `vmsys.h:410` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_reg_keyboard_callback` | yes | `vmio.h:771` | yes | none | IMPLEMENTED |
| `vm_reg_pen_callback` | yes | `vmio.h:824` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_reg_sysevt_callback` | yes | `vmsys.h:538` | no | none | VERIFIED_MRE_SDK (not implemented) |
| `vm_vibrator_once` | yes | `vmmm.h:591` | no | none | VERIFIED_MRE_SDK (not implemented) |

Counts in this table: 59 rows; 58 with SDK prototype; 1 without
(`vm_app_log`); 6 implemented; 0 runtime-observed.

## 3. Two table-only rows (not imported by Tank City)

| API | In binary | SDK prototype | Implemented | Status | Note |
|---|---|---|---|---|---|
| `vm_file_read` | no | `vmio.h` (declared in the same SDK set) | no | NOT_IMPLEMENTED | MCR lists it; the game does not import it |
| `vm_timer_create` | no | declared as `vm_create_timer` in `vmtimer.h:72`; MCR's name `vm_timer_create` matches no SDK symbol | no | UNKNOWN_SIGNATURE (name mismatch) | MCR entry looks misspelled relative to the SDK; `vm_create_timer` is the verified name |

`VERIFIED_MRE_SDK` for the SDK side, source for the MCR side.

## 4. Status meanings in MCR (from `mcr_api.c`)

| MCR status | Count in the 61-row table | Meaning |
|---|---|---|
| `IMPLEMENTED` | 6 | code exists and is exercised by tests |
| `NOT_IMPLEMENTED` | several | prototype known, body absent |
| `BLOCKED` | `vm_file_write`, `vm_calloc`, `vm_free`, `vm_realloc` | no writable store / arena policy |
| `INTERFACE_ONLY` | `vm_reg_sysevt_callback`, `vm_app_log`, `vm_exit_app`, `vm_main`, `vm_reg_pen_callback` | name known, behaviour absent |
| `UNKNOWN_SIGNATURE` | the rest | name only |

The MCR notes still say "no header found" for `vm_load_resource`,
`vm_audio_play_bytes`, `vm_midi_play_by_bytes`, `vm_audio_stop`,
`vm_ascii_to_ucs2`, `vm_audio_*`, `vm_vibrator_once`, `vm_get_*`, etc. Those
notes are now stale: the prototypes exist (this document and
`Part 7`). Updating them is a separate task; this task
does not touch code.

## 5. Consistency checks

- Sum: 6 implemented + 53 not implemented = 59 binary names. Checks.
- Prototype coverage: 58 + 1 = 59. Checks.
- Table size: 59 binary + 2 extra = 61; 61 - 6 = 55. Checks with the earlier
  "55 missing" figure.
- Implemented names are all in the binary: yes (6 of 6 appear in the 59).
- No runtime evidence exists for any row, so no row claims `PARTIAL` or
  observed behaviour.

## 6. Labels

`VERIFIED_TANKCITY` (59 names), `VERIFIED_MRE_SDK` (58 prototypes with
header:line), source/arithmetic (counts), `UNKNOWN_SIGNATURE` (`vm_app_log`).


---

## Part 10 — Executor reassessment

Status: research only. No executor, no code change, no commit, no measurement.
Date: 2026-12-10.

Inputs: `Part 6`, `Part 7`,
`Part 8`,
`Part 9`, and the merged Tank City report.

## 1. What changed since the first architecture report

| Finding | Effect on the decision |
|---|---|
| The two SVCs are **semihosting `SYS_EXIT` (0x18) and `SYS_WRITEC` (0x03)**, not heap-info, and the exit path is statically reachable | any executor must have an SVC policy on day one, native or interpreted |
| 58 of 59 imports now have real prototypes (only `vm_app_log` unknown) | the API surface is no longer the main unknown; the runtime behaviour is |
| MasstelOS has no MMU, no vectors, no CP15 code, no context switch, 16 KiB stack, one RWX segment | native execution has no fault containment and no defined SVC target today |
| MasstelOS runs privileged with interrupts masked forever | an app that needs timers/keys has no interrupt source; a poll loop must be designed |
| `vm_app_log` has no prototype, only an import-library symbol | one log call cannot be implemented correctly yet without guessing |

## 2. Option A — native ARM execution

### 2.1 What still argues for it

- Guest and host are both ARM32: no instruction translation is needed, so the
  flash cost of an executor is near zero. `INFERRED`.
- Tank City's startup performs its own RW copy and ZI clear
  (merged report Part 2), so the loader does not need to understand the
  relocation table, only to place the RW image at `image+0x3874C`.
- The entry ABI needs exactly what MREmu provides: `r9` = data base, a 5-word
  context block, a valid SP. All three are cheap to provide. `VERIFIED_TANKCITY`.

### 2.2 What blocks it today

| Blocker | Evidence | Status |
|---|---|---|
| No vector table: SVC/abort/undef go to an address MCR does not control | `Part 8` §0, §5, §6 | `BLOCKED` |
| No MMU/MPU: no XN, no user mode, no fault isolation | same, §3, §4, §11 | `BLOCKED` |
| No context switch: cannot leave the app and come back safely | same, §10 | not implemented |
| No app-exit mechanism (app calls semihosting exit) | `Part 6` §4.1, §7 | not implemented |
| 53 of 59 imports unimplemented, so the app would fault/hang early | matrix | not implemented |
| No decision on where the app image lives relative to the 0x80800000 game slot and the 0x80100200 payload | `arm_main.c`, `link.ld` | `UNKNOWN` |

So native execution is not blocked by the CPU. It is blocked by the OS
facilities around it. Choosing it "because Cortex-A7 is ARM32" is not a valid
argument; the valid argument is "no translation cost", and that only pays off
after the six blockers above are solved.

### 2.3 Cost if the blockers are solved (estimates, not measurements)

| Item | Estimate | Basis |
|---|---|---|
| Loader + context setup + `r9`/SP | few hundred bytes of ARM code | shape of MREmu's `ads_start` (56 lines) |
| SVC trap handler | tens of bytes + vector table + 4-8 entries | one decode + 3 operations |
| App memory | 231.244 RO + 76 RW + 5.360 ZI + 128 context + stack | binary and container |
| Stack | 4-16 KiB | AAPCS32 alignment + app use; no measurement |
| Fault handlers | small, but need a policy and a recovery path | `INFERRED` |
| Isolation | MMU page tables or MPU regions: page-table memory + code | `INFERRED`; Cortex-A7 MMU present, UMS9117 config `UNKNOWN` |

RAM remains trivial against 48/64 MB; the cost is engineering risk, not bytes.

## 3. Option B — ARM interpreter

### 3.1 Why it looks stronger after Phase 2

- It answers the runtime questions that static analysis cannot: does the app
  call context+4, does it take the semihosting exit path, which imports does it
  actually use, how deep does its stack go.
- It gives fault containment without an MMU: every load/store can be bounds
  checked against the app arena.
- SVC is just another opcode: `SYS_EXIT` becomes "stop the app", `SYS_WRITEC`
  becomes "log a byte", and no vector table is needed.
- It does not need executable-mapping decisions.

### 3.2 What it costs

| Item | Estimate | Basis |
|---|---|---|
| Decoder + core | largest flash cost of the three; exact size `UNKNOWN` | no implementation exists |
| Instruction coverage | must cover the subset the app executes; which subset is `UNKNOWN` | no trace exists |
| Thumb support | needed only if the app switches state; `UNKNOWN` | merged report Part 1 §3 |
| Speed | not measured. A straightforward interpreter is typically several times
slower than native, but no number is claimed here | `INFERRED` only |

### 3.3 Recommended first use

As a **host-side diagnostic harness**, not as the phone runtime: run the image
under an interpreter on the PC, with `vm_*` calls logged, to obtain the facts
that gate every later decision (call graph, import usage, stack depth,
semihosting path, exit reason). This is the cheapest way to remove `UNKNOWN`
labels, and it does not touch the firmware.

## 4. Option C — dynamic translation / JIT

Unchanged conclusion, now with one more argument against it:

- Guest ISA = host ISA, so translation adds cost and bugs for no instruction-set
  gain. `INFERRED`.
- A JIT needs writable+executable memory and I-cache maintenance after every
  translation; MasstelOS has no cache maintenance code and no MMU to create a
  RX alias. `VERIFIED_MASSTELOS_SOURCE` + `VERIFIED_ARM_STANDARD` (cache
  maintenance requirement; page `BLOCKED`).
- It does not solve the SVC or fault problems by itself.
So: not recommended. `INFERRED`.

## 5. Revised comparison

| Criterion | A native | B interpreter | C JIT |
|---|---|---|---|
| Needs MMU/vectors before first run | yes | no | yes |
| SVC policy effort | vector + handler | opcode case | opcode case |
| Fault containment | none today | strong | medium |
| App exit handling | needs trap | trivial | trivial |
| Flash cost | lowest | medium-high | highest |
| RAM cost | ~240 KB + stack | image + state | image + code cache |
| Debuggability | low | highest | lowest |
| Answers runtime unknowns | no | yes | yes |
| Blocked today | yes (6 blockers) | no | yes |
| Fit for 48/64 MB | fits | fits | fits but unjustified |

## 6. Decision gates (for the next task, not implemented here)

1. **Gate 1 — facts.** Run the image in a host interpreter/harness and record:
   import calls, context+4 usage, stack high-water mark, whether the semihosting
   exit path executes, exit reason. Until this exists, `UNKNOWN` stays.
2. **Gate 2 — API surface.** Implement the imports the trace shows as actually
   used, not all 58. `vm_app_log` remains blocked on its signature.
3. **Gate 3 — containment.** Decide: MMU + User mode + SVC gate, or MPU, or
   interpreter-only. Without one of these, native execution endangers the OS.
4. **Gate 4 — only then** choose native vs interpreter for the device. Native is
   justified if containment exists and no translation is needed; interpreter is
   justified if containment cannot be built.

No gate has been passed in this task. No performance number is claimed: none was
measured.

## 7. Explicit non-actions

- No executor, no SVC handler, no loader, no API body was written.
- No test was run against the game.
- Nothing was committed or pushed.

---

## Part 11 — Phase 3: host-side diagnostic harness (implementation + run)

Status: implementation done, harness runs, game executed on the host only.
No firmware code, parser, container format or game file was modified. Nothing
committed or pushed. Date: 2026-12-10.

### 11.1 What was built

| Item | Path | Notes |
|---|---|---|
| Host harness | `tools/mcr_host/mcr_host.py` | Python 3.13 + Unicorn 2.1.4, PC only |
| Run log (text) | `docs/mcr/diagnostics/tankcity_run.txt` | summary + call counts + regs at stop |
| Run log (JSON) | `docs/mcr/diagnostics/tankcity_run.json` | summary, every API call, 200-insn trace |

The harness is not part of the firmware build. It adds no dependency to the
device: `build.sh` still passes (exit 0, three C test suites as before), because
no C file was touched.

Engine choice: **Unicorn 2.1.4** (pip wheel into `.tools/py`). QEMU was not
installed or needed: the harness must call host Python on every API hit and read
guest memory from Python, which Unicorn exposes directly (code hook, interrupt
hook, memory hooks, register access, instruction count, timeout). QEMU user-mode
would need a GDB stub and an external agent for the same result. Unicorn licence
is GPL-2.0; it is used as a host tool only and is not linked into MasstelOS.

### 11.2 Harness behaviour (what it does, honestly)

1. Parses the VXP in Python: trailer (`\xB4VDE10`, u32 1, 64-byte signature,
   u32 tags_pos, 8 zero bytes at the end), the 9-word info block before the
   `u32 36` marker, tags, and the 55-entry resource directory. RO/RW are
   inflated with Python `zlib`; both sizes are checked against the info block.
2. Maps a guest: RO at `0x00100000`, RW at `+0x3874C`, ZI after it; context page
   at `0x01FFF000`; `data_base = 0x02000000`; stack `0x02100000` (64 KiB);
   heap `0x04000000` (8 MiB); import bridge `0x00200000`; idle `0x002F0000`.
3. Sets the entry ABI the binary needs: `r9 = data_base`, SP = stack top - 8,
   `[SP] = 0`, `[SP+4] = idle`, LR = idle, ARM state, and the 5-word context at
   `data_base-0x80` (SP, sym-entry thunk, heap_base, heap_limit, 3072).
4. Import bridge: the app calls the context+4 pointer with a name in `r0`; the
   thunk answers with a per-name trampoline address. Each trampoline is one
   `svc #0x800000|idx`; the interrupt hook logs `r0-r3`, caller LR, SP and 4
   stack words, then returns a **stub value that is invented and marked as such**
   (240/320 for screen size, 1 for layer handles, a bump-allocated pointer for
   `vm_calloc`/`vm_realloc`, real resource bytes for `vm_load_resource`, 0
   otherwise).
5. Semihosting: SVC immediate `0x123456` is decoded per the Arm spec —
   `SYS_EXIT (0x18)` stops the app with its reason, `SYS_WRITEC (0x03)` logs one
   byte, `SYS_HEAPINFO (0x16)` is recorded but not emulated.
6. Lifecycle: when the guest reaches the idle address it is "returned to idle".
   With `--events N` the harness then calls each registered timer callback N
   times (address and interval come from the app's own `vm_create_timer` calls;
   no event id is guessed).
7. Safety: instruction limit, wall timeout, unmapped-access hook that records
   PC/LR/SP and stops, no host filesystem, no network, no device access.

Self-test: `--selftest` runs 5 checks (ARM execution, SVC interrupt + PC
semantics, write hook, unmapped-read fault). Result: **5 PASS / 0 FAIL**.

### 11.3 Container checks (reproduced in the harness)

| Item | Value |
|---|---|
| File SHA-256 | `d0f3f6cc…5ac2b` (matches earlier work) |
| RO decompressed | 231.244 B, SHA-256 `444f318c…936b37` (matches) |
| RW decompressed | 76 B |
| ZI | 5.360 B |
| Resources | 55 entries; directory at `0x17685` |
| Info block | 9 words at `0x574DC`; `u32 36` at `0x57500`; tags at `0x57504` |

`VERIFIED_TANKCITY` for every value; the harness re-derives them, it does not
trust the documentation.

### 11.4 Run result (two invocations)

Command:

```
PYTHONPATH=.tools/py py -3 tools/mcr_host/mcr_host.py \
  --vxp "D:/Downloads/Tank City 240x320.vxp" \
  --out docs/mcr/diagnostics --max-insns 5000000 --timeout 20 --events 1
```

| Metric | Startup only | Startup + 1 timer round |
|---|---|---|
| Instructions | 53.923 | 171.009 |
| Host time | 0.19 s | 0.18 s |
| Stop reason | returned to idle (`0x002F0000`) | returned to idle |
| Faults | 0 | 0 |
| SVC (semihosting) | 0 | 0 |
| API calls | 484 | 820 |
| Unique APIs | 16 | 21 |
| Stack used | 612 B (lowest `0x0210FD9C`) | 612 B |
| Heap | 71.736 B / 688 allocs / 0 fail | 73.584 B / 691 allocs / 0 fail |

Interpretation (`INFERRED` from the trace):

- Startup completes. The app logs `vm_main` (`qvm.tank.qv.c:20`) and
  `g_app_start new` (`qvmengine.c:183`) through `vm_app_log`, registers
  sysevt/keyboard/pen callbacks, creates two timers (10 ms and 50 ms), allocates
  ~690 blocks, then **returns to idle**. It is an event-driven app: `vm_main`
  returns and work continues in callbacks/timers.
- With one timer round the app loads resource `5.dat` (1.760 B), logs
  `ih->rid:5` and `ih->draw_buffer:1`, and calls
  `vm_graphic_draw_image_from_memory(0, 0x26, 0x77, buf=0x04011838)`.
  So it reached the image-draw path, not the game logic yet.
- No semihosting SVC executed in this window: `SYS_EXIT` was not reached, the
  writec stub was not called, and no fault occurred.

### 11.5 APIs actually called (21 of 59)

| API | Calls | Note |
|---|---:|---|
| `vm_calloc` | 690 | sizes 12..124 B; bump allocator |
| `vm_get_tick_count` | 33 | returned 0 (not modelled) |
| `vm_font_set_font_style` | 22 | returned 0 |
| `vm_graphic_set_font` | 22 | returned 0 |
| `vm_get_time` | 19 | returned 0, **no struct written** (see 11.7) |
| `vm_get_character_height/width` | 5 / 1 | returned 0 |
| `vm_graphic_get_string_baseline` | 5 | returned 0 |
| `vm_graphic_get_screen_width/height` | 1 / 1 | 240 / 320 |
| `vm_graphic_active_layer` | 4 | returned 0 |
| `vm_graphic_set_clip` | 4 | returned 0 |
| `vm_graphic_fill_rect_ex` | 1 | returned 0 |
| `vm_graphic_setcolor` | 1 | returned 0 |
| `vm_graphic_draw_image_from_memory` | 1 | buffer = resource copy |
| `vm_load_resource` | 1 | `5.dat`, 1.760 B, real bytes |
| `vm_create_timer` | 2 | 10 ms, 50 ms |
| `vm_reg_sysevt_callback` | 1 | cb `0x11933C` |
| `vm_reg_keyboard_callback` | 1 | cb `0x119BAC` |
| `vm_reg_pen_callback` | 1 | cb `0x119D7C` |
| `vm_app_log` | 4 | see 11.6 |

The other 38 imports were resolved by the app but never called in this window
(`IMPORT_ONLY`, not `UNUSED`).

### 11.6 `vm_app_log` evidence (signature still UNKNOWN)

Four calls, all from LR `0x10E24C`. `r0` always pointed to a complete,
already-formatted line ending in `\r\n`; `r1` still held the address the bridge
had just returned (`0x200108`), `r2` pointed to a different stack string.

| # | Line at `r0` |
|---|---|
| 1 | `…\t5\tqvm.tank.qv.c:20\tvm_main\r\n` |
| 2 | `…\t5\tqvmengine.c:183\tg_app_start new\r\n` |
| 3 | `…\t4\tnative_javax_microedition_lcdui_Image.c:244\tih->rid:5\r\n` |
| 4 | `…\t4\tnative_javax_microedition_lcdui_Image.c:279\tih->draw_buffer:1\r\n` |

A full formatted line in `r0` is consistent with `(const char *text)` or with a
variadic `(level, fmt, ...)`. The two are not distinguishable from these calls,
so the prototype stays `UNKNOWN_SIGNATURE`. No prototype was invented.

### 11.7 Answers to the Phase 3 questions that now have evidence

| Question | Answer | Label |
|---|---|---|
| Entry offset | 0 in the RO image, ARM state | `VERIFIED_TANKCITY` (harness executed it) |
| `r9` = data_base | required: the app reads `[sb-0x7C]`/`[sb-0x80]` | `VERIFIED_TANKCITY` |
| Context words used | +0 (SP) and +4 (sym-entry) used; +8/+12/+16 not observed | `VERIFIED_TANKCITY` |
| Copy pass works | yes, RW 76 B copied to `sb`, ZI 5.360 B cleared, once | `VERIFIED_TANKCITY` (trace) |
| Initial SP | ours; app moved SP via context[0] at `0x3406C` | `VERIFIED_TANKCITY` (execution) |
| Stack high-water | 612 B for startup + 1 timer round | `VERIFIED_TANKCITY` (pattern scan, method in §11.2) |
| Heap peak | 73.584 B / 691 allocations, 0 failures | `VERIFIED_TANKCITY` (bump allocator) |
| App model | event-driven; `vm_main` returns to idle | `STRONGLY_SUPPORTED` |
| Exit | not reached; `SYS_EXIT` never executed | `VERIFIED_TANKCITY` (no SVC) |
| Graphics | only `draw_image_from_memory` reached; no layer/canvas created | `VERIFIED_TANKCITY` |
| Keyboard/pen/sysevt inputs | delivered never (ids unknown) | `UNKNOWN` |

### 11.8 Limits of this result (must not be over-read)

1. Every API return value except `vm_get_screen_*`, `vm_load_resource` and the
   allocators is a stub constant. The trace shows what the app **asks for**, not
   what the real runtime would give it. `PARTIALLY_VERIFIED`.
2. `vm_get_time` returns 0 and writes no structure, which is why the app's log
   timestamps print as `-1414812757` (our 0xAB stack pattern): the harness, not
   the app, produces that garbage. `VERIFIED_TANKCITY` (trace) + harness bug.
3. No pixels exist: the framebuffer/panel path is not implemented, so "the game
   draws" cannot be claimed beyond the call sequence.
4. Event ids for sysevt and key codes are not known, so the app's main loop and
   input handling were not exercised. No id was guessed.
5. This is a PC run under Unicorn. It says nothing about TA-1272 timing,
   memory limits or firmware ABI. It is **not** evidence that MasstelOS runs VXP
   on the phone.
6. Unicorn's SVC delivery reports PC after the instruction; the harness handles
   that explicitly. A different engine would need the same care.

### 11.9 Next steps (ordered, no native executor recommended)

1. Implement `vm_get_time` (write the `vm_time_t` fields) and
   `vm_get_tick_count` (milliseconds) in the harness so timestamps and timing
   logic become meaningful.
2. Serve the remaining resources by name (`vm_load_resource` already returns
   real bytes) and see whether the app requests more than `5.dat`.
3. Find the sysevt ids the app handles by reading its sysevt handler
   (`0x11933C`) statically; only then deliver events. Do not guess ids.
4. Implement the graphics call set the trace proves is used, in this order:
   `setcolor`, `set_clip`, `fill_rect_ex`, `draw_image_from_memory`,
   `active_layer`, `set_font`/`font_set_font_style`, `get_string_baseline`.
   A host framebuffer dump then proves drawing without any device.
5. Only after 1-4: decide native vs interpreter for the phone. Phase 3 gives no
   reason to change the earlier conclusion (host interpreter first, native only
   with vectors, fault policy and containment).

### 11.10 Test and build status

| Check | Result |
|---|---|
| `py -3 tools/mcr_host/mcr_host.py --selftest` | 5 PASS, 0 FAIL |
| `./build.sh` | exit 0; three C suites unchanged |
| C sources modified | none |
| Game file modified | no (read-only; hash unchanged) |
| Committed / pushed | no |

### 11.11 Correction (Phase 4): resource offsets were wrong here

The Phase 3 claims that the resources were unreadable noise were caused by a bug
in this harness, not by the game. Directory offsets are relative to
`info.res_off`; Phase 3 added them to nothing, so it served bytes from the
compressed RO stream. After the fix (`abs_off = res_off + off`) the resources
are ordinary files: `5.dat` is a 163x81 8-bit-palette **PNG**. Instruction and
call counts did not change (171.009 / 820). Details: `MCR_TANKCITY_PHASE4_GRAPHICS_REPORT.md`.

