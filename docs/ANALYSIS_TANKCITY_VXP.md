# PHÂN TÍCH TĨNH: `Tank City 240x320.vxp`

Phân tích **chỉ đọc** trên file gốc `D:\Downloads\Tank City 240x320.vxp`. File gốc không bị
sửa, không bị chép vào repo. Mọi con số dưới đây đo trực tiếp từ file; phần suy luận được
đánh dấu rõ.

## 1. Nhận dạng file

| Thuộc tính | Giá trị |
|---|---|
| Kích thước | **358.250 byte** |
| SHA-256 | `d0f3f6cc9338e0a3a9627fa0873d103121b5277eedef6cee4dd1039bb0c5ac2b` |
| MD5 | `9484a60ad418bba2ead6005180fee427` |
| Byte đầu | `78 da d4 bd 0f 78 54 c5 …` |
| Container | **zlib**, mức nén cao nhất (`78 da`), **không phải** ELF trần |
| ELF magic trong toàn file | **không có** |

Điểm thứ hai quan trọng: tài liệu cộng đồng mô tả VXP là "ELF + tag metadata + `.vm_res`".
File này **không** như vậy — nó là biến thể **đóng gói** (code nén + bảng tài nguyên rời).
Nghĩa là không thể dùng `readelf`/`objdump` trực tiếp, và mọi công cụ giả định ELF sẽ thất bại.

## 2. Bản đồ container (đo được)

```
0x00000 .. 0x1765A   zlib stream #1  -> 231.244 byte  (CODE + bảng tên symbol)
0x1765A .. 0x17685   zlib stream #2  ->      76 byte  (bảng nhỏ, 19 word)
0x17685 ..           vùng KHÔNG nén: directory + tài nguyên + metadata cuối
  0x17685+43         directory: 41 entry "N.dat" (offset, size) cộng dồn
  ~0x17700 ..        dữ liệu tài nguyên, gồm 14 ảnh PNG rải rác
  0x57712            tag "VDE10" (5 byte) + 16 byte digest + 5 byte số
```

Bằng chứng: stream #1 tiêu thụ 95.834 byte vào và cho 231.244 byte ra; `unused_data` =
262.416 byte; stream #2 ngay sau đó dài 43 byte; tại offset 0x17685 gặp ASCII `1.dat\0`.

## 3. Khối code (231.244 byte)

Bốn word đầu, giải mã bằng tay:

```
e28f80c8   add  r8, pc, #0xc8     ; r8 = địa chỉ bảng symbol nằm ngay trong code
e8980003   ldm  r8, {r0, r1}      ; hai word đầu của bảng
e0800008   add  r0, r0, r8        ; cộng base  -> relocation
e0811008   add  r1, r1, r8
e240b001   sub  r11, r0, #1
e1500001   cmp  r0, r1
0a000013   beq  ...               ; hết bảng thì nhảy qua stub
e8b00070   ldmia r0!, {r4, r5, r6}
e1540005   cmp  r4, r5
...
```

Kết luận rút ra (đo + suy luận):

- Đây là **code ARM 32-bit ở ARM state**, kiểu PIC của RVCT/ADS: địa chỉ lấy từ PC, sau đó
  một vòng lặp **relocation** duyệt bảng (addr, size) và cộng base vào từng con trỏ.
- Vì vậy muốn chạy file này phải có **loader biết relocate**, không phải "nhảy vào offset 0".
- Có 428 chỗ `bx lr` (kết thúc hàm) và 552 word khớp bitmask SWI — nhưng đếm bitmask thô
  **không** chứng minh app dùng `SWI`; nhiều word dữ liệu trùng mẫu. Không kết luận.

### 3.1 API MRE mà khối code cần (59 tên, đọc trực tiếp trong blob)

| Nhóm | Hàm |
|---|---|
| Vòng đời / sự kiện | `vm_main`, `vm_reg_sysevt_callback`, `vm_reg_keyboard_callback`, `vm_reg_pen_callback`, `vm_exit_app`, `vm_app_log` |
| Đồ hoạ (32) | `vm_graphic_create_canvas`, `_create_layer`, `_create_layer_ex`, `_delete_layer`, `_active_layer`, `_flush_layer`, `_get_canvas_buffer`, `_get_layer_buffer`, `_release_canvas`, `_blt`, `_draw_image_from_memory`, `_load_image`, `_get_img_property(_ex)`, `_fill_rect_ex`, `_fill_roundrect_ex`, `_rect_ex`, `_roundrect_ex`, `_line_ex`, `_set_pixel(_ex)`, `_get_pixel`, `_setcolor`, `_set_clip`, `_set_font`, `_textout_to_layer`, `_get_string_width`, `_get_string_baseline`, `_get_character_width`, `_get_character_height`, `_get_screen_width`, `_get_screen_height`, `_canvas_set_trans_color`, `_mirror`, `_rotate` |
| File | `vm_file_open`, `vm_file_write`, `vm_file_commit` |
| Thời gian | `vm_create_timer`, `vm_get_tick_count`, `vm_get_time` |
| Âm thanh | `vm_audio_play_bytes`, `vm_audio_stop`, `vm_midi_play_by_bytes`, `vm_midi_stop`, `vm_vibrator_once` |
| Bộ nhớ | `vm_calloc`, `vm_realloc`, `vm_free`, `vm_get_malloc_stat` |
| Chuỗi / tài nguyên | `vm_load_resource`, `vm_ascii_to_ucs2`, `vm_font_set_font_style` |

