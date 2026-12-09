# MASSTELOS — NGHIÊN CỨU MÃ NGUỒN MỞ BÊN NGOÀI

Tài liệu nghiên cứu & kiến trúc. **Không có source nào của MasstelOS bị sửa trong đợt này.**
Chỉ tạo file này và cập nhật `docs/HARDWARE_DETECTION_DESIGN.md`.

Mọi kết luận đều ghi rõ đã **đọc trực tiếp** hay chỉ thấy **mô tả thứ cấp**, và repo nào
**không truy cập được**. Không có dòng nào nói "đã đọc" cho nội dung chưa lấy được.

---

## 1. EXECUTIVE SUMMARY

### 1.1 Ba kết luận lớn nhất

1. **Không có driver nào để chép — và đó là tin tốt.** Không một repo nào trong danh sách
   có mã cho UMS9117 / TA-1272. HMD chỉ phát hành cho **Nokia 215 4G** đúng một gói
   `vcard.tar` (thư viện vCard), không phải kernel, không phải BSP (đọc trực tiếp
   `hmd.com/en_int/opensource`). Nghiên cứu này vì vậy chỉ lấy được **mẫu kiến trúc**,
   không lấy được địa chỉ thanh ghi — đúng như dự đoán của `HARDWARE_DETECTION_DESIGN.md`.
2. **Mọi RTOS lớn đều đi tới cùng một kết luận: trạng thái "sẵn sàng" phải là dữ liệu, không
   phải con trỏ.** Zephyr dùng cờ `state->initialized` và `device_is_ready()`
   (`include/zephyr/device.h:972-983`); NuttX biến **chính device node thành registry**
   ("The device node IS the driver registry"); U-Boot tách **bind** (tạo `udevice`) khỏi
   **probe** (chạy driver). Ba cách khác nhau, cùng một ý: nơi duy nhất biết "dùng được
   chưa" là registry trung tâm. MasstelOS hiện không có registry đó.
3. **Nhưng cả bốn RTOS đều nhị phân.** Zephyr chỉ có `initialized` true/false; NuttX coi
   "node tồn tại = đã init = sẵn sàng"; U-Boot có `probe` xong là dùng được. Không hệ nào
   phân biệt *không có phần cứng* với *có phần cứng nhưng thiếu driver*. Đây là khoảng
   trống MasstelOS phải tự lấp — và là lý do thiết kế 8 trạng thái ở
   `HARDWARE_DETECTION_DESIGN.md` **không** sao chép được từ đâu.

### 1.2 Điều bất ngờ: chính lớp Flint đang nói dối về bộ nhớ

`j2me/src/flint_system_host.cpp:97-101` (dòng 68-72 trong file):

```c
void FlintAPI::System::memoryInfo(uint32_t *total, uint32_t *free)
{
    if (total != NULL) *total = 64u * 1024u * 1024u;
    if (free  != NULL) *free  = 32u * 1024u * 1024u;
}
```

`memoryInfo()` trả **hằng số 64 MB / 32 MB** bất kể máy thật có bao nhiêu. Nếu port nguyên
sang ARM thì J2ME sẽ tưởng lúc nào cũng còn 32 MB — đúng loại lỗi "vẽ pin đầy" đã tìm thấy
ở status bar, nhưng lần này nằm trong runtime. Đây là hạng mục **bắt buộc** phải thay bằng
số đo thật trước khi J2ME chạy trên máy.

### 1.3 Con số arena: 32 MB là *cửa sổ địa chỉ*, không phải *đã dùng*

`flint_system_host.cpp:55-64`:

```c
#define ARENA_CHUNK  (128u * 1024u)
#define ARENA_CHUNKS 256u          /* 256 × 128 KB = 32 MB */
```

nhưng `mallocPages()` chỉ lấy từ arena khi `size == ARENA_CHUNK` (đúng 128 KB); mọi kích
thước khác đi `_aligned_malloc`. Nghĩa là **32 MB là trần cửa sổ**, không phải mức tiêu thụ
mỗi lần chạy. Kết luận cho kế hoạch port: cần **giới hạn số chunk cấp được**, không cần
"cắt arena xuống 6 MB" một cách máy móc. Chi tiết ở §7.

---

## 2. REPOSITORY INVENTORY

Ký hiệu truy cập: **R** = đọc trực tiếp file nguồn/tài liệu gốc · **S** = chỉ thấy mô tả
qua công cụ tìm kiếm (thứ cấp) · **N** = không truy cập được.

