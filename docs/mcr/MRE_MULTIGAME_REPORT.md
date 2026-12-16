# MRE runtime: nhiều game (2026-12-16)

## 1. Mục tiêu

Chạy được nhiều game MRE (.vxp) hơn Tank City. Đợt này làm lại phần lớn runtime theo
header SDK (`gtrxAC/mre-makefile/sdk/include`, chỉ đọc chữ ký). Kiểm tra bằng 16 file
game người dùng gửi; file game không nằm trong repo.

Môi trường test: **Linux host, `build/mrerun` (không cửa sổ) và bản WebAssembly**
(`tools/mkweb.sh`). Chưa test trên `mosemu.exe` (Windows) và chưa test trên TA-1272.

## 2. Đã làm

| Phần | File | Thay đổi |
|---|---|---|
| Đồ hoạ | `mre_gfx.c` | Layer thật: mỗi layer một buffer RGB565 trong heap guest; `flush_layer` ghép layer theo thứ tự, bỏ màu trong suốt. Canvas đúng layout SDK: handle = địa chỉ guest, `frame_prop` ở +8, điểm ảnh ở +32. Vẽ: rect, line, pixel, ellipse, roundrect, polygon; blt có màu trong suốt, blt_ex có alpha, rotate, mirror. |
| Ảnh | `mre_img.c` | Thêm GIF (LZW, trong suốt, interlace, frame đầu) và BMP. PNG gom mọi IDAT, có tRNS/alpha. Điểm trong suốt thành màu khoá 0xF81F và canvas nhận màu trong suốt đó. JPEG: từ chối có mã lỗi. |
| Bộ nhớ | `mre_mem.c` | First-fit có `free`, `realloc` chép dữ liệu cũ. Heap 1 MiB → 4 MiB. |
| File | `mre_fs.c` (mới) | Hệ thống file trong RAM cho `vm_file_*`, `vm_find_*`. File `.vxp` của chính app đọc được ở `e:\app.vxp` (game Mtone đọc tài nguyên từ đó). |
| Timer | `mre_timer.c` | `vm_delete_timer`, dùng lại slot, hạn = now + interval. |
| API | `mre_api.c`, `mre_api_gfx.c` (mới), `mre_api_sys.c` (mới) | 37 → 180 hàm, mỗi hàm ghi nguồn header và nhãn bằng chứng. Bảng: `docs/mcr/MRE_API_MATRIX.md` (sinh bởi `tools/gen_api_matrix.py`). |
| Runtime | `mre_runtime.c`, `mre_event.c`, `mre_loader.c` | `mre_runtime_start` gửi CREATE, PAINT, ACTIVE. `vm_exit_app` dừng gọn. Callback lỗi giữ nguyên trạng thái CPU để chẩn đoán. Map cả cửa sổ ảnh 512 KiB. |
| Container | `mcr_container.h` | Bảng tài nguyên 64 → 1024 mục (Super Mario có 110, Super Magic School có ~490). |
| Công cụ | `tools/mre_run.c` | Chạy game không cửa sổ: đồng hồ ảo, phím theo lịch, ảnh PPM, 16 lệnh gọi API cuối khi lỗi, `--trace`, `--watch addr`, `--seq` thứ tự sự kiện. |
| Web | `src/platform/web/web_main.c`, `tools/web/shell.html`, `tools/mkweb.sh` | OS + runtime biên dịch sang WebAssembly, chạy trong trình duyệt điện thoại, mở .vxp từ máy. |

## 3. Nguyên nhân các lỗi đã tìm ra

