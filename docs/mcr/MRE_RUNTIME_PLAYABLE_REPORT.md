# MRE Runtime — báo cáo cải thiện để chơi Tank City

Ngày: 2026-12-15. Commit: `cc1bac3dfc601ce68cd31edd4d9152742ca20237`.
File thử: `D:/Downloads/Tank City 240x320.vxp` (không sửa file game).
Mục tiêu: chạy thật game Tank City trong runtime MRE của MasstelOS, chơi được bằng
bàn phím, không crash.

Nhãn bằng chứng: **CONFIRMED**, **STRONGLY_SUPPORTED**, **INFERRED**, **UNKNOWN**.

## 1. Kết quả ngắn

Game chạy được từ intro đến gameplay và đến màn tổng kết level mà không crash.

| Hạng mục | Kết quả | Bằng chứng |
|---|---|---|
| Intro → menu → LEVEL 1 → chơi → màn tổng kết | Đạt | CONFIRMED (ảnh chụp runtime) |
| Xe người chơi di chuyển bằng phím mũi tên | Đạt (giữ phím 150 ms) | CONFIRMED (ảnh trước/sau khi bấm) |
| Xe người chơi bắn bằng OK | Đạt | CONFIRMED (ảnh sau khi bấm OK) |
| Chạy 60 giây mô phỏng, 27 lần bấm phím | 0 fault, 0 unknown SVC, 0 crash | CONFIRMED |
| Chạy app thật `build/mosemu.exe --vxp` | 10,4 giây, 0 crash, đóng sạch | CONFIRMED (log) |
| Màu và chuyển động trong cửa sổ `mosemu.exe` | Chưa xem rõ màu | Ảnh chụp cửa sổ bị tối, cần người dùng tự mở thử |

## 2. Việc đã làm

| Việc | File | Nhãn bằng chứng |
|---|---|---|
| Gắn framebuffer RGB565 vào bộ nhớ guest tại `MRE_FB_BASE = 0x03000000`; guest vẽ trực tiếp qua `vm_graphic_get_layer_buffer(0)` | `src/mcr/runtime/mre_loader.c`, `src/include/mre_runtime.h` | CONFIRMED (guest gọi và vẽ ra pixel) |
| Viết lại cầu đồ họa: màu `{word565, word888}`, ưu tiên word888 | `src/mcr/runtime/mre_gfx.c` | CONFIRMED (header `vmgraph.h` + test) |
| Clip `vm_graphic_set_clip(x1,y1,x2,y2)` là hai góc inclusive, lưu dạng exclusive | `src/mcr/runtime/mre_gfx.c` | CONFIRMED (header + test) |
| Thêm `vm_graphic_active_layer`, `get_layer_buffer`, `blt`, `load_image`, `get_canvas_buffer`, `get_img_property`, `release_canvas` | `src/mcr/runtime/mre_api.c`, `mre_gfx.c`, `mre_img.c` | CONFIRMED (header + guest gọi thật) |
| `vm_graphic_blt` tôn trọng clip khi đích là màn hình | `src/mcr/runtime/mre_gfx.c` | CONFIRMED (hiệu ứng banner/menu) |
| Canvas từ ảnh PNG: giải mã sang RGB565 trong heap guest, handle 1-based | `src/mcr/runtime/mre_img.c` | STRONGLY_SUPPORTED |
| Sửa `vm_graphic_get_string_width`: quét UTF-16 tới NUL, mỗi ký tự 6 px | `src/mcr/runtime/mre_text.c`, `mre_api.c` | CONFIRMED (chữ vẽ đúng vị trí) |
| Mã phím và sự kiện theo `vmio.h` | `src/mcr/runtime/mre_input.c`, `mre_event.c`, `src/include/mre_runtime.h` | CONFIRMED (header `vmio.h`) |
| Cửa sổ emulator gửi đủ DOWN/UP/REPEAT, giữ phím thì guest thấy phím đang giữ | `src/platform/win32/win32_main.c` | CONFIRMED (game nhận phím, xe di chuyển) |
| Sửa interpreter cho `ldr pc,[sp],#imm` (post-index) | `src/mcr/exec/mcr_arm.c` | CONFIRMED (test + chạy thật) |
| Cập nhật bảng API (36 dòng, 35 dòng có thân hàm) và tài liệu | `docs/mcr/MRE_API_MATRIX.md` | CONFIRMED (đếm từ registry) |