| Repo / nguồn | License (nguồn) | Truy cập | Đã xem gì |
|---|---|---|---|
| zephyrproject-rtos/zephyr | Apache-2.0 (`README.license`) | R | `include/zephyr/device.h`, `kernel/device.c`, `doc/kernel/drivers/index.rst` |
| u-boot/u-boot | GPL-2.0 (`Licenses/README`) | R | `drivers/core/device.c`, `docs/api/dm.html` (struct `udevice`) |
| littlekernel/lk | MIT (README) | R | `docs/source_tree_structure.md`, `AGENTS.md` |
| FreeRTOS/FreeRTOS-Kernel | MIT (freertos.org) | S | Chỉ trang license; **không có device model** để so |
| apache/nuttx | Apache-2.0 (`LICENSE`, docs licensing) | R | `fs/driver/fs_registerdriver.c`, `drivers/drivers_initialize.c`, `arch/arm64/src/common/arm64_initialize.c`, docs `board.html`, `device_nodes.html`, `components/drivers/index.html` |
| apache/nuttx-apps | Apache-2.0 (kế thừa) | N | Chưa mở repo |
| nectvety-software/VXPEngine | **chưa xác minh** | N | Không truy cập được |
| RDZDX/mrecp | chưa xác minh | S | README (240×320, Nokia 225, ký IMSI) |
| RDZDX/textvp_v2 | chưa xác minh | S | README (phím tắt, 240×320) |
| RDZDX/calcp, mre_miniz_tools, mre_calendar, mre_http_get, Chat_gui, mre_ini_parser_demo, mre_editor, tcp_socket_sample, lvglMreDemo, vsm_cln, vsm_srv, config_parser | chưa xác minh | N | Không mở |
| gtrxAC/mre-makefile (+ `sdk/include/vmio.h`) | MIT (README); header SDK có thể khác | R | `vmio.h` (file API, key codes, input modes) |
| MediaTek MRE (wiki) | — | S | `vm_main`, `vm_reg_sysevt_callback`, `VM_MSG_*`, SAL/kernel/MRE API, VXP = ELF + tags + `.vm_res` |
| hmd.com/en_int/opensource | — | R | Danh sách gói; **Nokia 215 4G → chỉ `vcard.tar`** |
| HMD-OSS-Archive (GitHub) | — | N | Không mở |
| Nokia Firmware Cooker (Google Code archive) | — | N | Không mở (kho lưu trữ cũ) |
| magicus/phoneME | GPLv2 phần lớn (`licensing_page.html`) | R+S | Trang license, trang download, whitepaper CLDC HotSpot (thứ cấp) |
| SquirrelJME/SquirrelJME | MPL-2.0 (`license.mkd`) | R | `license.mkd`, `design.mkd` (GC), README |
| littlefs-project/littlefs | BSD-3-Clause (`LICENSE.md`) | R | `DESIGN.md`, `SPEC.html` |
| FatFs (elm-chan) | permissive, giữ copyright (`appnote`) | R (license) / N (`ff.c`) | Chỉ phần license; **chưa đọc `ff.c`** |
| lvgl/lvgl | MIT (`LICENCE.txt`, docs intro) | R | docs display setup, `lv_display_create`, `lv_indev_*`, evdev example |

Tổng: **9 nguồn đọc trực tiếp**, 8 nguồn chỉ thấy mô tả, **15 nguồn không truy cập được**.

---

## 3. NOKIA S30 / MRE RESEARCH

### 3.1 MRE là gì (và không là gì)

MRE (MediaTek MRE) là **nền tảng ứng dụng**, chạy trên firmware MAUI/Nucleus. Ba tầng: SAL —
kernel (memory + dynamic linking) — MRE API (`vm_` prefix). Ứng dụng là **PIC ARM** (ARM7EJ-S),
không XIP, nạp vào RAM từ `/MRE` trên thẻ nhớ. (Nguồn: wiki mobileuniverse, mục
"Architecture and Execution Model" — **thứ cấp**, không phải tài liệu MediaTek.)

**Không được** mô tả `vm_graphic_*` là driver. Không có một byte nào trong MRE API nói cho
biết thanh ghi LCD của TA-1272 nằm ở đâu — MRE chỉ gọi xuống SAL của firmware.

### 3.2 Vòng đời ứng dụng (đọc trực tiếp + thứ cấp)

- Entry: `vm_main()`; đăng ký callback tĩnh bằng `vm_reg_sysevt_callback`
  (wiki, thứ cấp). "Static callbacks — không đổi handler sau khi gán" (README UstadMobile MRE, thứ cấp).
- Message: `VM_MSG_CREATE / PAINT / ACTIVE / INACTIVE / HIDE`. Đây là **lifecycle chuẩn của
  feature phone**: có PAINT riêng, có ACTIVE/INACTIVE cho chuyển ứng dụng, có HIDE cho chạy nền.
- Ký ứng dụng: bằng certificate MediaTek, hoặc nhúng **IMSI** của SIM (wiki + README mrecp +
  peanut.vxp). Đây là ràng buộc phân phối, không phải kỹ thuật.

### 3.3 File API — bằng chứng trực tiếp từ header

`https://raw.githubusercontent.com/gtrxAC/mre-makefile/main/sdk/include/vmio.h`:

```c
typedef enum { VM_FILE_COMMIT_ERROR = -1, VM_FILE_OPEN_ERROR = -2,
               VM_FILE_NAME_ERROR  = -1, VM_FILE_OK = 0 } vm_file_error_t;
typedef enum { VM_STORE_PATH_TYPE_PHOTO, ... VM_STORE_PATH_TYPE_OTHERS } VM_STORE_PATH_TYPE;
#define VM_KEY_EVENT_UP (1) ... VM_KEY_EVENT_REPEAT (4)
#define VM_KEY_BACKSPACE 104  ...
```

Ba điều đáng học:

1. **Mã lỗi là enum âm, cụ thể** (`VM_FILE_COMMIT_ERROR` ≠ `VM_FILE_OPEN_ERROR`). File API
   phân biệt "mở không được" với "commit không được" — đúng tinh thần `mos_hw_reason` đang
   thiết kế, và là lý do không nên gộp mọi lỗi thành một `0`.
2. **Key event có 4 loại** (up/down/long/repeat), không chỉ "một phím được bấm". MasstelOS
   hiện chỉ có `key_poll()` trả mã phím (`mos_platform.h:44-45`) — đủ cho game, **không đủ**
   cho long-press/repeat của bàn phím T9 khi gõ tên thiết bị.
3. **Input mode là state của platform** (`VM_INPUT_MODE_123`, `..._MULTITAP_...`), không phải
   của app. MasstelOS đang để `mos_settings_app` tự làm multi-tap (`mos_settings.h:108-118`,
   trường `edit_key`). Hoạt động được, nhưng nếu sau này có bàn phím thật + IME thì nên đẩy
   xuống platform.