| Lỗi | Nguyên nhân | Bằng chứng |
|---|---|---|
| Ảnh thiếu, màn đen (Super Mario, Super Magic School) | Container chỉ giữ 64 tài nguyên; mục thứ 65 trở đi bị coi là không có | Super Mario: 18 `load_image` trả lỗi, đều sau mục 64 |
| Nền magenta quanh sprite | Bộ giải mã đổi magenta thật sang màu khác nên không khớp màu trong suốt game đặt | Sửa xong, Super Mario/Slice Fruit hết viền |
| Mtone (NFS, Parkour, Slot) crash khi khởi động | Đối tượng game được tạo ở PAINT; nhận ACTIVE trước PAINT thì đọc con trỏ NULL | Thử thứ tự: 4,2 crash; 4,1,2 chạy. Thứ tự 4,1,2 không làm game nào khác tệ đi (12 game) |
| Mtone không có tài nguyên | Game mở chính file .vxp qua `vm_get_exec_filename` + `vm_file_open` | Trace: 151 lần `vm_file_open` lỗi -2 trước khi sửa |
| `vm_resource_get_data` | Offset tính từ đầu vùng tài nguyên | Real Football: offset tuyệt đối làm game crash, offset tương đối chạy tiếp |
| `vm_get_resource_offset_from_file` | Trả offset tuyệt đối trong file | Mtone đọc file ở offset đó và hiện đúng ảnh |
| Runaway Car, Slice Fruit crash khi bấm phím | Game xin `language_en.TXT`, container có `language_en.txt`; tra tên phân biệt hoa thường nên trả NULL, game dùng NULL làm chuỗi định dạng | Tra không phân biệt hoa thường (như thẻ FAT): cả hai vào màn chơi |

Thứ tự CREATE (4), PAINT (1), ACTIVE (2): Tank City đọc 2 là "start" và 4 là "resume".
Gửi 4 trước 2 cho Tank City **chưa được kiểm chứng** (không có file Tank City ở đây).

## 4. Kết quả từng game (host, 8 giây, phím OK/xuống theo lịch)

Mức: HOST TESTED = chạy trên host và xem ảnh chụp. Chưa game nào GAMEPLAY VERIFIED
đầy đủ (chưa chơi hết một màn có input liên tục).

| Game | Định dạng | Kết quả |
|---|---|---|
| Super Mario | packed | Vào màn chơi: Mario, ống, mây, HUD tim/xu/điểm |
| Super Magic School | packed | Vào màn chơi (màn hướng dẫn + nhân vật) |
| Need for Speed (Mtone) | packed | Menu "Play" |
| Parkour (Mtone) | packed | Menu Start/Continue/Help/Options/About |
| Slot Machine (Mtone) | packed | Logo nhà phát triển |
| Star Zuma | packed | Menu; chữ trên nút chưa hiện |
| Slice Fruit | packed | Vào màn chơi sau khi bấm phím: trái cây, điểm, mạng |
| Savage Return Home | packed | Màn "Sound?" |
| Runaway Car | packed | Vào màn chơi sau khi bấm phím: xe trên đường đua, đếm ngược |
| Real Football 2012 | packed | Màn "VERIFYING DATA" đứng yên; game gọi `vm_asyn_http_req` (mạng) chưa có |
| Skateboard | packed | Crash ở entry: `strhgt r2,[r12]` với r12 = 0x20 (cùng lệnh với lỗi Asphalt trong handoff) |
| Soccer Star Puzzle | packed | Crash ở entry: đọc NULL sau `vm_get_gmobi_language` (chưa có chữ ký) |
| Modern Combat 2, N.O.V.A. 3, Starwars, Superman | ELF thô | Loader chưa đọc định dạng ELF |

## 5. Kiểm thử

- `mostest` 576/0, `mcrtest` 1798/0, `mcrpacktest` 45/0 (gcc 13 và clang 18).
- Nhóm test mới `mre-services`: heap (dùng lại khối, realloc), canvas (handle = địa chỉ,
  +8/+32), layer + flush + trong suốt, GIF và PNG có alpha (từng điểm ảnh), blt bỏ màu
  trong suốt, JPEG bị từ chối, file RAM (tạo/ghi/đọc/seek/đường dẫn không phân biệt hoa
  thường), file app chỉ đọc, timer dùng lại slot, `vm_get_time` qua giao thừa,
  `vm_get_vm_tag`, `vm_exit_app`.
- ASan + UBSan: `mcrtest` và 12 game chạy 6 giây đều sạch.

## 6. Còn lại

1. Loader cho .vxp dạng ELF thô (4 game).
2. Skateboard, Soccer Star Puzzle: crash ở entry.
3. Âm thanh (MIDI/WAV) — hiện tất cả trả thành công nhưng im lặng.
4. Font: chữ dùng font 5x7 của OS, không phải font máy; Star Zuma thiếu chữ trên nút.
5. Mạng (`vm_asyn_http_req`): Real Football cần.
6. Kiểm tra lại Tank City với thứ tự sự kiện mới, trên `mosemu.exe` và `mredbg3`.
