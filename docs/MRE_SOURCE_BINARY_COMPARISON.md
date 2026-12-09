# MRE SOURCE ↔ BINARY COMPARISON

So sánh source và nhị phân của các dự án MRE, rồi so với `Tank City 240x320.vxp`.
Chỉ đọc; không sửa file gốc, không chạy binary.

## 1. Chuỗi build thật của một VXP native

Bằng chứng mạnh nhất là `BuildApp.bat` trong `RDZDX/mre_editor` (nguyên văn, đường dẫn máy tác giả):

```
1) "…\MRE_SDK\tools\ResEditor\CmdShell.exe" save  mre_editor.vcproj
2) arm-none-eabi-gcc -c -fpic -g -mcpu=arm7tdmi-s -fvisibility=hidden -mthumb
       -mlittle-endian -O2 -D__MRE_COMPILER_GCC__ -fno-exceptions …
       -D __MRE_SDK__ -D __MRE_VENUS_NORMAL__ -D __MMI_MAINLCD_240X320__
3)  arm-none-eabi-gcc -o mre_editor.axf … -fpic -msvr4-struct-return -pie
       -T MRE_SDK\lib\MRE30\armgcc\scat.ld
       -l:percommon.a -l:perfile.a -l:peraudio.a … (30 thư viện per*.a)
4) "…\ResEditor\CmdShell.exe" pack -silent -resolution 240x320 -o mre_editor.pkd
       -e AXF mre_editor.vcproj mre_editor.axf
5) "…\MRE_SDK\tools\PackDigist.exe" mre_editor.vcproj mre_editor "0.1.0" "RDZDX" "1500"
       "NotSupportBg" "Not Support rotate" … "9123456789123456" "content" "TCP Sensor … sso"
       "vxp" "GCC" "PKD" "UnCompress" "NoVPI" "Adaptable" "15728960" "UnSysMemAble" …
```

Suy ra mô hình đóng gói **[inferred, dựa trên 5 bước verified ở trên]**:

```
.c/.cpp --gcc -fpic -pie--> .axf (ELF ET_DYN, còn symtab)
        --ResEditor pack--> .pkd (resource đã trộn vào, offset chưa dịch)
        --PackDigist-----> .vxp (tag area + digest + offset resource đã patch)
```

Bản `gtrxAC` làm bước 4–5 bằng Python: `sdk/build.py` (5.980 B) đọc `.axf`, đọc
`manifest.json`, tìm chuỗi `AppLogo.img\0\x30\0\0\0\xe0` trong file, chèn resource, rồi
`insert_int32` sửa offset. Comment trong file tự nhận: *"Fix absolute address offsets in the
inserted resource file — Based on …/TinyMRESDK/PackApp/main.cpp"* **[verified]**.

Bản CMake (`elite_test`, `Chat_gui`, `lvglMreDemo`) chia hai nhánh **[verified, `AddMreExec.cmake`]**:

- `CMAKE_SYSTEM_NAME == Generic` → build `.axf` ARM thật (`-T common/scat.ld`);
- `WIN32` → build **DLL** cho giả lập MoDis (`add_library(SHARED … dll.def)`),
  `AddPackVxp.cmake` đặt suffix `.vc.vxp`.

## 2. Executable format của VXP native

[verified] 8/8 VXP native đọc được:

| Thuộc tính | Giá trị |
|---|---|
| Magic | `7f 45 4c 46` (ELF) |
| Class / data | ELF32, little-endian |
| `e_type` | 3 = `ET_DYN` (PIE) |
| `e_machine` | 40 (EM_ARM) — **trừ peanut: 0** |
| `e_flags` | `0x5000002` (bản cũ) hoặc `0x5000200` (bản mới) |
| `.interp` | `/usr/lib/ld.so.1` |
| `.vm_res` | có, chứa bảng tài nguyên |
| `.symtab` | **có** (không strip) |
| `.debug_*` | **có** (không strip debug) |
| Entry | nhảy vào `_start` của `common/gccmain.c` |

