# MCR INITIAL TEST SUITE

Đề xuất bộ test khởi đầu cho hướng "MCR" (MRE Compatible Runtime) trên MasstelOS, kèm **kiểm
toán license**. Tài liệu này **không** triển khai gì, chỉ chọn mẫu và lý do.

Bối cảnh: hiện MasstelOS **không có** loader ELF, **không có** API `vm_*`, **không có**
filesystem, **không có** heap. Vì vậy "chạy app MRE" là một dự án mới, không phải một feature.

## 1. Nguyên tắc chọn mẫu

1. **Nhỏ trước, lớn sau**: mẫu nhỏ cho biết lỗi nằm ở đâu; mẫu lớn chỉ dùng khi mẫu nhỏ đã qua.
2. **Mỗi mẫu kiểm đúng một nhóm API** để quy lỗi nhanh.
3. **Ưu tiên mẫu có source đọc được** (đối chiếu được hành vi mong đợi), trừ Tank City là
   mẫu "hộp đen" có chủ đích.
4. **Không mẫu nào được coi là "đã hỗ trợ"** chỉ vì nó load được — phải thấy nó vẽ/ghi đúng.

## 2. Sáu bài test

### T1 — `mre_editor` (file operations)

| | |
|---|---|
| Nguồn | `RDZDX/mre_editor`, `docs/mre_editor.vxp` 26.373 B, sha256 `ead9a78e…dcbe7` |
| Vì sao | App **nhỏ nhất có I/O file thật** (6 API `vm_file_*`), `.text` chỉ 7.896 B, `.bss` 864 B, không cần audio, không cần timer. Đường đi: `vm_main` → tạo layer → nhận phím → `vm_file_open/read/write/close/rename`. |
| Kiểm gì | (a) loader + `vm_get_sym_entry` resolve đúng 49 tên; (b) `vm_file_open` với `MODE_READ` / `MODE_CREATE_ALWAYS_WRITE`; (c) `vm_file_is_eof`; (d) `vm_file_rename`; (e) `vm_malloc/realloc/free` không rò. |
| Không kiểm | đồ hoạ phức tạp (app chỉ tạo 1 layer), IME đầy đủ (18 hàm `vm_editor_*` — quá lớn cho test đầu). |
| Dấu hiệu đạt | app mở được, đọc/ghi/đổi tên một file text, không crash khi thoát. |
| Rủi ro | 18 hàm `vm_editor_*` phải có stub **không crash** dù chưa hoạt động. |

**Vì sao chọn làm bài đầu**: nó buộc phải có loader + symbol resolution + FS; nếu bài này
không qua thì mọi bài khác vô nghĩa.

### T2 — `mrecp` (text + keypad)

| | |
|---|---|
| Nguồn | `RDZDX/mrecp`, `Mrecp.vxp` 232.915 B, sha256 `086e8afc…c1f80` |
| Vì sao | App C++ duy nhất; **layer kép** (2 layer, một có `tr_color`), flush 2 layer, timer `vm_create_timer_ex`, và 14 API file (mkdir/rmdir/copy/find) — bài "nặng" cho FS. |
| Kiểm gì | (a) hai layer + `vm_graphic_get_layer_buffer` (app ghi pixel trực tiếp); (b) `vm_reg_keyboard_callback` + mã phím; (c) `vm_create_timer_ex(3000, …)`; (d) `vm_find_first_ext/next_ext/close_ext`; (e) C++ runtime (`-lstdc++`) — nếu thiếu sẽ fail ngay. |
| Dấu hiệu đạt | gõ được ký tự hiện lên màn hình, timer chạy, tạo/xoá được thư mục. |
| Rủi ro | C++ static init (`__libc_init_array`) và `-fno-threadsafe-statics`; nếu loader không gọi `init_array` thì app chết sớm. |

### T3 — `calcp` (UI + input tối giản)

| | |
|---|---|
| Nguồn | `RDZDX/calcp`, `docs/Calcp.vxp` 31.115 B, sha256 `4f075ce5…c9383` |
| Vì sao | **Không có một lời gọi `vm_graphic_*` nào** — chỉ `vm_input_text3` + `vm_file_*`. Đây là phép thử sạch nhất cho **hộp thoại nhập chuỗi hệ thống** và ghi lịch sử ra file, tách khỏi đồ hoạ. |
| Kiểm gì | `vm_input_text3` (3 chỗ: `Calcp.c:37`, `:68`, `:119`), `vm_input_set_editor_title`, `vm_file_open(MODE_APPEND)` + `MODE_CREATE_ALWAYS_WRITE`, `vm_wstr*`. |
| Dấu hiệu đạt | bấm phím số → hộp nhập hiện → nhập xong kết quả được ghi nối vào file. |
| Rủi ro | API `vm_input_text3` là **hộp thoại modal** — cần vòng lặp sự kiện lồng nhau; nếu làm sai, app treo. |

### T4 — `mre_calendar` (graphics + date)