### 3.4 VXP có chạy trên MasstelOS không?

**Không.** VXP là ELF ARM (PIC ARM7EJ-S) + tag metadata + section `.vm_res`, có thể nén zlib,
và **resolve symbol động qua con trỏ `vm_get_sym_entry` do loader của firmware truyền vào**
(wiki, thứ cấp). Muốn chạy VXP, MasstelOS phải: (a) nạp ELF PIC, (b) cung cấp **toàn bộ**
bảng `vm_*` API tương thích ngữ nghĩa, (c) xử lý ký IMSI. Đó là **viết lại MRE runtime**, không
phải "hỗ trợ định dạng file". Không nằm trong lộ trình; ghi để chặn hiểu nhầm.

### 3.5 Bài học dùng được ngay

| Mẫu MRE | Dùng cho MasstelOS? | Cách dùng |
|---|---|---|
| Lifecycle `CREATE/PAINT/ACTIVE/INACTIVE/HIDE` | **Có** | Phase 3: launcher phát `PAINT` khi cần vẽ lại thay vì `g_need_redraw` toàn cục (`arm_main.c:31`) |
| Mã lỗi enum cụ thể | **Có** | Đã áp dụng: `mos_hw_reason` (`HARDWARE_DETECTION_DESIGN.md` §4.2) |
| Long-press / repeat / input mode ở platform | **Có, sau** | Chỉ khi có keypad driver thật (Phase 6) |
| Ký IMSI / certificate | Không | MasstelOS không có secure boot của MediaTek; không áp dụng |
| Chạy VXP | **Không** | Cần cả runtime MRE |

---

## 4. EMBEDDED OS RESEARCH

### 4.1 Zephyr — cờ "ready" tập trung

`include/zephyr/device.h:972-983` (đọc trực tiếp):

```c
static inline bool z_impl_device_is_ready(const struct device *dev)
{
    if (dev == NULL) { return false; }
    return dev->state->initialized;
}
```

`kernel/device.c` (đọc trực tiếp): `z_impl_device_init()` trả `-EALREADY` nếu đã init;
`device_get_binding()` **trả NULL nếu thiết bị chưa ready** — tức "tên tồn tại" không đồng
nghĩa "dùng được".

Init level (docs `doc/kernel/drivers/index.rst`, đọc trực tiếp): `PRE_KERNEL_1` (không phụ
thuộc gì) → `PRE_KERNEL_2` (phụ thuộc mức 1) → `POST_KERNEL` (cần service của kernel), mỗi
mức có priority số.

**Nhận xét:** đây là mô hình gần MasstelOS nhất — registry tĩnh, cờ trạng thái, không cấp
phát động bắt buộc. Nhưng **nhị phân**: `initialized` không phân biệt "không có phần cứng"
với "driver lỗi". MasstelOS cần thêm chiều thứ hai (`DRIVER_MISSING` vs `UNAVAILABLE`).

### 4.2 U-Boot — tách bind và probe

`drivers/core/device.c` (đọc trực tiếp), `device_bind_common()`: `uclass_get(drv->id)`,
`calloc(sizeof(struct udevice))`, gán `dev->driver`, `dev->parent`, `dev->uclass`, rồi mới
`probe` riêng. `struct udevice` (docs/api/dm.html) chứa `driver`, `name`, `plat_`, `priv_`,
`parent`, `uclass`, `flags_`, `seq_`.

**Bài học:** *mô tả* (const, nhiều) tách khỏi *trạng thái* (RAM, nhỏ) và tách khỏi *hành vi*
(probe). Đây chính là tam giác `mos_hw_desc` (rodata) / `mos_hw_rec` (4 B) / driver (gọi
`mos_hw_set_status`) đã thiết kế — nay có tiền lệ.

**Không dùng:** `uclass` + `calloc` + danh sách liên kết. U-Boot dùng heap; MasstelOS là
`-nostdlib` (`build.sh:135-137`).

### 4.3 LK — nhỏ, module hoá, nhưng không có state model

`docs/source_tree_structure.md` (đọc trực tiếp): `dev/` chia theo **loại**: `block/`, `bus/`,
`interrupt/`, `net/`, `timer/`, `uart/`, `usb/`, `virtio/`, `fbcon/`, `gpio/`, `keys/`,
`power/`. `AGENTS.md`: mỗi module có `rules.mk`, include path tự thêm, `late.mk` để tổng hợp
`GFX_FORMATS` thành `GFX_FORMAT_ENABLE_*`.

**Bài học:** chia `dev/` theo lớp thiết bị thay vì một file khổng lồ. MasstelOS chỉ có 13
thiết bị nên **chưa cần**; nhưng khi có driver thật, tách `src/dev/lcd/`, `src/dev/keypad/`
là hợp lý — không phải bây giờ.

**Không xác minh được:** file khai báo `struct driver` (tôi thử
`include/dev/driver.h` → HTTP 404). Không tuyên bố gì thêm về macro đăng ký của LK.

### 4.4 NuttX — registry = cây device node

`fs/driver/fs_registerdriver.c` (đọc trực tiếp): `register_driver_with_size(path, fops,
mode, priv, size)` giữ `inode_lock()`, `inode_reserve(path, ...)` rồi gắn `fops`.
Docs `device_nodes.html` (đọc trực tiếp): *"The device node IS the driver registry… the
existence of the device node means that the device has been initialized, registered, and is
ready for use"*.