Không có "header VXP" riêng: file **chính là ELF**, chỉ thêm section `.vm_res` và tag area.

## 3. Symbol: source nào sống sót

### 3.1 Không strip

`mre_editor.vxp` có `.symtab` 8.048 B + `.strtab` 2.995 B → 493 symbol; `lvglMreDemo.vxp` có
65.952 B symtab → 4.095 symbol **[verified]**. Tên hàm nội bộ vẫn đọc được (`app_*`, `lv_*`…).

### 3.2 Hiện tượng hậu tố `.c`

Trong `.symtab` của các VXP RDZDX xuất hiện **cặp trùng**: `vm_calloc` *và* `vm_calloc.c`,
`vm_file_open` *và* `vm_file_open.c`… Ví dụ `chat_gui.vxp`: 76 symbol `vm_*` nhưng chỉ 39 tên
duy nhất **[verified]**. Đây là dấu vết của thư viện stub sinh tự động: mỗi API MRE được biên
dịch từ một file nguồn `<api>.c`, và tên symbol/file trùng nhau trong bảng symbol
**[inferred]**; hệ quả là đếm symbol thô sẽ **đếm đôi**.

### 3.3 Import được resolve động, không link cứng

[verified] `src/gccmain.c` của peanut và mtmine64 (giống `common/gccmain.c` của Chat_gui,
lvglMreDemo, elite_test):

```c
typedef VMINT(*vm_get_sym_entry_t)(char* symbol);
vm_get_sym_entry_t vm_get_sym_entry;
...
vm_get_sym_entry = (vm_get_sym_entry_t)entry;   /* entry do runtime MRE truyền vào */
...
vm_main();
```

Nghĩa là: `_start` nhận **con trỏ hàm tra symbol theo tên**, sau đó mọi `vm_*` được tra lúc
chạy. `vm_*` trong `.symtab` là **defined** (`shndx != 0`), **không** phải UND — bởi chúng là
stub trong app, không phải import của dynamic linker. Kiểm chứng: cả 8 VXP đều cho
`vm_* undefined = 0` **[verified]**.

### 3.4 Export duy nhất: `vm_entry`

[verified] `common/dll.def`, `mre_editor.def`, `Mrecp.def`, `Calcp.def` đều là:

```
EXPORTS
    vm_entry @1
```

Tức ABI công khai của app là **một** symbol `vm_entry` (không phải `vm_main`). `vm_main` là
hàm C do `gccmain.c` gọi.

## 4. AXF vs VXP: cái gì được thêm, cái gì đổi

### 4.1 Kích thước

| Cặp | AXF | VXP | Δ |
|---|---|---|---|
| calcp | 11.681 | 31.115 | +19.434 |
| mre_calendar | 12.596 | 16.149 | +3.553 |
| mre_editor | 10.346 | 26.373 | +16.027 |
| mrecp | 76.964 | 232.915 | +155.951 |

Δ không chỉ là resource: `.vm_res` của Calcp chỉ 110 B nhưng Δ là 19 KB → phần lớn Δ là
**section bị ghi lại/patch** (offset resource, tag area, digest, debug info khác đi)
**[inferred]**.

### 4.2 Tập symbol `vm_*` không khớp → AXF trong repo là bản build cũ

[verified, đếm trực tiếp]

| Cặp | AXF | VXP | Chỉ có ở AXF | Chỉ có ở VXP |
|---|---|---|---|---|
| calcp | 9 | 19 | `vm_input_text2` | `vm_file_*` (4), `vm_get_exec_filename`, `vm_get_removeable_driver`, `vm_get_system_driver`, `vm_wstr*` (4) |
| mre_calendar | 19 | 20 | — | `vm_font_set_font_style` |
| mre_editor | 20 | 49 | `vm_graphic_flush_layer` | `vm_calloc`, `vm_chset_convert`, 9×`vm_editor_*`, `vm_file_*`, `vm_malloc/realloc/free`, `vm_sprintf`, `vm_switch_power_saving_mode`, … |
| mrecp | 37 | 51 | `vm_reg_pen_callback` | `vm_calloc`, `vm_file_copy/delete/mkdir/rename/rmdir/write`, `vm_find_*_ext`, `vm_get_path`, … |