| | |
|---|---|
| Nguồn | `RDZDX/mre_calendar`, `docs/mre_calendar.vxp` 16.149 B, sha256 `4cd9f208…376f` |
| Vì sao | Mẫu **sạch nhất cho đồ hoạ do app tự vẽ**: 206 dòng, `.text` 3.560 B, `fill_rect_ex`/`rect_ex`/`textout_to_layer`/`setcolor`/`get_character_height` + `vm_get_time`. Đây là "hello world" đúng nghĩa của MRE. |
| Kiểm gì | (a) `vm_graphic_create_layer(0,0,w,h,-1)`; (b) `vm_graphic_textout_to_layer` với font hệ thống; (c) `vm_get_character_height` (font metrics); (d) `vm_get_time` (đồng hồ hệ thống); (e) `vm_font_set_font_size/style`; (f) `vm_switch_power_saving_mode`. |
| Dấu hiệu đạt | lịch tháng hiện đúng, đổi tháng bằng phím, không rác pixel. |
| Rủi ro | Đây là app **kiểm tra font** — nếu font metrics sai, chữ lệch nhưng app vẫn "chạy"; phải so bằng mắt, không chỉ log. |

**Vì sao T4 sau T1–T3**: T1 cho loader/FS, T2 cho C++/layer kép, T3 cho modal input; T4 mới
tập trung vào chất lượng vẽ — nếu làm sớm sẽ nhầm lỗi đồ hoạ với lỗi loader.

### T5 — `elite_test` (graphics phức tạp)

| | |
|---|---|
| Nguồn | `RDZDX/elite_test` — **không có VXP sẵn**, phải build (cần `arm-none-eabi-gcc` + `common/scat.ld`, không cần SDK nhị phân vì `mreapi/` sinh stub) |
| Vì sao | 22 module, game loop bằng `vm_create_timer(FRAME_TIME, game_tick)`, vẽ sprite từ dữ liệu nhúng (`ship_data.c`, `font_data.c`), `vm_graphic_rotate`, double buffer qua `get_layer_buffer`. Đây là bài **hiệu năng + độ chính xác flush**. |
| Kiểm gì | (a) timer lặp đều; (b) ghi trực tiếp layer buffer rồi `vm_graphic_flush_layer`; (c) `vm_graphic_rotate`; (d) tạo/delete timer khi màn hình đổi; (e) `vm_malloc` trong vòng lặp (không rò). |
| Dấu hiệu đạt | khung hình ổn định, không xé hình, không tăng RAM theo thời gian. |
| Rủi ro | **Chưa build được** trong môi trường này (chưa cài toolchain, chưa duyệt). Nếu build ra VXP khác bản gốc thì test không còn đối chứng. |

### T6 — Tank City (QVM/MIDP — điều tra, không phải test "chạy")

| | |
|---|---|
| Nguồn | `D:\Downloads\Tank City 240x320.vxp`, 358.250 B, sha256 `d0f3f6cc…ac2b` |
| Vì sao | Đại diện **mô hình khác**: không ELF, nén zlib, tự relocate, runtime QVM nhúng, 59 API. Nếu bỏ qua, thiết kế runtime sẽ giả định sai rằng "VXP = ELF". |
| Phạm vi | **Chỉ điều tra tĩnh + thí nghiệm loader trên PC**: giải nén, dựng bảng relocate, chạy tới `vm_main` với 59 stub ghi log. **Không** đưa vào danh sách "app chạy được" cho tới khi có kết quả. |
| Kiểm gì | (a) bảng relocate giải mã được; (b) 59 tên resolve đúng thứ tự; (c) thứ tự gọi API thực tế (log) để biết API nào thật sự cần cho gameplay. |
| Dấu hiệu đạt | chạm `vm_main` và gọi được ≥ 5 API đầu tiên mà không crash trên PC. |
| Rủi ro | Cao nhất. Code ARM-state ARMv5 PIC + relocation tự chế + không có symbol → dễ tốn nhiều ngày mà không ra hình. **Không** nên là mục tiêu Phase 2. |

**Vì sao Tank City đứng cuối**: nó không kiểm tra runtime MRE, nó kiểm tra **một mô hình thứ
hai**. Trộn hai mô hình vào một sprint là cách chắc chắn nhất để không xác định được lỗi thuộc
về đâu.

## 3. Thứ tự & phạm vi

| Bước | Mẫu | Cần trước | Cho biết |
|---|---|---|---|
| 0 | — | loader ELF32 + `init_array` + `vm_get_sym_entry` | nền tảng |
| 1 | T1 mre_editor | bước 0 + FS + allocator | loader/FS/alloc đúng |
| 2 | T3 calcp | T1 | modal input hoạt động |
| 3 | T4 mre_calendar | T1 | vẽ + font + thời gian đúng |
| 4 | T2 mrecp | T1, T3 | C++ runtime, layer kép, timer, find API |
| 5 | T5 elite_test | T4 | hiệu năng, flush, rotate |
| 6 | T6 Tank City | tất cả trên | mô hình thứ hai (tách nhánh) |