Thứ tự khởi tạo (docs `board.html`, đọc trực tiếp): `<arch>_board_initialize()` (rất sớm,
chưa có heap) → `up_initialize()` (đã có OS service) → `board_early_initialize()` →
`board_late_initialize()` → `board_app_initialize()` (ứng dụng/bảng ngoại vi).
`drivers/drivers_initialize.c` đăng ký theo `#ifdef CONFIG_*` — chỉ driver được bật mới tồn tại.

**Bài học 1 — đăng ký là nguồn sự thật duy nhất.** Không có bảng thứ hai song song.
MasstelOS phải giữ đúng: `mos_hw_register()` **là** registry, không có mảng const riêng mà
`mos_cap_*` đọc.

**Bài học 2 — ba mốc khởi tạo là đủ.** Xem §12.

**Không dùng:** VFS + inode + file_operations. MasstelOS không có filesystem, và thêm VFS
chỉ để "giống NuttX" là thay đổi kiến trúc không có lợi ích.

### 4.5 FreeRTOS — không có device model

FreeRTOS kernel chỉ có task/queue/semaphore/timer; không có registry thiết bị. (Trang
license MIT đọc trực tiếp; **không** đọc source.) Vì vậy FreeRTOS không đóng góp gì cho
HDCM — chỉ đóng góp ý tưởng "kernel không nên biết thiết bị", đúng với việc `mos_platform`
hiện tại không biết gì về LCD.

---

## 5. FIRMWARE SOURCE RESEARCH

### 5.1 HMD Open Source — sự thật khó chịu

Đọc trực tiếp `https://www.hmd.com/en_int/opensource`:

- Trang liệt kê gói cho nhiều máy: HMD Skyline/Pulse/Fusion, Nokia XR21/X30/C12/C31/G42…
  — toàn bộ là **smartphone Android**, gói `.tar/.tar.bz2` là kernel source theo GPL.
- Dòng **"Nokia 215 4G"** xuất hiện, nhưng gói duy nhất là **`vcard.tar`**
  (`nokiaphones-opensource.azureedge.net/download/libraries/vcard.tar`) — một **thư viện
  vCard**, dùng chung cho cả Nokia 225 4G và 220 4G.
- Trang cũng có "HMD Asha 305" — máy thời S30, nhưng tôi **không mở gói** nên không xác
  nhận nội dung.

**Kết luận:** HMD **không** phát hành kernel/BSP cho TA-1272. Không có "source firmware
Nokia 215 4G" để đọc. Mọi driver vẫn phải reverse-engineer từ dump — xác nhận lại blocker
U-1…U-13 của tài liệu thiết kế.

### 5.2 HMD-OSS-Archive, Nokia Firmware Cooker

Không truy cập trong đợt này (repo archive và Google Code archive). Không có tuyên bố nào.
Nếu cần, bước tiếp theo là mở archive và **chỉ** ghi nhận model/phiên bản/license từng gói —
không suy ra tương thích TA-1272.

### 5.3 Nguyên tắc provenance đã áp dụng

Bảng dưới là **tất cả** những gì được phép nói về firmware TA-1272 sau nghiên cứu này:

| Câu hỏi | Trả lời | Nguồn |
|---|---|---|
| Có kernel source TA-1272 công khai? | **Không** | hmd.com opensource (đọc trực tiếp) |
| Có BSP/driver source? | **Không** | như trên |
| Có tài liệu SDK MRE công khai? | Có header `vm_*` (bản cộng đồng) | gtrxAC/mre-makefile `sdk/include/vmio.h` |
| Header đó dùng lại được? | **Không chắc** — license header chưa xác minh | §10 |
| Suy ra được địa chỉ LCD/keypad? | **Không** | không nguồn nào đề cập |

---

## 6. J2ME RESEARCH

> **Quyết định dự án (sau Phase 1): J2ME ĐÃ BỊ BỎ KHỎI PHẠM VI.** Game của MasstelOS là native 2D
> trên `mos_game`. Mục này giữ nguyên làm hồ sơ kỹ thuật cho tình huống quyết định đó được xem lại;
> nó **không** còn là kế hoạch triển khai. Ngân sách RAM 6–8 MB cho heap Java trong
> `HARDWARE_DETECTION_DESIGN.md` §10.3b vì thế cũng hết hiệu lực.

### 6.1 phoneME (CLDC HotSpot)

Đọc trực tiếp: `licensing_page.html` (đa số **GPLv2**, một số binary component theo Binary
License, có Assembly Exception), `downloads_page.html` (MR4 = CLDC 2.2 / MIDP 2.2 source).
Đọc thứ cấp: whitepaper CLDC HotSpot — **32-bit VM**, compact object layout, accurate
**generational mark-sweep-compact** GC, interpreter viết bằng assembly + adaptive
compilation, ROMizer.

**So với Flint:** cùng triết lý 32-bit (Flint giữ `uint32_t` cho `FieldValue`/`NativeMethod`
— `docs/J2ME.md:112-113`), nhưng phoneME có **ROMizer** (đóng băng class vào ROM, giảm RAM
và thời gian load) — thứ Flint không có và **không cần** vì MasstelOS có thể đọc class từ
flash mỗi lần boot (chậm hơn nhưng đơn giản hơn).

**License:** GPLv2 ⇒ **không thể** chép code phoneME vào MasstelOS trừ khi cả dự án chấp
nhận GPLv2. Đây là lý do Flint (MIT, theo `docs/J2ME.md:3-6`) là lựa chọn đúng.

### 6.2 SquirrelJME

