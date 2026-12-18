# MRE — chạy VXP dạng ELF và kiểm tra tương thích bằng app thật (2026-12-18)

## 1. Vì sao

Trước đây runtime chỉ nạp được dạng **packed** (zlib, ADS — Tank City). Khi chạy
thử các app MRE mã nguồn mở, **mọi file đều bị từ chối** ("not a packed VXP
container"): app homebrew build bằng GCC (mre-makefile, TinyMRESDK) và app RVCT
đều là **ELF ARM** + section `.vm_res` + khối tag ở cuối.

## 2. Đã làm

| Phần | Nội dung | Bằng chứng |
| --- | --- | --- |
| Container | Nhận ELF ARM 32-bit LE; đọc tag + khối kết thúc 86 byte; đọc resource từ `.vm_res` (offset là offset trong file, do packer cộng sẵn) | test `mre-elf` |
| Tên UCS-2 | Tag tên của app GCC là UCS-2LE ("B\0i\0t\0…") → trước hiện "B"; giờ đổi sang ASCII | `mre-elf`: "ElfTest", "Francis" |
| Loader | Nạp PT_LOAD theo program header; áp `R_ARM_RELATIVE` (+delta), `ABS32`/`GLOB_DAT`/`JUMP_SLOT` (địa chỉ ký hiệu đã dời, 0 nếu chưa định nghĩa) — quy tắc của MREmu `ArmApp.cpp` (MCR_MREMU_ANALYSIS.md §2.1). Loại relocation lạ → dừng nạp, nêu số loại | `mre-elf` + đột biến bỏ delta → 7 FAIL |
| Entry | `r0 = vm_get_sym_entry`, `r1 = r2 = 0`, LR = idle (MREmu `ArmApp.cpp:269`, MCR_RELOCATION_SPEC.md §7.7) | fixture gọi được import qua r0 |
| API mới (thật) | `vm_sprintf`, `vm_vsprintf` (va_list AAPCS), `vm_get_filename`, `vm_graphic_get_layer_count`, `vm_mul_lang_set_lang/get_lang` | `mre-fmt` (so với snprintf của host) |
| API mới (trả "không có" theo header) | `vm_selector_run`, `vm_input_text/2/3`, `vm_input_set_editor_title`, `vm_sim_card_count`, `vm_sms_get_box_size`, `vm_pmng_set_bg`, `vm_pmng_get_process_property`, `vm_start_app`, `vm_start_native_browser`, `vm_*camera*`, `vm_editor_*` | mã trả về lấy từ header SDK, ghi trong `MRE_API_MATRIX.md` |

Fixture test là **app của chính mình** (`tests/mcr/elfapp/app.c`, build bằng
`tools/mkelfapp.sh`): ELF `-pie` có relocation thật, một resource trong
`.vm_res`, tên UCS-2. Không commit file VXP của bên thứ ba.

## 3. App thật đã chạy thử (chỉ dùng cục bộ, không đưa vào repo)

Nguồn: repo GitHub do chính tác giả công bố mã nguồn kèm bản build.

| Repo | File | Giấy phép |
| --- | --- | --- |
| github.com/BitcoinComfy/BitcoinMRE | `arm/Default.vxp`, `Mainnet.vxp`, `Testnet.vxp` | mã nguồn mở (README) |
| github.com/RDZDX/qrgp, qrsp | `Qrgp.vxp`, `Qrsp*.vxp` (7 file) | MIT |
| github.com/RDZDX/textvp, textvp_v2, tfilec, config_parser, oawpp, ralp, sttxt, photop, niblp | 15 file | không có file LICENSE (mã nguồn công khai) |

Kết quả (`mrerun`, 3 giây, phím OK/xuống/OK/phải):

| | Trước | Sau |
| --- | --- | --- |
| Mở được | 0 / 25 | **25 / 25** |
| API không trả lời | — | **0** (trước khi thêm các hàng ở §2 là 20 tên) |
| App dừng vì lỗi | — | 0 (Niblp, Ralp tự `vm_exit_app` vì là trình khởi chạy app khác) |

BitcoinMRE vẽ đúng giao diện Nuklear (điều khoản, ô "Accept T&C", nút "Next").

## 4. Còn thiếu (cần giao diện hệ thống, chưa có)

- Trình chọn file của hệ thống (`vm_selector_run`) — sẽ nối với app Quản lý tệp
  (nhánh `wip/file-manager`).
- Màn nhập chữ (`vm_input_text*`, `vm_editor_*`) — cần bộ gõ T9 tiếng Việt.
- Chạy app thứ hai (`vm_start_app`).
- Camera, SIM, SMS, trình duyệt: không có phần cứng/stack.

## 5. Tái hiện

```
git clone --depth 1 https://github.com/BitcoinComfy/BitcoinMRE
./build/mrerun BitcoinMRE/arm/Default.vxp --ms 3000 --shots 2900 --out /tmp/vx
```
Dòng `missing:` của `mrerun` liệt kê các import app gọi mà runtime chưa trả lời.

## Game batch of 2026-12-18 (15 commercial VXPs supplied by the user)

The files stay outside the repo. Each was run for 5 s with `mrerun` (OK, Down,
OK, Right). Before the fixes, 12 of 15 ran. After them, 13 of 15 run, with no
unanswered import.

| Gap found | Fix |
|---|---|
| JPEG resources (Lock D Block splash, 80+ in G-FLY, Monster Match backgrounds) were refused | Baseline JPEG decoder `mre_jpeg.c`; 104/104 game JPEGs decode |
| `vm_dd_load_image`, `vm_dd_initialize_clip_rect`, `vm_graph_release_surface` (Girl Tetris, SDK 2.x names) | The `vm_dd_*` group from `vmgfxold.h`, mapped to the vm_graphic calls the header pairs them with |
| `vm_ucs2_string` (G-FLY passes the result to `vm_file_mkdir`) | ASCII to UCS-2 copy, two runtime slots |
| `vm_is_support_keyborad`, `vm_graphic_get_bits_per_pixel` | 1 and 2, as `vmio.h` / `vmgraph.h` define |
| `vm_get_gmobi_language` (Gangnam Puzzle dereferenced our 0) | `"en"`; the game copies 2 bytes and logs "sys lang: %s" |
| `vm_get_sysconf`, `vm_get_app_state_list` (no header) | Rows with evidence UNKNOWN: buffer untouched, 0, as before |
| One font size for all three `vm_graphic_set_font` sizes: Gmobi's GUI logs "Fails to calculate the font sizes" | Text drawn with the OS Inter fonts S/M/L (14/18/24 px); medium is the default (`vmgraph.h`) |
| `vm_font_set_font_style(bold, italic, underline)` overwrote the font size | No effect, returns SUCCEED |

Decoder accuracy, measured against Pillow:

| Picture | Difference |
|---|---|
| Greyscale | Within 2 levels |
| 4:4:4 | Within 2 levels |
| Smooth 4:2:0 / 4:2:2 | Within 3 levels |

The decoder replicates chroma (nearest), where Pillow interpolates. That
shows only at sharp colour edges.

These JPEG paths have no test file yet:

- restart intervals;
- 16-bit quantisation tables.

### Gmobi games: NULL reads (fixed with a null page)

**The fault.** Gangnam Puzzle and Sexygirl Puzzle stopped with a memory fault
on the key-up that follows OK on their title screen. Their log reads
`_handle_keyevt 2, -5` (down), then `1, -5` (up). After that, a GUI routine
reads `[NULL + 0xc]` for a widget the new screen has not built yet. The very
next instructions are `cmp r5, #0; bne ...`: the game handles a 0 there itself.

Ruled out before the fix:

| Cause | How it was ruled out |
|---|---|
| A missing import | None was unanswered |
| Key timing | Held 20 ms to 2.5 s, the same fault |
| The ACTIVE system event at start | Removed in an experiment, the same fault |
| Today's interpreter changes | The interpreter of `7e94e5a` faults at the same pc |

So the read is the game's own latent bug, one that real phones do not trap.
fpmre runs MRE games natively on SC6531, which has no MMU trap for such a read.

**The fix.** `mcr_arm.null_page_size`, set to `MRE_NULL_PAGE` (4 KB) for MRE
apps:

- A guest load below 4 KB that no region holds reads 0.
- Stores there still stop the app.
- A load that crosses the end still stops the app.
- Host reads of address 0 (`mcr_arm_region_of`, `read_bytes`) are still
  refused, so API handlers keep rejecting NULL.

The check is only on the miss path, so the fast path is unchanged (irbench
204.4 M).

Every such load is counted, with the first address and pc. `mrerun` prints
them as `null page: N load(s) ...`. In the 41 local VXPs only the two Gmobi
games read it: 4 loads in 5 s, first `[0xc]`.

**Result.** Both now reach their sound prompt, the main menu and the
difficulty screen.

**Still UNKNOWN.** What a real MRE phone returns at those addresses (0, or ROM
bytes). 0 is what the games' own check expects.