Danh sách này là **bề mặt API tối thiểu** để chạy file: thiếu một hàm là app dừng.

## 4. Tài nguyên trong file

Directory có **41 entry** `1.dat` … `41.dat`, mỗi entry = (offset, size) cộng dồn, bắt đầu
từ offset 0x344 (836) — tức ngay sau bảng directory. Tổng dữ liệu ≈ 115 KB.

14 ảnh PNG tìm thấy (kích thước đọc từ IHDR):

```
44x11, 44x22, 163x81, 240x140, 240x140, 14x14, 32x16,
44x11, 44x11, 320x480, 240x320, 16x4, 320x160, 44x11
```

Có **320x480** và **240x320** trong cùng một file: bản 240x320 là bản dành cho máy 240×320,
nhưng resource 320x480 vẫn còn (di sản từ bản QVGA) — nghĩa là file không được "làm sạch"
theo từng độ phân giải.

Tên tài nguyên app **dùng** (đọc từ chuỗi trong code) khác tên entry trong directory:

```
/1.map … /18.map      bản đồ màn chơi
/tiles.png            tileset
/tank_player.png /tank_enemy.png /tank_green.png /tank_shell.png /tank_p.png
/fire2.wav            âm thanh
/tlogo.png /about1.png /abouttxt.png /back.png /exit1.png /exit_btn.png
/again2.png /next2.png /bonus.png
```

Suy luận: directory `N.dat` là cách đóng gói của công cụ build; tên logic nằm trong bảng
tài nguyên bên trong. **Chưa xác minh** cách ánh xạ `N.dat` ↔ `/1.map` — cần đọc thêm để
kết luận.

## 5. Xuất xứ — đây không phải app MRE viết tay

Chuỗi trong code blob:

```
'c:\[GMobi]\SharedProjects\qvm\qvm.tank.qv\qvm.tank.qv.c'
'app.TankMIDlet'  'app.TankCanvas'  'app.Hero'  'app.Enemy'  'app.EnemyPool'
'app.Bullet'      'app.Bonus'       'app.Point'
```

Diễn giải (có căn cứ, vẫn là suy luận): Tank City vốn là **MIDlet J2ME**, được **GMobi QVM**
(`qvm.tank.qv.c`) chuyển thành C native rồi biên dịch PIC ARM và đóng gói thành VXP. Tên
lớp `*MIDlet`/`Canvas`, cùng đường dẫn `qvm.*.c`, là dấu hiệu của toolchain chuyển đổi
J2ME→native, không phải app MRE thuần.

Hệ quả: **runtime Java nằm ngay trong blob** (nên không cần Flint để chạy nó), nhưng nó vẫn
cần đủ 59 hàm `vm_*` của MRE. Đây là điểm rất dễ hiểu sai: "không cần J2ME" **không** đồng
nghĩa "chạy được file này".

## 6. Chữ ký / IMSI

- Không có chuỗi `IMSI` trong file.
- Có 3 chuỗi 15 chữ số, mỗi chuỗi xuất hiện 2 lần, nằm trong vùng dữ liệu tài nguyên nhị
  phân ⇒ gần như chắc chắn **trùng hợp** byte ảnh, không phải khóa IMSI.
- Cuối file: tag ASCII `VDE10` + 16 byte digest + vài word số. Nhiều khả năng là metadata
  chữ ký/phiên bản của bộ đóng gói. **Chưa xác minh.**

Không được kết luận file đã ký hay chưa nếu chưa đối chiếu với công cụ của MRE.

## 7. Muốn chạy trên MasstelOS thì cần gì