Đọc trực tiếp `design.mkd`: GC là **reference counting + sweeping khi hết bộ nhớ**; chu
trình (A↔B) **không được giải phóng** trừ khi một chiều là weak reference. Mỗi object có
**hai** counter (strong/weak). Runtime viết **bằng Java**, native access qua một lớp trừu
tượng duy nhất; license **MPL-2.0** (`license.mkd`).

**Đánh giá cho MasstelOS:** refcount *hấp dẫn* vì dừng ngắn, phù hợp game 2D. Nhưng game
J2ME cổ điển tạo **chu trình** rất nhiều (sprite ↔ layer ↔ manager). Refcount sẽ **rò rỉ**
đúng ở nơi tệ nhất → sau vài phút chơi sẽ hết heap. **Không dùng.**

### 6.3 Flint — số liệu thật (đọc trực tiếp trong repo)

| Hạng mục | Giá trị | Bằng chứng |
|---|---|---|
| Arena | 256 × 128 KB = **32 MB** cửa sổ địa chỉ | `j2me/src/flint_system_host.cpp:57-58` |
| Chunk | 128 KB, chỉ cấp khi `size == ARENA_CHUNK` | cùng file, `mallocPages()` |
| Cửa sổ tra page table | 512 chunk × 128 KB = **64 MB** | comment cùng file `:54-56` |
| Stack mặc định / thread | **1 MB** (`DEFAULT_STACK_SIZE`) | `j2me/flint/vm/inc/flint_default_conf.h:19-20` |
| Mark stack | **8.192** entry | `j2me/flint/vm/inc/flint.h:50` |
| `memoryInfo()` | hằng số **64 MB / 32 MB** | `flint_system_host.cpp:97-101` |
| Class loader | đọc class từ jar, seek trong file (nên phải repack stored) | `docs/J2ME.md:69-71` |
| GC | **chưa đọc** — có `flint_heap.cpp`, chưa phân tích thuật toán | — |

Điểm cuối cùng rất quan trọng: **chưa ai trong phiên này đọc thuật toán GC của Flint.**
Không được tuyên bố Flint "có mark-sweep" hay "không có GC" cho tới khi đọc `flint_heap.cpp`.

---

## 7. FILESYSTEM RESEARCH

### 7.1 littlefs

Đọc trực tiếp `DESIGN.md` + `SPEC.html`:

- **Metadata pair** = hai block, mỗi block là **log append**; mỗi commit có *revision count*
  (32-bit, so sánh bằng sequence arithmetic) và **CRC-32** (poly `0x04c11db7`, init
  `0xffffffff`).
- Tag của entry kề nhau được **XOR** với nhau (bắt đầu `0xffffffff`) để duyệt được cả hai
  chiều mà không nhân đôi dung lượng tag.
- Cấu trúc dữ liệu **CObW** (copy-on-bounded-writes) — giảm lan truyền wear.
- **BA RAM là hằng số**: "all RAM usage is bounded… does not grow as the filesystem changes
  in size or number of files".
- License **BSD-3-Clause** (`LICENSE.md`).

### 7.2 FatFs

Chỉ đọc phần license trong `appnote.html`: **permissive**, yêu cầu giữ copyright notice,
"free from the code anyone else wrote". **Chưa đọc `ff.c`** nên không mô tả chi tiết cấu trúc
trong tài liệu này.

### 7.3 Áp dụng cho MasstelOS — bài học quan trọng nhất

Cả hai đều dạy cùng một điều: **ghi phải nguyên tử hoặc không ghi gì**. MasstelOS hiện có
`settings_write(blob, 29)` ghi thẳng, không CRC mạnh, không hai slot
(`mos_settings.c:111-138` dùng checksum cộng 8-bit; `arm_main.c:104-105` còn `MOS_NULL`).
Khi làm backend thật, hai lựa chọn:

| Lựa chọn | Chi phí | Đánh giá |
|---|---|---|
| Viết lại 100% theo littlefs | +8…20 KB flash, + hàng tuần công | **Quá mức** cho nhu cầu: MasstelOS chỉ cần lưu 29 byte + đọc jar |
| **Mượn ý tưởng**: 2 slot A/B + CRC-32 + seq number | ~120 B code, 64 B flash | **Đúng** — đã đề xuất trong `ARCHITECTURE_AUDIT.md` §6.4 |

Không copy code littlefs (dù BSD cho phép) vì nó kéo theo block device, allocator, wear
levelling — ba thứ MasstelOS chưa có driver.

---

## 8. GRAPHICS RESEARCH

### 8.1 LVGL

Đọc trực tiếp docs: `lv_display_create(hor_res, ver_res)`; mỗi display có **draw buffer**
và **flush callback**; input là `lv_indev_t` với `lv_indev_set_display()`, loại
`LV_INDEV_TYPE_KEYPAD` (không chỉ pointer). License MIT.

**Áp dụng:** mô hình display = (buffer, flush callback) **trùng khớp** với
`mos_fb` + `panel_present` (`mos_fb.h:15-19`, `mos_platform.h:43`). Nghĩa là MasstelOS
**đã** đúng kiến trúc; không cần LVGL.

**Không dùng LVGL** vì: (a) object tree + style + theme + animation ~ hàng trăm KB flash;
(b) MasstelOS vẽ trực tiếp bằng 5 hàm primitive (`mos_fb.h:21-34`) đủ cho S60 look;
(c) LVGL cần heap. Đây là ví dụ rõ của "pattern tốt, dependency không".

### 8.2 MRE graphics

Chưa đọc được `vmgraphics.h` (raw 404 trong phiên này). Theo wiki (thứ cấp): app vẽ trong
`VM_MSG_PAINT`, có 2D engine của firmware. Không có chi tiết API để so sánh — **không tuyên
bố thêm**.