Hàm `vm_input_text2` **có trong AXF mà không có trong source hiện tại** → `.axf` được commit
từ một phiên bản source khác. Kết luận: **không dùng AXF làm "ground truth" cho VXP cùng tên**;
muốn so sánh nghiêm ngặt phải build lại từ source (chưa làm, vì không có SDK).

## 5. Resource được đóng gói thế nào

[verified] `.vm_res` = bảng `tên\0 + u32 offset + u32 size`, offset là **vị trí tuyệt đối
trong file VXP**; sau bảng là dữ liệu thật (PNG/GIF/text), cuối cùng là entry `mre-2.0`
(chuỗi phiên bản SDK 2.0).

Kiểm chứng chéo: `calcp` `.vm_res` = 110 B nhưng 2 resource chỉ 31 + 9 B và nằm ở
`0x72aa`/`0x72c9` — đúng nằm **sau** `.vm_res` (offset 0x726c, size 110 → kết thúc 0x72da)
**[verified]**.

Vậy tài nguyên **không** nằm trong `.vm_res` mà **nằm sau nó trong file**, `.vm_res` chỉ là
**mục lục**. Đây là lý do `build.py` phải chèn rồi patch offset.

## 6. So với Tank City

### 6.1 Bảng đối chiếu

| Tiêu chí | VXP native (8 mẫu) | `Tank City 240x320.vxp` |
|---|---|---|
| Container | **ELF ET_DYN trực tiếp** | **zlib stream #1** + zlib #2 + vùng không nén |
| Magic | `7f 45 4c 46` | `78 da` (zlib level 9) |
| ELF bên trong | chính file là ELF | **không có ELF ở bất kỳ offset nào** |
| Kích thước | 16 KB – 846 KB | 358.250 B (231.244 B code sau giải nén) |
| `.vm_res` | có, bảng tên + offset | **không có**; thay bằng 41 entry `N.dat` |
| `.symtab` | có (không strip) | **không có** symbol table |
| `.interp` | `/usr/lib/ld.so.1` | không có (không phải ELF) |
| Instruction set | Thumb-1 (RDZDX) / ARM (peanut) | **ARM state**, PIC, tự relocate |
| Relocation | `.rel.dyn` + `.rel.plt` của ELF | **vòng lặp relocate inline** (`add r8,pc,#0xc8`) |
| Import | `vm_get_sym_entry` tra theo tên | bảng symbol + chuỗi tên `vm_*` trong blob |
| Tag/digest | `PackDigist` ghi tag area | `VDE10` + 16 B digest ở cuối |
| Runtime phụ thuộc | MRE 2.0/3.0 + `per*.a` | **QVM của GMobi** (nhúng trong blob) |
| Bằng chứng nguồn gốc | source C/C++ trong repo | chuỗi `app.TankMIDlet`, `app.TankCanvas`, `c:\[GMobi]\SharedProjects\qvm\qvm.tank.qv\qvm.tank.qv.c` |

### 6.2 Tank City không cùng mô hình đóng gói

[verified] 3 điểm quyết định:

1. **Không phải ELF** ở bất cứ đâu trong 358.250 B → không thể coi là "VXP native".
2. **Không có `.vm_res`**, không có `.interp`, không có `.symtab` → mọi công cụ ELF vô dụng.
3. Có **vòng lặp relocate tự chế** ngay đầu code: `add r8, pc, #0xc8` → `ldm r8,{r0,r1}` →
   `add r0,r0,r8` → duyệt bảng `(addr,size)` cộng base. Native VXP **không** làm vậy: chúng để
   `ld.so.1` của MRE xử lý `.rel.dyn`.

Kết luận: Tank City dùng **mô hình đóng gói riêng** (nén + bảng `N.dat` + tự relocate), nhiều
khả năng do toolchain của hãng (GMobi/QVM) sinh ra, không phải `ResEditor`/`PackDigist`
**[inferred]**.