Lý do đặt T3 trước T4: `calcp` không có đồ hoạ nên nếu `calcp` fail thì lỗi **chắc chắn** ở
input/FS, không phải ở renderer — giúp khoanh vùng.

## 4. License audit

### 4.1 Repo

| Repo | File license | Kết luận |
|---|---|---|
| `RDZDX/mre_editor` | **không có** | Mặc định **all rights reserved**. Không được copy. |
| `RDZDX/mrecp` | **không có** | như trên |
| `RDZDX/calcp` | **không có** | như trên |
| `RDZDX/mre_calendar` | **không có** | như trên |
| `RDZDX/elite_test` | **không có** | như trên |
| `RDZDX/Chat_gui` | `LICENSE` — "MIT License, Copyright (c) 2026 RDZDX" | MIT |
| `RDZDX/lvglMreDemo` | `LICENSE` — "MIT License, Copyright (c) 2024 XimikBoda" | MIT (chỉ phần code của repo) |
| `gtrxAC/peanut.vxp` | `LICENSE` — "MIT License, Copyright (c) 2023 gtrxAC" | MIT |
| `gtrxAC/mtmine64` | `LICENSE` — "MIT License, Copyright (c) 2024 gtrxAC" | MIT |

### 4.2 Thành phần bên thứ ba bên trong các repo

| Thành phần | Nơi | License | Ghi chú |
|---|---|---|---|
| `minigb_apu.c/.h` | `peanut.vxp/src/` | MIT-style (Alex Baines 2017, Mahyar Koshkouei 2019) | đọc header, thấy nguyên văn "Permission is hereby granted, free of charge…" |
| `peanut_gb.h` | `peanut.vxp/src/` | có khối "Copyright"/permission | phải đọc toàn văn trước khi dùng |
| `stb_ds.h` | `peanut.vxp/src/` | public domain / MIT (stb) | phải xác nhận trong file |
| LVGL | `lvglMreDemo` qua `.gitmodules` | MIT (LVGL) | **không** có trong tarball → chưa kiểm tra được |
| **MRE SDK headers** | `peanut.vxp/sdk/include/**`, `mtmine64/sdk/include/**` (`gs_*.h`, `srv_*`) | **không rõ / độc quyền** | header của SDK Nokia/HMD; không thấy giấy phép tái phân phối |
| **`sdk/lib/per*.a`** | `peanut.vxp/sdk/lib/*.a` | **độc quyền** | thư viện stub đã biên dịch của SDK |
| `MRE_SDK/tools/ResEditor`, `PackDigist.exe` | không có trong repo | **độc quyền** | chỉ dùng để build, không phân phối |
| `TinyMRESDK` (PackApp) | được `build.py` tham chiếu | chưa kiểm tra | phải đọc license trước khi mượn thuật toán patch |

### 4.3 Kết luận license

1. **Năm repo RDZDX không có LICENSE** → không được copy bất kỳ dòng code nào vào MasstelOS,
   kể cả "chỉ một hàm". Đọc để hiểu thì được; chép thì không.
2. **Bốn repo MIT** (Chat_gui, lvglMreDemo, peanut, mtmine64): MIT cho phép dùng nếu giữ
   copyright notice — nhưng **repo MasstelOS hiện không có file `LICENSE`**, nên chưa xác lập
   được nghĩa vụ phân phối của MasstelOS. **Không copy trước khi MasstelOS có LICENSE.**
3. **`sdk/lib/*.a` và `sdk/include/**` của peanut/mtmine64 là SDK độc quyền** — dù repo là MIT,
   phần SDK không tự động thành MIT. Không đóng gói, không tái phân phối.
4. **Tank City là game thương mại bên thứ ba** — không đưa vào repo, không phân phối.
5. Toàn bộ tài liệu này chỉ ghi **tên API, số liệu, đường dẫn** — không chép implementation.

## 5. Điều bộ test này KHÔNG chứng minh

- Không chứng minh "MasstelOS hỗ trợ MRE". Một app hiện đúng trên PC/emulator vẫn có thể
  không chạy trên TA-1272 (chưa có driver màn hình/phím/FS thật).
- Không chứng minh tương thích với MRE 3.x đầy đủ: 8 mẫu chỉ phủ ~60 API trong hàng trăm API
  của SDK.
- Không chứng minh Tank City chạy được — nó là bài điều tra.
- Chưa có phép đo hiệu năng nào; "mượt" phải đo trên máy thật.

## 6. Cần duyệt trước khi làm tiếp

1. Duyệt **bước 0** (loader ELF32 ET_DYN + resolve symbol) như một hạng mục riêng.
2. Duyệt việc **cài `arm-none-eabi-gcc`** để build `elite_test` (T5) — hiện chưa có toolchain.
3. Duyệt việc tạo **file `LICENSE` cho MasstelOS** trước khi nghĩ tới việc dùng code MIT.
4. Quyết định Tank City có nằm trong phạm vi hay không (đề xuất: **không**, ở Phase này).