Mã phím đã dùng: UP=-1, DOWN=-2, LEFT=-3, RIGHT=-4, OK=-5, LEFT_SOFTKEY=-6,
RIGHT_SOFTKEY=-7, CLEAR=-8, BACK=-9, số '0'..'9', POUND=35, STAR=42.
Sự kiện: UP=1, DOWN=2, LONG_PRESS=3, REPEAT=4.

## 3. Kiểm tra

### 3.1. Build và unit test

```
$ ./build.sh
MasstelOS host tests: 576 checks, 0 failure(s)
mcr tests: 814 checks, 0 failure(s)
mcr pack tests: 45 checks, 0 failure(s)
OK: build/masstelos.dhtb, build/games.img, build/frame.png
```

Có thêm test cho clip inclusive, màu 888 ưu tiên hơn 565, và mã phím theo `vmio.h`.

### 3.2. Mô phỏng gameplay 60 giây (CONFIRMED)

Chuỗi phím: OK bỏ intro, OK vào LEVEL 1, rồi lặp lại mũi tên + OK (mỗi lần giữ
150 ms), tổng 27 lần bấm.

```
== end: state=3 reason=app returned to its entry caller insns=50231
   api=62385 unans=116 pix=46002722 images=86 refused=0 texts=2531 fills=7695
   timers=2 fired=7200 deliv=7255 faults=0 unk_svc=0
```

- 62.385 lần gọi API, 0 fault, 0 unknown SVC, 0 crash.
- `unanswered` = 116, tất cả là `vm_get_time`.
- 86 ảnh đã vẽ, 2.531 lần vẽ chữ, 7.695 lần tô hình chữ nhật.
- Cuối lần chạy hiện màn tổng kết level (LEVEL / SCORE), không treo.

### 3.3. App thật 32-bit (CONFIRMED)

Chạy `build/mosemu.exe --vxp "D:/Downloads/Tank City 240x320.vxp"`, gửi phím OK,
OK, giữ LEFT, UP, OK rồi đóng cửa sổ bằng WM_CLOSE:

```
mre: app start pixels=0 timers=2
mre: first tick at 16 ms fired=1
mre: loop ended after 10406 ms keys=10 fired=823 pixels=14639465
```

Cửa sổ đóng bình thường, không crash, không có dòng lỗi trong stderr. Ảnh chụp cửa
sổ bằng `PrintWindow` cho thấy màn hình intro và ảnh trong game, nhưng bị tối/mất màu
nên chưa dùng để đánh giá hình ảnh.

### 3.4. Ảnh từ runtime (CONFIRMED)

- `docs/mcr/screenshots/tank_city_menu.png`: menu START / SELECT LEVEL / INSTRUCTION / EXIT.
- `docs/mcr/screenshots/tank_city_level1.png`: màn chuyển LEVEL 1.
- `docs/mcr/screenshots/tank_city_gameplay.png`: bàn chơi có tường, 4 xe địch,
  xe người chơi đã di chuyển, đạn đang bay.

## 4. Giới hạn còn lại

- `vm_get_time` chưa có thân hàm (chưa xác minh bố cục 6 trường), trả 0 và đếm vào
  `unanswered`. Chỉ ảnh hưởng log ngày giờ, không chặn gameplay. (UNKNOWN)
- Ảnh GIF và định dạng khác PNG bị từ chối có tên; chưa thấy game cần trong gameplay. (INFERRED)
- Font là font 5x7 của OS thay cho font gốc của game. (CONFIRMED là font thay thế)
- `vm_graphic_blt` chưa xử lý trong suốt; clip chỉ áp dụng khi đích là màn hình.
- Layer/canvas tạo bằng `create_layer` vẫn là handle giả, không có pixel. (INFERRED)
- Chưa có Thumb, VFP, MMU; mới là tập lệnh ARM đo được trên file thật.

## 5. Việc nên làm tiếp

1. Bổ sung `vm_get_time` khi xác minh được bố cục cấu trúc ngày giờ.
2. Tự mở `build/mosemu.exe --vxp` trên máy để kiểm tra màu và cảm giác chơi bằng mắt.
3. Thêm giải mã GIF nếu chơi sâu gặp ảnh GIF bị từ chối.
4. Nối màn hình launcher UI để mở `.vxp` không cần tham số `--vxp`.