### 6.3 QVM/MIDP thực sự là mô hình thực thi khác

[verified trong blob Tank City] `app.TankMIDlet`, `app.TankCanvas`, `app.Hero`, `app.Bullet`,
`app.Enemy`, `app.EnemyPool`, `app.Bonus`, `app.Point` + đường dẫn build `qvm.tank.qv.c`.

[inferred, độ tin cậy cao] Tank City = MIDlet J2ME → dịch sang C bởi QVM → biên dịch ARM.
Hệ quả: **runtime Java nằm trong blob** (không cần Flint), nhưng app vẫn cần **MRE API**.
Native VXP thì ngược lại: **không cần runtime Java**, nhưng cần **loader ELF của MRE**.

Điều này có nghĩa: hai thứ cần xây là **khác nhau**, không thể dùng chung một "VXP loader".

### 6.4 API dùng chung (đo được)

[verified] Giao của tập API trong source từng dự án với 59 tên `vm_*` trích từ blob Tank City:

| Dự án | API trong source | Chung với Tank City |
|---|---|---|
| peanut.vxp | 58 | **31** |
| mtmine64 | 39 | **23** |
| mrecp | 57 | 21 |
| lvglMreDemo | 42 | 18 |
| mre_calendar | 23 | 17 |
| elite_test | 25 | 17 |
| mre_editor | 51 | 15 |
| Chat_gui | 45 | 15 |
| calcp | 18 | 5 |

Ví dụ phần chung của `mre_calendar` (17/23): `vm_ascii_to_ucs2`, `vm_exit_app`,
`vm_font_set_font_style`, `vm_get_time`, `vm_graphic_create_layer`, `vm_graphic_delete_layer`,
`vm_graphic_fill_rect_ex`, `vm_graphic_flush_layer`, `vm_graphic_get_character_height`,
`vm_graphic_get_screen_height`, `vm_graphic_get_screen_width`, `vm_graphic_rect_ex`,
`vm_graphic_setcolor`, `vm_graphic_textout_to_layer`, `vm_main`, `vm_reg_keyboard_callback`,
`vm_reg_sysevt_callback`.

Nghĩa là: **một lớp MRE tối thiểu phục vụ Tank City cũng là lớp tối thiểu phục vụ
mre_calendar/elite_test** — nhưng **không** phục vụ peanut (31 API nhưng khác loại: audio,
canvas, `kbd_set_mode`, `file_commit`).

### 6.5 Phần cần runtime riêng

| Thành phần | Native VXP | Tank City |
|---|---|---|
| Loader ELF + `.rel.dyn`/`.rel.plt` | **cần** | không cần |
| Giải nén zlib + relocate inline | không cần | **cần** |
| Bảng symbol theo tên (`vm_get_sym_entry`) | **cần** | có bảng riêng trong blob |
| `.vm_res` mục lục + `AppLogo.img` | **cần** | không có |
| QVM/MIDP runtime | không cần | **nằm trong blob** (không phải việc của OS) |
| Layer/canvas MRE, font metrics | **cần** | **cần** |
| `vm_file_*`, `vm_find_*` | **cần** | chỉ `open/write/commit` |
| IME (`vm_editor_*`, `vm_input_text*`) | cần nếu muốn mẫu RDZDX chạy | **không dùng** |
| Audio/MIDI | cần cho peanut | có `audio_play_bytes`, `midi_play_by_bytes` |

## 7. Điều không được kết luận từ tài liệu này

- **Không** kết luận app nào "chạy được" trên MasstelOS/TA-1272: chưa có loader, chưa có
  `vm_*`, chưa chạy trên máy.
- **Không** kết luận Tank City "gần chạy" — thiếu cả loader riêng lẫn 59 API.
- **Không** kết luận mọi VXP dùng ARM native: peanut có `e_machine = 0`, Tank City không phải
  ELF. Mỗi mẫu phải kiểm tra riêng.
- Chưa xác minh `.pkd` và tag area bằng công cụ chính thức (không có `ResEditor`/`PackDigist`).