| Hạng mục | Cần | Ghi chú |
|---|---|---|
| Loader | giải nén 2 zlib stream, dựng vùng nhớ, **áp relocation** | chưa có trong repo |
| 59 hàm `vm_*` | implement đúng ngữ nghĩa MRE | phần lớn là đồ hoạ |
| Đồ hoạ | canvas/layer, blt, font metrics, clip, rotate/mirror, trans color | MasstelOS có framebuffer RGB565 + primitive; **không** có layer model |
| Bộ nhớ | `vm_calloc/realloc/free` + `get_malloc_stat` | MasstelOS freestanding, hiện không có heap |
| File | `vm_file_open/write/commit` | chưa có FS trên máy |
| Âm thanh | `audio_play_bytes`, `midi_play_by_bytes`, `vibrator_once` | chưa có driver audio |
| Tương thích lệnh | code ARM kiểu ARMv5 PIC, máy là Cortex-A7 (ARMv7-A) | **chưa xác minh** trên máy thật; ARMv7-A chạy được phần lớn code ARMv5 ARM-state nhưng phải kiểm tra |

**Kết luận:** file này **không chạy được** trên MasstelOS hiện tại, và việc "hỗ trợ VXP"
không phải một định dạng file — nó là **viết lại runtime MRE** (loader + 59 API + heap + FS
+ audio). Khối lượng đó lớn hơn toàn bộ Phase 1 vừa làm.

## 8. Khuyến nghị

1. **Không đưa file vào repo.** Đây là game thương mại của GMobi/bên thứ ba; repo đã có quy
   tắc không chứa game bên thứ ba. Chỉ giữ tài liệu phân tích này.
2. **Không lấy file này làm mục tiêu Phase 2.** Nó là bài toán "MRE-compat", không phải
   "thêm một định dạng".
3. Nếu sau này muốn nghiên cứu tiếp, thứ tự rẻ nhất: (a) xác định bảng relocation và viết
   loader chạy được trên PC tới `vm_main`; (b) stub 59 hàm và log thứ tự gọi — như vậy biết
   chính xác API nào thực sự được dùng cho gameplay; (c) chỉ khi đó mới bàn tới đồ hoạ.
4. Giá trị thực tế của file này ngay bây giờ: nó là **bộ test đối chứng** cho câu hỏi "một
   game 240×320 cần bao nhiêu API đồ hoạ" — 32 hàm, và phần lớn chỉ là blt + fill + text.

## 8b. MCR chạy thử trên file này (đo được)

Công cụ `tools/mcr_probe.c` (host, chỉ đọc) nạp file thật vào `mcr_vxp_parse` và
`mcr_vxp_validate`. Kết quả trên máy:

```
size            : 358250 bytes
first 8 bytes   : 78 da d4 bd 0f 78 54 c5
parser          : BAD FILE FORMAT (4), format = UNKNOWN, is_elf = 0
validator       : BAD FILE FORMAT (4) bad_offset=0x0
backend         : refused - no execution backend for this format
```

Nghĩa là MCR từ chối đúng như thiết kế: file bắt đầu bằng `78 da` (zlib), không phải
`7f 45 4c 46` (ELF). Đây **không** phải lỗi của MCR; parser chỉ nhận ELF-VXP, còn file này
là container nén của bộ đóng gói GMobi. Muốn đi tiếp phải viết bộ giải nén + loader
relocation **trước** parser, rồi mới tới 59 hàm `vm_*`.

**Cập nhật 2026-12-10:** bộ giải nén và bộ đọc container **đã có** trong MCR
(`src/mcr/container/`). File này giờ được đọc đầy đủ: 2 stream zlib, 55 resource,
20 tag, info 36 byte, khối kết thúc có chữ ký; RO giải nén ra 231.244 byte, sha256
khớp. Xem `docs/mcr/MCR_TANKCITY_CONTAINER_FORMAT.md`. Phần còn thiếu là relocation
và executor — xem `docs/mcr/MCR_RELOCATION_SPEC.md` và
`docs/mcr/MCR_UMS9117_BACKEND.md`.

## 9. Điều chưa xác minh (ghi rõ)

- Ánh xạ `N.dat` ↔ tên logic `/1.map`, `/tiles.png`.
- Ý nghĩa chính xác của `VDE10` và 16 byte sau nó.
- Bảng relocation: định dạng, số entry (mới chỉ thấy vòng lặp, chưa đếm).
- ABI: tham số truyền qua thanh ghi kiểu AAPCS? stack alignment? (chưa disassemble đủ).
- Có dùng `SWI`/`svc` hay không (đếm bitmask thô không đủ tin cậy).
- RAM cần khi chạy (QVM + layer buffers): chưa đo được nếu chưa chạy.
- Không kiểm tra file có hợp lệ với MRE 3.x hay chỉ một dòng máy cụ thể.