### 8.3 Đối chiếu với framebuffer hiện tại

| Khía cạnh | MasstelOS | LVGL | Nhận xét |
|---|---|---|---|
| Đơn vị vẽ | `mos_fb` (pixel RGB565) | `lv_display_t` + draw buffer | cùng ý |
| Đẩy ra panel | `panel_present(px,w,h)` | flush callback | cùng ý |
| Input | `key_poll()` → `MOS_KEY_*` | `lv_indev_t`, `LV_INDEV_TYPE_KEYPAD` | LVGL có repeat/long-press |
| Bộ nhớ | 150 KB framebuffer cố định | buffer nhỏ + render từng phần | MasstelOS tốn hơn nhưng **đơn giản hơn**; 150 KB trên 64 MB là 0.2 % |
| Heap | không | có | MasstelOS thắng cho mục tiêu |

---

## 9. SOURCE COMPARISON

### A. Device management

| | Zephyr | U-Boot | LK | NuttX | **MasstelOS (đề xuất)** |
|---|---|---|---|---|---|
| Registry | mảng tĩnh `device` trong section | `udevice` + uclass (heap) | `dev/` theo lớp | **device node** trong VFS | mảng tĩnh 16 phần tử |
| "Ready" | `state->initialized` | `probe` xong | không có | node tồn tại | 8 trạng thái |
| Trạng thái lỗi | không (chỉ ready/không) | probe fail (không lưu) | không | không | `INITIALIZATION_FAILED`, `ERROR` + `reason` |
| Thiếu driver | không phân biệt | không phân biệt | không phân biệt | không phân biệt | **`DRIVER_MISSING`** |
| Có phần cứng không | không biểu diễn | FDT | build-time | Kconfig | **`UNAVAILABLE`** + bằng chứng âm |
| Chưa biết | — | — | — | — | **`UNKNOWN` (mặc định)** |
| Cấp phát động | có (option) | có (`calloc`) | có | có (`kmm_zalloc`) | **không** |
| Init order | 3 level + priority | `init_sequence` | `LK_INIT_HOOK` level | 5 hook board | 3 level (§12) |

### B. Nokia feature-phone application architecture

| | MRE | VXP | VXPEngine | **MasstelOS** |
|---|---|---|---|---|
| Loại | app platform (firmware MediaTek) | định dạng file (ELF+tags) | **chưa truy cập** | OS + launcher |
| Ngôn ngữ | C/C++ PIC ARM | — | — | C freestanding + J2ME |
| Lifecycle | `VM_MSG_*` | — | — | `mos_shell` screen + `g_need_redraw` |
| Graphics | 2D engine firmware | — | — | framebuffer RGB565 tự vẽ |
| Chạy trên TA-1272? | Có (firmware gốc) | Không (TA-1272 không có MRE) | — | Chưa (chưa có driver) |
| Dùng lại được gì | lifecycle, mã lỗi | không | — | — |

### C. Java ME

| | phoneME (CLDC HotSpot) | SquirrelJME | **Flint (trong MasstelOS)** |
|---|---|---|---|
| License | GPLv2 (+ binary license) | MPL-2.0 | MIT (`j2me/UPSTREAM_LICENSE.txt`) |
| Ngôn ngữ | C/C++ + asm | Java (runtime) + native layer | C++ |
| 32-bit | có | — | có (`docs/J2ME.md:112`) |
| GC | generational mark-sweep-compact | **refcount + sweep**, không xử lý chu trình | **chưa xác định** |
| ROMizer | có | — | không (đọc từ flash) |
| Heap | cấu hình theo thiết bị | allocator riêng | arena 128 KB chunk, cửa sổ 32 MB |
| Phù hợp MasstelOS | không (GPL) | không (chu trình) | **đã dùng** |

### D. Storage

| | littlefs | FatFs | **MasstelOS hiện tại** |
|---|---|---|---|
| License | BSD-3 | permissive | (29-byte blob, chưa có backend thật) |
| Nguyên tử | metadata pair + CRC-32 | phụ thuộc `disk_write` | **không** (checksum cộng 8-bit) |
| RAM | bounded, hằng số | work area/volume | 29 B blob |
| Wear level | có | không | không |
| Chỗ đứng | quá mức cho 29 B | cần khi có thẻ SD | 2 slot + CRC-16/32 là đủ |

### E. Graphics

| | LVGL | MRE API | **MasstelOS** |
|---|---|---|---|
| License | MIT | proprietary header | MIT (repo thuần) |
| Buffer | draw buffer (nhỏ) | do firmware | 150 KB framebuffer |
| Flush | callback | `VM_MSG_PAINT` | `panel_present()` |
| Input | indev (pointer/keypad/encoder) | key events 4 loại | `key_poll()`, mã phím |
| Chi phí | ~hàng trăm KB | — | ~2 KB code + 150 KB RAM |

---

## 10. LICENSE REVIEW

Tên License của MasstelOS: **chưa có file `LICENSE` ở root repo** (kiểm tra `ls` ở gốc:
không có). Điều này có nghĩa **không được giả định** bất kỳ giấy phép nào khi trộn code.

