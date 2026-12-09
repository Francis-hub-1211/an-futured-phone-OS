# MRE SAMPLE APPLICATION ANALYSIS

Phân tích **tĩnh, chỉ đọc** 9 dự án MRE trên GitHub + `Tank City 240x320.vxp`.
Không chạy binary nào, không flash, không chép source vào MasstelOS.

## 1. Phương pháp

- Tải tarball nhánh mặc định của từng repo về `%TEMP%\mcr_src\<repo>` (không nằm trong repo
  MasstelOS), tải artifact `.vxp`/`.axf` về `%TEMP%\mcr\`.
- Đọc source bằng `grep`/Python tại chỗ; đọc binary bằng parser ELF viết tay (section, symbol,
  `.vm_res`, `.interp`, `.comment`, `.ARM.attributes`).
- `D:\Downloads\Tank City 240x320.vxp` chỉ đọc, không sửa (sha256 xác nhận lại sau khi phân tích).

Nhãn độ tin cậy dùng trong tài liệu:

| Nhãn | Nghĩa |
|---|---|
| **[verified]** | Đọc trực tiếp được từ file byte/source, có số liệu kèm theo |
| **[inferred]** | Suy luận từ nhiều dữ kiện verified, có thể sai |
| **[unverified]** | Chưa kiểm chứng, không dùng để ra quyết định |

## 2. Bảng tổng hợp

| Dự án | License | Ngôn ngữ | Entry point | API `vm_*` | Build system | Artifact nhị phân trong repo |
|---|---|---|---|---|---|---|
| mre_editor | **không có** | C | `mre_editor.c:66 vm_main()` | 51 | MSVC `.vcproj` + `BuildApp.bat` (arm-none-eabi-gcc) | `docs/mre_editor.vxp`, `mre_editor.axf` |
| mrecp | **không có** | C++ | `main.cpp:125 vm_main()` | 57 | `.vcproj` + `BuildApp.bat` | `Mrecp.vxp` (= `docs/Mrecp.vxp`), `Mrecp.axf` |
| calcp | **không có** | C | `Calcp.c:13 vm_main()` | 18 | `.vcproj` + `BuildApp.bat` | `docs/Calcp.vxp`, `Calcp.axf` |
| mre_calendar | **không có** | C | `mre_calendar.c:34 vm_main()` | 23 | `.vcproj` + `BuildApp.bat` | `docs/mre_calendar.vxp`, `mre_calendar.axf` |
| elite_test | **không có** | C | `main/main.c:90 vm_main()` | 25 | CMake + presets + `arm-none-eabi` | **không có** (chỉ source) |
| Chat_gui | MIT (RDZDX, 2026) | C++ | `main/main.cpp:50 vm_main()` | 45 | CMake | `docs/chat_gui.vxp` |
| lvglMreDemo | MIT (XimikBoda, 2024) | C/C++ | `main/main.cpp:428 vm_main()` | 42 | CMake | `docs/lvglMreDemo.vxp` |
| peanut.vxp | MIT (gtrxAC, 2023) | C | `src/main.c:251 vm_main()` | 58 | Makefile + `sdk/build.py` | **release**: `peanut.vxp` (2.3.0) |
| mtmine64 | MIT (gtrxAC, 2024) | C | `src/main.c:642 vm_main()` | 39 | Makefile + `sdk/build.py` | **không có** (repo không có Releases) |
| Tank City | — (bên thứ ba) | — | `vm_main` (tên import) | 59 | — (đóng gói) | chính là file `.vxp` |

## 3. mre_editor — https://github.com/RDZDX/mre_editor

**File chính [verified]**

```
mre_editor.c (561 dòng)   mre_editor.h
mre_def.h                 mre_editor.def   -> EXPORTS vm_entry @1
mre_editor.mak / .sln / .vcproj / .ini
BuildApp.bat / Packagedll.bat / custom_prebuild.bat
config/Default/{config.xml, mre_def.h}   res/mre_editor.res.xml
ResID/ResID.h
docs/mre_editor.vxp (26.373 B)   mre_editor.axf (10.346 B)
```

**Entry & lifecycle [verified]**
`mre_editor.c:66 void vm_main(void)` · đăng ký `vm_reg_sysevt_callback(handle_sysevt)` (dòng 69) ·
thoát bằng `vm_exit_app()`.

**Graphics [verified]** chỉ 5 lời gọi, đều mức "khung":
`mre_editor.c:88 vm_graphic_create_layer(0,0,s_width,s_height,-1)` ·
`vm_graphic_delete_layer`, `vm_graphic_get_screen_width/height`, `vm_graphic_set_clip`.
Toàn bộ nội dung chữ do **bộ editor hệ thống** vẽ, không phải app.

**Keypad/IME [verified]** — đây là app "dùng dịch vụ hệ thống" điển hình:
`vm_editor_create`, `vm_editor_activate`, `vm_editor_show`, `vm_editor_set_text`,
`vm_editor_get_text`, `vm_editor_set_update_text_callback`, `vm_editor_set_softkey`,
`vm_editor_set_multiline_text_font`, `vm_editor_font_attribute`, `vm_editor_get_softkey_height`,
`vm_editor_get_cursor_index`, `vm_editor_redraw_ime_screen`, `vm_editor_save`,
`vm_editor_deactivate`, `vm_editor_close`, `vm_editor_message_struct_p`.
Tổng 18 API họ `vm_editor_*` — bộ API này rất lớn nếu muốn hỗ trợ.

**File [verified]** 6 API: `vm_file_open` (`mre_editor.c:379`, `:433`, `:538`), `vm_file_read`
(`:394`), `vm_file_write` (`:461`), `vm_file_close`, `vm_file_is_eof`, `vm_file_rename`.

**Memory [verified]** dùng `vm_malloc`/`vm_realloc`/`vm_free`/`vm_calloc` (27 lời gọi, ví dụ
`mre_editor.c:329`, `:336`, `:132`). **Không** dùng `malloc` libc trực tiếp.

**Build [verified]** `BuildApp.bat` gọi nguyên chuỗi:
`arm-none-eabi-gcc -mcpu=arm7tdmi-s -mthumb -fpic -pie -O2 …` → link với
`MRE_SDK/lib/MRE30/armgcc/scat.ld` + các `per*.a` → `.axf` → `ResEditor\CmdShell.exe pack
-resolution 240x320 -e AXF …` → `.pkd` → `PackDigist.exe` chèn **tag area**.

## 4. mrecp — https://github.com/RDZDX/mrecp

**File [verified]** `main.cpp` (1.359 dòng), `Console.cpp` (755), `T2Input.cpp` (835),
`Console_io.cpp` (71), `Console.h` (104), `T2Input.h` (68), `main.h` (23), `Profont6x11.h`, `mre_def.h`,
`Mrecp.def`, `res/Mrecp.res.xml`, `res/ProFont6x11.gif`, `Mrecp.vxp` = `docs/Mrecp.vxp` (giống
byte-for-byte, cùng sha256), `Mrecp.axf`.

**Entry [verified]** `main.cpp:125 void vm_main(void){` · `:133 vm_reg_sysevt_callback` ·
`:134 vm_reg_keyboard_callback(handle_keyevt)` · `:135` pen callback bị **comment out**.

**Graphics [verified]** `main.cpp:836-837 vm_graphic_create_layer(0,0,scr_w,scr_h,-1)` ×2
(layer 0 thường + layer 1 có `tr_color`) · `:841 vm_graphic_get_layer_buffer` ·
`:166 vm_graphic_flush_layer(layer_hdls, 2)` (flush 2 layer) · dùng `vm_graphic_fill_rect`,
`vm_graphic_fill_polygon`, `vm_graphic_line`, `vm_graphic_point`, `vm_graphic_setcolor`,
`vm_graphic_color`.

**Timer [verified]** `main.cpp:862 vm_create_timer_ex(3000, timer1)`; các
`vm_create_timer`/`vm_delete_timer` khác đã bị comment → **app dùng timer nhưng phần lớn tắt**.

**File [verified]** 14 API, nặng nhất trong nhóm: `vm_file_open` (`:228` MODE_CREATE_ALWAYS_WRITE,
`:239` MODE_APPEND, `:259`), `vm_file_write` (`:229`, `:240`), `vm_file_read`, `vm_file_close`,
`vm_file_copy`, `vm_file_delete`, `vm_file_mkdir`, `vm_file_rmdir`, `vm_file_rename`,
`vm_file_get_attributes`, `vm_file_is_eof`, `vm_find_first_ext`/`vm_find_next_ext`/`vm_find_close_ext`.

**Memory [verified]** `main.cpp:84 vm_malloc`, `:87 vm_free` (bọc trong hàm riêng), 3 API.

**Nhận xét** đây là app C++ duy nhất trong nhóm RDZDX (Console + T2Input = T9/terminal).
`Console.cpp` dựng giao diện text, `T2Input.cpp` xử lý nhập.

## 5. calcp — https://github.com/RDZDX/calcp

**File [verified]** `Calcp.c` (376 dòng), `Calcp.h`, `Calcp.def`, `optioncfg.xml`,
`res/Calcp.res.xml`, `docs/Calcp.vxp` (31.115 B), `Calcp.axf` (11.681 B).

**Entry [verified]** `Calcp.c:13 void vm_main(void)`.

**Keypad/IME [verified]** `:37 vm_input_text3((VMWSTR)vvv, 100, 0, f)` · `:68 vm_input_text3(…, 2000, 4, f1)`
· `:119 vm_input_text3(NULL, 2000, 4, f1)` + `vm_input_set_editor_title`. Tức toàn bộ nhập liệu
giao cho bộ nhập chuỗi hệ thống — **app không tự vẽ ô nhập**.

**File [verified]** `Calcp.c:42 vm_file_open(file_pathw, MODE_APPEND, FALSE)` ·
`:44 MODE_CREATE_ALWAYS_WRITE` · `:46-48 vm_file_write` ghi `"1+2"`, `"="`, kết quả (lịch sử).

**Graphics [verified]** **không có** — 0 lời gọi `vm_graphic_*`. App dựa hoàn toàn vào
`vm_input_text3` và hộp thoại hệ thống.

**Memory [verified]** không cấp phát động (`vm_calloc`/`vm_malloc`: 0).

**Giá trị test** thấp nhất về đồ hoạ, cao nhất về hộp thoại nhập chuỗi + ghi file.

## 6. mre_calendar — https://github.com/RDZDX/mre_calendar

**File [verified]** `mre_calendar.c` (206 dòng), `.h`, `.def`, `res/mre_calendar.res.xml`,
`docs/mre_calendar.vxp` (16.149 B), `mre_calendar.axf` (12.596 B).

**Entry [verified]** `mre_calendar.c:34 void vm_main(void)` · `:37 vm_reg_sysevt_callback` ·
`:38 vm_reg_keyboard_callback(handle_keyevt)`.

**Graphics [verified]** `:51 vm_graphic_create_layer(0,0,layer_width,layer_height,-1)` ·
`:145`, `:205 vm_graphic_flush_layer(layer_hdl, 1)` · `vm_graphic_fill_rect_ex`,
`vm_graphic_rect_ex`, `vm_graphic_textout_to_layer`, `vm_graphic_setcolor`,
`vm_graphic_get_character_height` → **app tự vẽ toàn bộ bằng lệnh đồ hoạ**.

**Date/time [verified]** `vm_get_time`, `vm_sprintf` ghép chuỗi ngày; `vm_font_set_font_size`,
`vm_font_set_font_style`; `vm_switch_power_saving_mode` (tiết kiệm pin).

**Nhận xét** đây là mẫu **nhỏ nhất và sạch nhất** cho "vẽ + chữ + bàn phím + thời gian":
206 dòng, 23 API, không cấp phát động.

## 7. elite_test — https://github.com/RDZDX/elite_test

**File [verified]** 22 file `.c`: `main/main.c` (1.102 dòng) + 19 module
(`dashcenter/dashleft/dashright/flight/generation/intmath/linear/market/platform/ship/ship_data/
stardust/stationsoi/trig/upgrades/xorgfx/input/font_data/global_palette`), `common/gccmain.c`
(52 dòng), `common/{dll.def,scat.ld}`, `mreapi/null.cpp`, `resources/CMakeLists.txt`,
`cmake/{AddExecVxp,AddExecVsm,AddMreExec,AddPackVxp,AddPackVsm,MreUtils}.cmake`,
`cmake/toolchain-arm-none-eabi.cmake`, `CMakeLists.txt`, `CMakePresets.json`.
**Không có** `.vxp`/`.axf` trong repo (build tại chỗ).

**Entry [verified]** `main/main.c:90 void vm_main(void)` · `:97 vm_reg_sysevt_callback` ·
`:98 vm_reg_keyboard_callback` · `:99 timer_id = vm_create_timer(FRAME_TIME, game_tick)` ·
`:100 srand(vm_get_tick_count())`.

**Graphics [verified]** `:116 vm_graphic_create_layer(0,0,LOGICAL_W,LOGICAL_H,-1)` ·
`:117 vm_graphic_get_layer_buffer` · `vm_graphic_flush_layer`, `vm_graphic_delete_layer`,
`vm_graphic_rotate`, `vm_graphic_set_clip`. Có **dữ liệu đồ hoạ nhúng**: `font_data.c`,
`ship_data.c`, `global_palette.c` → app tự vẽ sprite, không load ảnh.

**Timer [verified]** 5 chỗ: `:99`, `:120` tạo lại khi `timer_id < 0`, `:127`, `:1094`
`vm_delete_timer` → **vòng lặp game theo timer**, không `while(1)`.

**Build [verified]** `cmake/AddMreExec.cmake`: nếu `CMAKE_SYSTEM_NAME STREQUAL Generic` →
`add_executable(... common/gccmain.c)` + `-T common/scat.ld` + suffix `.axf`; nếu `WIN32` →
build DLL cho giả lập MoDis. `CMakePresets.json`: preset `arm-release` (toolchain
`cmake/toolchain-arm-none-eabi.cmake`, `MinGW Makefiles`) và `arm-debug`.

## 8. Chat_gui — https://github.com/RDZDX/Chat_gui

**File [verified]** `main/main.cpp` (427 dòng), `common/gccmain.c` (52), `common/dll.def`,
`mreapi/null.cpp`, `resources/CMakeLists.txt`, `run/` (chạy trên MoDis),
`cmake/Add*Vxp.cmake`, `docs/chat_gui.vxp` (42.943 B), `LICENSE` MIT.

**Entry [verified]** `main/main.cpp:50 void vm_main(void)` · `:54 vm_reg_sysevt_callback` ·
graphics `:88 vm_graphic_create_layer(0,0,s_width,s_height,-1)`.

**Keypad/IME [verified]** 18 API `vm_editor_*` (create/activate/show/set_text/get_text/
insert_string/set_pos/set_size/set_bg_border_style/set_softkey/set_multiline_text_font/
get_softkey_height/redraw_ime_screen/deactivate/close/font_attribute/message_struct_p).

**File [verified]** `:360 vm_file_open(outfile_path, MODE_CREATE_ALWAYS_WRITE, FALSE)` ·
`:409 vm_file_write` → lưu hội thoại ra file text.

**Memory [verified]** `:166-167 vm_malloc`, `:365 vm_calloc`, `:266/:272 vm_free`.

**Giá trị** mẫu **CMake + C++** hiện đại, dùng chung bộ `mreapi/` stub với elite_test/lvglMreDemo.

## 9. lvglMreDemo — https://github.com/RDZDX/lvglMreDemo

**File [verified]** 10 `.c/.cpp`: `main/main.cpp` (579 dòng), `lv_port_mre/lv_port_disp_mre.c`
(120), `lv_port_fs_mre.c`, `lv_port_indev_mre.c` (225), `common/{c_fix.c,cpp_fix.cpp,gccmain.c}`,
`core/{gccmain.c,null.cpp}`, `mreapi/null.cpp`, `include/lv_conf.h`, `empty.bin`,
`docs/lvglMreDemo.vxp` (846.266 B), `LICENSE` MIT (XimikBoda 2024), `.gitmodules` (LVGL là
submodule — **không** có trong tarball, không kiểm tra được source LVGL).

**Entry [verified]** `main/main.cpp:428 void vm_main(void)` · `:484 vm_reg_sysevt_callback` ·
`:485 vm_create_timer(1, tim)` (tick 1 ms cho LVGL) · `:434 lv_tick_set_cb((lv_tick_get_cb_t)vm_get_tick_count)`.

**Display port [verified]** `lv_port_disp_mre.c:76-77 vm_graphic_create_layer` +
`vm_graphic_get_layer_buffer` · `:117 vm_graphic_flush_layer_non_block(layer_hdls, 1)`
→ đây là app duy nhất dùng **flush bất đồng bộ** (`_non_block`).

**Input [verified]** `lv_port_indev_mre.c:104 vm_reg_pen_callback(touchpad_event_handler)` ·
`:149 vm_reg_keyboard_callback(keyboard_event)` → **cảm ứng + phím**.

**File [verified]** `lv_port_fs_mre.c` + `main.cpp:120 vm_file_open(wpath, MODE_READ, 1)`;
API: `vm_file_seek`, `vm_file_tell`, `vm_find_first_ext`, `vm_find_next_ext`, `vm_find_close_ext`.

## 10. peanut.vxp — https://github.com/gtrxAC/peanut.vxp

**File [verified]** 207 file; source app: `src/{main.c,emu.c,audio.c,audio_bitstream.c,
audio_midi.c,menu.c,keymapper.c,config.c,util.c,minigb_apu.c,peanut_gb.h,stb_ds.h,gccmain.c,
c_fix.c,cpp_fix.cpp}`; SDK nhúng: `sdk/include/**` (hơn 100 header `gs_*.h`,
`srv_*_interface*.h`), `sdk/lib/*.a` (`peraudio.a`, `perfile.a`, `percommon.a`, …),
`sdk/scat.ld`, `sdk/build.py`, `sdk/resource.bin`; `Makefile`, `manifest.json`, `LICENSE` MIT.

**Entry [verified]** `src/gccmain.c:78 vm_main();` (hàm `_start` của SDK gọi app) ·
`src/main.c:251 void vm_main(void)` · `:266 vm_reg_sysevt_callback(handle_sysevt)` ·
`:267 vm_reg_keyboard_callback(handle_keyevt)` · `:268 vm_reg_pen_callback(handle_penevt)` ·
`:269 vm_create_timer(33, draw_frame)` (~30 fps) · `:270 vm_kbd_set_mode(VM_KEYPAD_2KEY_NUMBER)` ·
`:292 vm_graphic_create_layer(0,0,screen_width,screen_height,VM_NO_TRANS_COLOR)` ·
`:164 vm_graphic_create_layer_cf(...)` (canvas định dạng màu tuỳ biến).

**Emulator core [verified]** `src/emu.c:281 vm_graphic_flush_layer(layer_hdl, 2)` ·
`:285 vm_get_tick_count()`; `src/keymapper.c:39 vm_graphic_flush_layer(layer_hdl, 1)`.

**Memory model [verified]** `src/gccmain.c:19-33` định nghĩa `malloc/calloc/realloc/free`
của libc **trỏ vào** `vm_malloc/vm_calloc/vm_realloc/vm_free` → app C thuần dùng allocator MRE.

**Import resolution [verified]** `src/gccmain.c:11-12` `typedef VMINT(*vm_get_sym_entry_t)(char*);`
`vm_get_sym_entry_t vm_get_sym_entry;` · `:67 vm_get_sym_entry = (vm_get_sym_entry_t)entry;`
→ tất cả `vm_*` được resolve **động theo tên** lúc khởi động, không link cứng.

**manifest [verified]** `manifest.json`: `name PeanutVXP`, `vendor gtrxAC`,
`required_ram 2500`, `imsi "1234567890"`, `run_in_background 0`, `version 230`.

**Binary [verified]** release 2.3.0: `peanut.vxp` 117.964 B ·
`peanut_2500k.vxp` 121.896 B (bản RAM 2500 KB).

## 11. mtmine64 — https://github.com/gtrxAC/mtmine64

**File [verified]** 216 file: `src/{main.c (707 dòng),gccmain.c,c_fix.c,cpp_fix.cpp}`,
`sdk/**` giống peanut, `assets/*.png` (24 ảnh), `Makefile`, `LICENSE` MIT.
**Không có `.vxp`** và repo **không có Releases** (trang Releases trả "There aren't any releases here").

**Entry [verified]** `src/main.c:642 void vm_main(void)` · `:697 vm_reg_sysevt_callback` ·
`:698 vm_reg_keyboard_callback(handle_keyevt)` · `:699` pen **comment out** ·
`:702 vm_kbd_set_mode` comment out · `:700 vm_create_timer_ex(20000, save_world)` (autosave 20 s).

**Graphics [verified]** `:560 vm_graphic_create_layer(0,0,screen_width,screen_height,VM_NO_TRANS_COLOR)`
· `:562 vm_graphic_get_layer_buffer` · `:402`, `:571 vm_graphic_flush_layer(&layer_hdl, 1)` ·
`vm_graphic_fill_rect_ex`, `vm_graphic_set_font`, `vm_graphic_textout_to_layer`.

**File/world save [verified]** `:93 vm_file_read(world_file, blockCache, 16*sizeof(Block), &unused)`
· `:106 vm_file_write(world_file, …)` · `:367 vm_file_commit(world_file)` ·
`:371-372` ghi + commit file người chơi · `vm_file_mkdir`, `vm_file_seek`, `vm_file_get_attributes`.

**Khác peanut** [verified]: dùng `vm_get_curr_utc`, `vm_sscanf`, `vm_vsprintf`, `vm_font_set_font_size`;
không phát âm thanh (0 API audio) → **nhẹ hơn peanut**.

## 12. Nhị phân: số liệu đo được

### 12.1 Bảng hash

| File | Byte | SHA-256 |
|---|---|---|
| `RDZDX/mre_editor/docs/mre_editor.vxp` | 26.373 | `ead9a78e00392c2d0bba57e90159ec5a328fb7932b725e59a6a6bfaa717dcbe7` |
| `RDZDX/mre_editor/mre_editor.axf` | 10.346 | `022c8ade702366adeb79c1a8b428c724e86373ac07e2d837b27ebbc760ac9937` |
| `RDZDX/mrecp/Mrecp.vxp` `= docs/Mrecp.vxp` | 232.915 | `086e8afc72696eaa182e8373bd6fffae5decdcbe24fe1a7d941b5a48eb6c1f80` |
| `RDZDX/mrecp/Mrecp.axf` | 76.964 | `4ec54176baeb19f8792e209a1397214b76fb31cb50a4e8bdecfe72d8da1aceff` |
| `RDZDX/calcp/docs/Calcp.vxp` | 31.115 | `4f075ce5c2dff643c28934990c41efeee337db0117b91830c3120bcb108c9383` |
| `RDZDX/calcp/Calcp.axf` | 11.681 | `29bd96011183086988cf55f438bf6ed71bb4b2621941f6ba046a612bb2ddc8de` |
| `RDZDX/mre_calendar/docs/mre_calendar.vxp` | 16.149 | `4cd9f208c8d903d686ff9ca36880b047a31f1b0f2fd7d75adb017ec730b3376f` |
| `RDZDX/mre_calendar/mre_calendar.axf` | 12.596 | `640f16e0faa0af15f6d601db365e0d120563f3e3c2a5de5616631d6c6feb5f34` |
| `RDZDX/Chat_gui/docs/chat_gui.vxp` | 42.943 | `0ff6a1210b39001c2713fb975f670b64b34239ea80c9fcd943aacf3ceaa083aa` |
| `RDZDX/lvglMreDemo/docs/lvglMreDemo.vxp` | 846.266 | `29bfba247327322c71773b95c596ceae824c712a17cc1459e5f9745eeda2c8e3` |
| `gtrxAC/peanut.vxp` release 2.3.0 `peanut.vxp` | 117.964 | `d42a5611422d10bf2a454f0c43bb7da86b3ea48caa9c4ea3b22c6d97d9461e6f` |
| `gtrxAC/peanut.vxp` release 2.3.0 `peanut_2500k.vxp` | 121.896 | `401473d6491ffa98e2b838b123706e0dcde59d51a4e8589bfd8b5d115e8a1149` |
| `D:\Downloads\Tank City 240x320.vxp` | 358.250 | `d0f3f6cc9338e0a3a9627fa0873d103121b5277eedef6cee4dd1039bb0c5ac2b` |

### 12.2 Cấu trúc ELF của VXP native [verified]

Tất cả 8 VXP native đều là **ELF32 little-endian, `e_type = 3` (ET_DYN / PIE), `e_machine` = 40
(EM_ARM)** — trừ hai bản peanut có **`e_machine = 0`** (xem §12.4).

Section chuẩn của MRE VXP (ví dụ `chat_gui.vxp`, 33 section):

```
.hash .dynsym .dynstr .rel.dyn .rel.plt .init .plt .text .fini .rodata
.interp .init_array .fini_array .dynamic .got .data .bss .comment
.ARM.attributes .debug_line .debug_line_str .debug_info .debug_abbrev .debug_aranges
.debug_str .debug_loclists .debug_frame .debug_rnglists .symtab .strtab .shstrtab
.vm_res
```

- `.interp` = **`/usr/lib/ld.so.1`** [verified, cả 8 file] — nghĩa là app khai báo dynamic
  loader của MRE; không phải loader của Linux.
- `.comment` chứa nhiều GCC: `GCC: (15:12.2.rel1-1) 12.2.1 20221205` (app) + nhiều
  `GCC: (Sourcery G++ Lite 2010q1-188) 4.4.1` (thư viện stub `per*.a` của SDK).
- `.ARM.attributes`: nhóm `aeabi`, `Tag_CPU_arch` = **`5TE`** (41 B, các bản mới) hoặc
  **`ARM7TDMI`** (48 B, các bản cũ mre_editor/mre_calendar/Calcp).
- `.debug_*` **còn nguyên** trong VXP → bản phát hành **không strip debug**.

### 12.3 Kích thước phần code

| VXP | entry | state | `.text` | `.bss` | `.vm_res` | `vm_*` unique |
|---|---|---|---|---|---|---|
| chat_gui.vxp | 0xbdd | Thumb | 6.092 | 732 | 84 | 39 |
| Calcp.vxp | 0x3ed | Thumb | 7.488 | 3.140 | 110 | 19 |
| lvglMreDemo.vxp | 0x284d | Thumb | 326.520 | 66.540 | 84 | 29 |
| mre_calendar.vxp | 0x40d | Thumb | 3.560 | 128 | 2.200 | 20 |
| mre_editor.vxp | 0x3d5 | Thumb | 7.896 | 864 | 2.200 | 49 |
| Mrecp.vxp | 0x1885 | Thumb | 57.672 | 8.496 | 1.911 | 51 |
| peanut.vxp (2.3.0) | 0x1acc | **ARM** | 45.560 | 604 | 2.132 | 49 |
| peanut_2500k.vxp | 0x1c50 | **ARM** | 49.064 | 604 | 2.132 | 49 |

Bằng chứng state [verified]: entry lẻ (`0x3d5`, `0x1885`, …) → nhảy vào **Thumb**; word đầu
`0c0016b5` = `push {r2,r4,r5,lr}`. peanut entry chẵn (`0x1acc`) và word đầu `e92d4070` =
`stmdb sp!, {r4,r5,r6,lr}` → **ARM state**. Vậy VXP tồn tại ở **cả hai** instruction set.

### 12.4 peanut: `e_machine = 0`

[verified] `peanut.vxp` và `peanut_2500k.vxp` có `e_machine = 0x0000` trong khi code vẫn là ARM
(`e_flags = 0x5000200`, entry ARM state, `.text` ARMv5TE). Nguyên nhân khả dĩ: `sdk/build.py`
ghi lại header bằng tay (nó `insert_int32` vào ELF) và không set `e_machine` [inferred].
Hệ quả thực tế: **không được dùng `e_machine` làm điều kiện duy nhất** để quyết định "file này
chạy được trên ARM" hay không.

### 12.5 `.vm_res` — nơi chứa tài nguyên

[verified] `.vm_res` mở đầu bằng **bảng tên → (offset, size)** dạng ASCII + 2 `u32`:

```
mre_editor.vxp (2.200 B)
  AppLogo.img   off=0x005768  size=2016
  mre-2.0       off=0x005f48  size=32
Mrecp.vxp (1.911 B)
  Applogo.img   off=0x037fc1  size=31
  demo.txt      off=0x037fe0  size=9
  ProFont6x11.gif off=0x037fe9 size=1777
  mre-2.0       off=0x0386da  size=8
Calcp.vxp (110 B)
  Applogo.img   off=0x0072aa  size=31
  demo.txt      off=0x0072c9  size=9
  mre-2.0       off=0x0072d2  size=8
```

- `AppLogo.img` 2016 B ở các bản cũ: chứa **PNG 45×45** (thấy `89 50 4E 47` ngay sau header
  bảng) — icon ứng dụng.
- `mre-2.0` là **chuỗi phiên bản SDK mục tiêu** (MRE 2.0), không phải tài nguyên.
- Offset trong bảng là **offset tuyệt đối trong file VXP** (0x5768 < 26.373) [verified bằng
  so sánh với kích thước file], nên `build.py` phải **patch lại** sau khi chèn resource — đúng
  như nó làm (`insert_int32`, tham chiếu `XimikBoda/TinyMRESDK/PackApp/main.cpp`).

Tài nguyên thật của app nằm rải trong `.vm_res` (Mrecp: font GIF 1777 B) hoặc trong
`res/*.res.xml` lúc build. **Không** có `.vm_res` kiểu "một file .res duy nhất" như mô tả cũ.

## 13. Danh sách API theo nhóm (dùng cho thiết kế runtime)

| Nhóm | App dùng nhiều nhất | API |
|---|---|---|
| Lifecycle | tất cả | `vm_main`, `vm_reg_sysevt_callback`, `vm_exit_app`, `vm_switch_power_saving_mode` |
| Layer đồ hoạ | mrecp, lvglMreDemo, elite_test, peanut | `vm_graphic_create_layer`, `_delete_layer`, `_get_layer_buffer`, `_flush_layer`, `_flush_layer_non_block`, `_active_layer`, `_flatten_layer_ex`, `_set_clip`, `_create_layer_cf`, `_create_canvas_cf`, `_get_canvas_buffer`, `_release_canvas` |
| Vẽ | mre_calendar, mrecp, mtmine64 | `_fill_rect(_ex)`, `_rect_ex`, `_line`, `_point`, `_fill_polygon`, `_textout_to_layer`, `_setcolor`, `_graphic_color`, `_set_font`, `_get_character_height`, `_get_string_width`, `_rotate` |
| Keypad | mrecp, peanut, lvglMreDemo | `vm_reg_keyboard_callback`, `vm_reg_pen_callback`, `vm_kbd_set_mode` |
| Nhập chuỗi/IME | mre_editor, Chat_gui, calcp | 18 hàm `vm_editor_*` + `vm_input_text3`, `vm_input_set_editor_title` |
| Timer | elite_test, peanut, lvglMreDemo | `vm_create_timer`, `vm_create_timer_ex`, `vm_delete_timer(_ex)`, `vm_get_tick_count` |
| File | mrecp, mtmine64, lvglMreDemo | `vm_file_open/read/write/close/commit/seek/tell/mkdir/get_attributes/(is_)eof/rename/copy/delete/rmdir/getfilesize`, `vm_find_first_ext/next_ext/close_ext` |
| Memory | tất cả bản C++ | `vm_malloc`, `vm_calloc`, `vm_realloc`, `vm_free` |
| String | calcp, mtmine64 | `vm_ascii_to_ucs2`, `vm_ucs2_to_ascii`, `vm_wstrlen/cpy/cat/ncpy`, `vm_sprintf`, `vm_vsprintf`, `vm_sscanf` |
| Audio | peanut | `vm_audio_stop`, `vm_audio_suspend_bg_play`, `vm_midi_play(_by_bytes)`, `vm_midi_stop(_all)` |
| Symbol | SDK | `vm_get_sym_entry`, type `vm_get_sym_entry_t` |

## 14. Độ tin cậy & giới hạn

- Toàn bộ số liệu file/hash/entry/section/symbol: **[verified]** — đo trực tiếp.
- "App nào chạy được trên máy X": **[unverified]** — phân tích tĩnh không chứng minh được.
- `e_machine = 0` của peanut: hiện tượng **[verified]**, nguyên nhân **[inferred]**.
- Ánh xạ `.vm_res` offset → resource cụ thể trong app: **[verified]** cho bảng, chưa giải mã
  toàn bộ nội dung từng entry.
- Chưa giải mã `.pkd` (file trung gian của ResEditor) vì không có trong repo nào.
- Không đọc được source LVGL (submodule `.gitmodules` không nằm trong tarball).
