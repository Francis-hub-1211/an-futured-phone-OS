# Nokia 215 (RM-1111) firmware — can it give us the MRE runtime?

Status: **probe done, decryption blocked**. Phase 5 is not affected: the harness
keeps running `Tank City 240x320.vxp` under Unicorn.

Package probed:
`D:\Downloads\Nokia_215_RM-1111_V13.01.11_024_TR_MIRA\Firmware`, five `MMM`
files plus one `.vpl` XML. Nothing in the package was modified; the probe only
reads.

Reproduce:

```bash
py -3 tools/mcr_host/mcr_fwprobe.py \
  --dir "D:/Downloads/Nokia_215_RM-1111_V13.01.11_024_TR_MIRA/Firmware" \
  --json docs/mcr/diagnostics/nokia215_firmware_probe.json
```

## A. What the phone is (background)

| Fact | Value | Evidence |
| --- | --- | --- |
| Platform | Series 30+, MediaTek MAUI | lpcwiki / gtrxac wiki `MediaTek MRE` |
| MRE version | 3.1.00 | device table in `gtrxac.fi/wiki/MediaTek_MRE` — `CONFIRMED` (third-party table, not our measurement) |
| RAM reported to apps | 3066 kB | same table — `CONFIRMED` |
| Runs `.vxp` | Yes, preinstalled apps are VXP | `lpcwiki.miraheze.org/wiki/Nokia_215` — `CONFIRMED` |

So a real MRE 3.1 target exists for our game. It is a reference for the API
version, not for the binary layout of the game.

## B. What is readable in the package — `CONFIRMED`

Every file starts with a MediaTek GFH block:

```
0000: 4d 4d 4d 01 38 00 00 00 46 49 4c 45 5f 49 4e 46 4f   MMM.8...FILE_INFO
0010: 4f 00 00 00 00 00 00 00 01 04 00 02 ff ff ff ff
0020: <total size, LE> ff ff ff ff 44 00 00 00 ...
0038: 4d 4d 4d 01 0c 00 0d 02 00 01 07 00               MMM......... (2nd GFH, 12 bytes)
0044: <body>
```

* offset `0x20` = total file size, offset `0x28` = payload offset.
* the second GFH at `0x38` is 12 bytes long (`0x0c`), so the payload starts at
  `0x44` in all five files.

Everything after `0x44` is high-entropy data, so the readable part of the
package is 68 bytes per file.

## C. Statistics of the payload

| File | Body bytes | Entropy | Duplicate 16-byte blocks |
| --- | --- | --- | --- |
| `..._ROM_eMP_13.01.11` | 1 507 264 | 7.9984 | 3 144 / 94 204 |
| `..._VIVA_eMP_13.01.11` | 4 328 696 | 8.0000 | 2 / 270 543 |
| `..._LANG_PACK_ROM_AD_eMP_...` | 4 359 912 | 7.9998 | 791 / 272 494 |
| `..._CUSTPACK_ROM_AD_EURO_DE_eMP_...` | 102 988 | 7.9983 | 0 / 6 436 |
| `..._JUMP_TABLE_AD_EURO_DE_eMP_...` | 1 108 | 7.7975 | 0 / 69 |

Two readings follow:

1. Entropy `7.998 – 8.000` over the whole body means no code, no strings and no
   resource headers can be recognised. A plain MAUI ROM image would show long
   runs of ARM code and ASCII; this one shows none. `CONFIRMED` (measurement).
2. The duplicate blocks in `ROM` are all at distances that are multiples of
   4096: `4096, 8192, 36864, 40960, 126976, 131072`. Equal 16-byte blocks appear
   only at the same offset inside a 4 KiB page. This means the transform keeps
   equal plaintext equal (block mode or a keystream that restarts per page) and
   that the plaintext is organised in 4 KiB pages. `STRONGLY_SUPPORTED`.

The one-byte-per-position agreement between `ROM` and `CUSTPACK` bodies is
0.296, against 0.0039 expected for unrelated random data. Two very different
files agree at the same positions, so the transform is keyed by absolute offset
and not by file content — a fixed keystream or a page-keyed block mode.
`STRONGLY_SUPPORTED`.

## D. Signature hits are false positives — `CONFIRMED`

The probe finds `gzip` (`1f 8b`) in three files, `bzip2` (`BZh`) once and
`lzma_alone` once:

* a two-byte magic appears about once per 65 KiB in random data, and these files
  hold 1.5–4.3 MiB, so 0–3 hits is the expected count;
* inflating at those offsets fails (`invalid code lengths set` / `incorrect
  header check`).

No `ALICE_1`, `ALICE_2`, `CAKE` or `CATD` magic is present anywhere, so the
public MediaTek unpackers (`donnm/mtk_fw_tools`) cannot open these files: they
need the `ALICE_*` signature. `CONFIRMED`.

## E. Verdict on decryption — `PARTIALLY_VERIFIED`

* The container is understood (`GFH`/`MMM`, payload from `0x44`). `CONFIRMED`.
* The payload transform is not plain compression: it is offset-keyed, keeps
  equal blocks equal, and leaves no recognisable structure. `STRONGLY_SUPPORTED`.
* Which cipher and which key: `UNKNOWN`. No public source documents the
  `eMP` package that ships for the Nokia 215, and `hoi.st`'s MAUI knowledge base
  lists "fully encrypted" firmware as a category without a decryption method.
  `UNKNOWN`.
* Therefore the MRE runtime, the preinstalled VXP files and the language strings
  inside this package cannot be read today. A known-plaintext attack is not
  possible either: we know only the 68-byte header of each file.

## F. Routes that could still work (not done)

| Route | Needs | Risk |
| --- | --- | --- |
| BROM dump of a real Nokia 215 | the phone plus USB | read-only on the phone; gives plaintext flash, so the MRE runtime and the `mre/` VXP folder |
| Key from the bootloader / download agent | a plaintext dump first | circular without route 1 |
| Official MRE SDK simulator (`MoDIS`, `MRELauncher.exe`) | SDK 3.0.00.20, VS2008 | runs x86 `.vc.vxp` builds only, so it cannot run our ARM `Tank City 240x320.vxp` |
| Community CFW builders | trust in third-party images | none of the found threads publish an unpack of an RM-1111 package |

## G. Effect on Phase 5

None. Phase 5 still needs the Unicorn harness to answer the runtime questions
(`VM_MSG_PAINT` and the 50 ms timer clearing the splash). The firmware adds one
useful constant only: the target runtime is **MRE 3.1.00 with 3066 kB of RAM**,
which is worth stating in the Phase 5 report next to the SDK header evidence.