| Nguồn | License | Chép code vào MasstelOS? | Ghi chú |
|---|---|---|---|
| Zephyr | Apache-2.0 | Được, nếu giữ NOTICE + ghi thay đổi | Nhưng **không cần** chép — chỉ mượn pattern |
| U-Boot | **GPL-2.0** | **Không** (trừ khi cả dự án thành GPL) | Chỉ mượn ý tưởng bind/probe |
| LK | MIT | Được | Không cần |
| FreeRTOS | MIT | Được | Không áp dụng |
| NuttX | Apache-2.0 | Được | Không cần |
| littlefs | BSD-3 | Được (giữ copyright + không dùng tên Arm quảng cáo) | Cân nhắc lại: có nên dùng thật khi có NAND driver? |
| FatFs | permissive, giữ notice | Được | Dùng khi có SD |
| LVGL | MIT | Được | Không nên (kích thước) |
| phoneME | **GPLv2** + binary license | **Không** | Chỉ đọc để hiểu kiến trúc |
| SquirrelJME | MPL-2.0 | Được *theo file* (MPL là per-file copyleft) | Nhưng GC không phù hợp ⇒ không dùng |
| Flint | MIT (upstream) | **Đã dùng** — giữ `j2me/UPSTREAM_LICENSE.txt` | Đang đúng |
| MRE SDK header (`vmio.h` từ gtrxAC) | **chưa xác minh** | **Không**, cho tới khi xác minh | Rủi ro: header gốc MediaTek proprietary |
| RDZDX repos | **chưa xác minh** | Không | — |
| HMD opensource tarball | GPL cho phần kernel Android | Không liên quan TA-1272 | — |

Nguyên tắc đã dùng trong tài liệu này: **không có dòng code nào được chép.** Tất cả là mô
tả pattern + đối chiếu. Vì vậy tranh chấp license hiện tại = 0.

---

## 11. TA-1272 VERIFICATION MATRIX

Cột "Nguồn" chỉ ghi cái thực sự có. **Không có gói source firmware nào cho TA-1272.**

| Hạng mục | Phân loại | Nguồn / model | Ghi chú |
|---|---|---|---|
| Model / tên thương mại | **VERIFIED** | GSMArena "Nokia 215 4G (2020), TA-1272" | trong `docs/hardware/MASSTELOS_HARDWARE_REPORT.md` §2.1 |
| SoC | **PARTIALLY VERIFIED** | Unisoc UMS9117 (tài liệu công khai, không phải Nokia) | chưa đọc chip ID trên máy |
| CPU | **PARTIALLY VERIFIED** | Cortex-A7 ~1 GHz (tài liệu) | chưa đo |
| RAM | **PARTIALLY VERIFIED** | 64 MB LPDDR2 (tài liệu) | chưa đo dung lượng khả dụng |
| NAND | **PARTIALLY VERIFIED** | 128 MB (tài liệu) | layout chưa biết |
| LCD controller | **UNVERIFIED** | — | GC9305 chỉ đúng cho **TA-1278**; **không áp dụng** |
| LCD interface | **UNVERIFIED** | — | chưa biết SPI hay bus riêng |
| Keypad matrix | **UNVERIFIED** | — | chưa có pinmap |
| Backlight | **UNVERIFIED** | — | chưa biết PWM/register |
| UART | **UNVERIFIED** | — | base chưa biết |
| RTC | **UNVERIFIED** | — | chưa biết chip riêng hay SoC counter |
| Battery ADC | **UNVERIFIED** | — | chưa biết kênh/ngưỡng |
| Audio | **UNVERIFIED** | — | chưa biết amp/I2S |
| Bluetooth | **PARTIALLY VERIFIED** | BT 5.0 (tài liệu) | firmware/stack chưa biết |
| Storage controller | **UNVERIFIED** | — | chưa biết NAND/SD controller |
| Kernel source | **UNKNOWN / KHÔNG TỒN TẠI CÔNG KHAI** | hmd.com chỉ có `vcard.tar` cho "Nokia 215 4G" | đọc trực tiếp |

Phân biệt model (để không lặp lại lỗi cũ): **TA-1272** (2020, mục tiêu) ≠ **TA-1278**
(fpdoom, GC9305) ≠ **TA-1281/1284/1264** ≠ **Nokia 225 4G** (nơi mrecp được test — chỉ
chứng minh *phương pháp* VXP, không chứng minh phần cứng) ≠ **Nokia 235** (nơi chuỗi boot
được mở — chỉ chứng minh *phương pháp*).

---

## 12. RECOMMENDED MASSTELOS ARCHITECTURE

Bổ sung so với `HARDWARE_DETECTION_DESIGN.md` (đã áp dụng vào file đó):

### 12.1 Ba mốc khởi tạo (học từ NuttX, Zephyr)

```
mos_board_early()     /* trước registry: chỉ dữ liệu const, không driver       */
      ↓
mos_hw_init(board)    /* dựng registry, chạy init theo 3 level                */
      ↓
mos_board_late()      /* sau registry: dịch vụ cần capability (settings, UI)  */
```

Thay cho thứ tự ngầm trong `kmain()` hôm nay (`arm_main.c:145-180`): hiện tại framebuffer,
image parse và shell init nằm lẫn nhau, thêm driver sẽ khó biết cái nào trước.

Ba level trong `mos_hw_init()` (một `u8` mỗi thiết bị, 0 B phát sinh ngoài struct):

| Level | Dùng cho | Ví dụ |
|---|---|---|
| `MOS_HW_LEVEL_CORE` (0) | không phụ thuộc gì | TIMER, RNG |
| `MOS_HW_LEVEL_BUS` (1) | cần bus/clock đã có | LCD, NAND, SDCARD, KEYPAD |
| `MOS_HW_LEVEL_SERVICE` (2) | cần thiết bị khác sẵn sàng | AUDIO (cần bus + amp), BT (cần UART) |

### 12.2 Lifecycle kiểu MRE cho launcher (Phase 3, tuỳ chọn)

`mos_shell` hiện dùng `g_need_redraw` toàn cục (`arm_main.c:31`). Có thể thay bằng
`mos_ui_msg(screen, MOS_MSG_PAINT|ACTIVE|INACTIVE)` — nhỏ, không cấp phát, và làm
suspend/resume (khi có điện thoại gọi đến hoặc hết pin) dễ hơn nhiều.

### 12.3 Bảng capability vẫn giữ nguyên 12 mục

Nghiên cứu không tìm ra capability nào cần thêm. Không thêm FS/VFS/RTC-alarm chỉ vì hệ khác có.

---

## 13. RISKS AND UNKNOWNS

| ID | Rủi ro | Vì sao thực tế | Giảm thiểu |
|---|---|---|---|
| X-1 | Chép code GPL (U-Boot, phoneME) vào repo chưa có LICENSE | Repo **không có** file LICENSE ⇒ không thể giả định tương thích | Chỉ mượn pattern; nếu muốn chép, phải chọn license dự án trước |
| X-2 | Nhầm MRE API thành driver | MRE có `vm_graphic_*` nghe như driver màn hình | Quy tắc: MRE/MasstelOS là app platform, không phải HAL |
| X-3 | Port `memoryInfo()` hằng số 64/32 MB | `flint_system_host.cpp:97-101` | Thay bằng số đo; nếu chưa đo ⇒ trả 0/0 và capability `UNKNOWN` |
| X-4 | `DEFAULT_STACK_SIZE` 1 MB × nhiều thread | `flint_default_conf.h:19-20` | Đặt lại ≤ 128–256 KB/thread trên máy, đo lại |
| X-5 | Arena 32 MB bị hiểu là "cần 32 MB RAM" | `ARENA_CHUNKS 256` | Giới hạn **số chunk** cấp được, không cắt cửa sổ |
| X-6 | Chép VFS/NuttX để "cho giống" | NuttX có VFS, MasstelOS không cần | Không làm |
| X-7 | Copy LVGL vì UI đẹp hơn | LVGL cần heap + hàng trăm KB | Không làm; giữ primitive hiện có |
| X-8 | Tin wiki là tài liệu chính thức | MRE wiki là cộng đồng | Mọi claim MRE trong tài liệu này ghi rõ "thứ cấp" |

Chưa biết (không đổi so với `HARDWARE_DETECTION_DESIGN.md` §13.2): U-1…U-13. Nghiên cứu
này **không** mở được thêm mục nào trong số đó, và **giảm** hy vọng có source công khai
cho TA-1272 (HMD chỉ có `vcard.tar`).

---

## 14. IMPLEMENTATION ROADMAP

Không thay đổi lộ trình 6 phase đã có; chỉ **chèn** phần học được từ nghiên cứu vào đúng
phase, theo thứ tự rẻ → đắt.

| Phase | Việc thêm từ nghiên cứu | File | Chi phí | Test |
|---|---|---|---|---|
| 1 | 3 level init (`MOS_HW_LEVEL_*`) + `-EALREADY`-style guard (Zephyr) | `mos_hw.h/.c` | 1 B/thiết bị, ~40 B code | init gọi 2 lần ⇒ lần 2 trả lỗi, không init lại |
| 1 | `mos_hw_reason` lấy ý từ `vm_file_error_t` (enum âm cụ thể) | `mos_hw.h` | 0 (đã có) | 2 lỗi khác nhau cho 2 `why` khác nhau |
| 2 | `mos_board_early()` / `mos_board_late()` (NuttX) | `board.h`, `arm_main.c` | ~20 B | thứ tự gọi đúng trong log ring |
| 2 | `mos_hw_register()` là registry duy nhất (NuttX "node IS registry") | `mos_hw.c` | 0 | không có mảng thứ hai trong `mos_cap.c` |
| 3 | `MOS_MSG_PAINT/ACTIVE/INACTIVE` cho shell (MRE) | `mos_shell.h/.c` | ~60 B | redraw đúng sau khi quay lại từ game |
| 4 | Thay `memoryInfo()` bằng số đo thật | `j2me/src/*` (khi port) | 0 | trả 0 khi chưa đo, `UNKNOWN` trong capability |
| 4 | Giảm `DEFAULT_STACK_SIZE` + giới hạn số chunk | `flint_default_conf.h` bản port | − RAM | chạy 5 game nặng, không OOM |
| 5 | Điền board table từ dump (không đổi) | `board_ta1272.c` | — | mỗi dòng có nguồn |
| 6 | Driver thật + `mos_hw_set_status` | `src/dev/*` | — | T1/T3 trên máy |

**Không làm, dù hấp dẫn:** VFS, uclass/`udevice`, LVGL, refcount GC, MRE runtime, ROMizer,
Flash filesystem đầy đủ.

---

## PHỤ LỤC — TỔNG KẾT MỘT TRANG

| Câu hỏi | Trả lời ngắn |
|---|---|
| Có source firmware TA-1272? | Không. HMD chỉ phát hành `vcard.tar` cho "Nokia 215 4G" |
| Có driver để chép? | Không một dòng |
| Học được gì nhiều nhất? | Tách *mô tả / trạng thái / hành vi* (U-Boot), registry là nguồn duy nhất (NuttX), cờ ready tập trung (Zephyr), lifecycle message (MRE) |
| Bài học phải từ chối? | VFS, uclass, LVGL, refcount GC, GPL code, MRE runtime |
| Phát hiện mới quan trọng? | `memoryInfo()` trả hằng số 64/32 MB; `DEFAULT_STACK_SIZE` 1 MB; arena 32 MB là cửa sổ chứ không phải mức dùng |
| Việc tiếp theo | Phase 1: `mos_hw.h/.c` + 3 level init + test 462 → 470+ |
