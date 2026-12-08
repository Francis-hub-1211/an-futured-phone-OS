# MASSTELOS — KIỂM TOÁN KIẾN TRÚC & CHUẨN BỊ PHÁT HIỆN PHẦN CỨNG

| | |
|---|---|
| Phiên bản | 1.0 |
| Ngày | 2026-12-08 |
| Phạm vi | Toàn bộ `src/`, `docs/`, `build.sh`, `tests/` tại commit `cbaa165` |
| Trạng thái | **Chỉ đọc và thiết kế. Không sửa một dòng code nào.** |
| Bằng chứng | Mọi kết luận dưới đây dẫn `file:line` trong repo, hoặc ghi rõ **[CHƯA XÁC MINH]** |

> **Quy ước bằng chứng**
> - **[ĐÃ KIỂM]** — đọc trực tiếp trong mã nguồn / chạy được trên máy này, có `file:line`.
> - **[CHƯA XÁC MINH]** — không có bằng chứng trong repo, không được dùng làm cơ sở thiết kế.
>
> **Không có nội dung nào trong tài liệu này là kết quả đo trên TA-1272.**
> Host test chứng minh logic chạy đúng trên PC; nó **không** chứng minh bất kỳ ngoại vi thật nào hoạt động.

---

## 0. TÓM TẮT ĐIỀU HÀNH

1. Hệ thống hiện tại **không có tầng phát hiện phần cứng nào**. "Khả năng" của nền tảng được biểu diễn bằng một quy ước duy nhất: *con trỏ hook trong `mos_platform` khác `MOS_NULL` hay không* (`src/include/mos_platform.h:39-59`). Quy ước này gộp chung bốn tình huống khác nhau — không có thiết bị, có thiết bị nhưng thiếu driver, driver có nhưng init lỗi, và đang chạy tốt — thành hai giá trị. Đây là **nợ kiến trúc lớn nhất** và là lý do chính phải làm Hardware Detection Manager trước khi viết bất kỳ driver nào.

2. Settings **không** hỏi phần cứng. Nó dùng một bảng cờ biên dịch cứng: DISPLAY `item < 7`, SYSTEM luôn `1`, còn lại `0` (`src/core/mos_settings.c:285-298`). Vì vậy SOUND/STORAGE/SECURITY hiện N/A **không phải** vì "đã dò và thấy không có", mà vì hằng số trong code. Khi có driver thật, bảng này sẽ phải sửa bằng tay cho từng máy — không mở rộng được.

3. ARM lưu Settings bằng RAM vì **cả hai hook đều là `MOS_NULL`** (`src/platform/arm/arm_main.c:104-105`), không phải vì thiếu cờ cấu hình. `mos_settings_load/save` trả `0` ngay từ dòng đầu (`src/core/mos_settings.c:208-217`, `221-230`). UI hiển thị `RAM ONLY` đúng như thiết kế (`mos_settings.c:386`) — đây là hành vi trung thực, không phải bug.

4. Blob 29 byte hiện tại **không có khả năng tiến hoá**: magic + `version == 1` được kiểm tra tuyệt đối, không có trường độ dài, không có số thứ tự, checksum 8-bit, và decode là "được ăn cả, ngã về không" (`mos_settings.c:140-197`). **Không được đổi định dạng này trong đợt audit.** Mọi thay đổi định dạng phải đi kèm đường migrate hai chiều — thiết kế ở §6.

5. Các nhóm SOUND / STORAGE / SECURITY / BRIGHTNESS / SCREEN TIMEOUT **không thể mở bằng UI**. Chúng cần hook nền tảng chưa tồn tại: backlight, idle timer, audio, block device, secure store. Không có hook nào trong số này trong `mos_platform` hôm nay.

6. **Chưa có bất kỳ bằng chứng nào** về phần cứng thật của TA-1272 ngoài tài liệu công khai đã dẫn trong `docs/hardware/MASSTELOS_HARDWARE_REPORT.md`. Không có dump, không có ảnh chụp bus, không có log `spd_dump`. Mọi địa chỉ thanh ghi trong repo đều **không tồn tại** (đúng chủ trương), và phải tiếp tục như vậy.

---

## 1. KIẾN TRÚC HIỆN TẠI

### 1.1 Sơ đồ tầng (theo mã nguồn thật)

```
┌──────────────────────────────────────────────────────────────┐
│ shell        src/ui/shell.c        HOME · APPS · GAMES ·       │
│                                    CLOCK · SETTINGS · CALC …  │
├──────────────────────────────────────────────────────────────┤
│ apps         src/ui/settings.c  src/ui/apps.c  src/ui/launcher│
│              (settings 3 tầng)  (calc/cal/timer/conv)  (grid) │
├──────────────────────────────────────────────────────────────┤
│ services     src/core/mos_settings.c   ← model + blob + bảng item
│              src/jvm/{classfile,vm,natives,game}.c            │
├──────────────────────────────────────────────────────────────┤
│ draw         src/ui/fb.c  font5x7.c  image.c                  │
├──────────────────────────────────────────────────────────────┤
│ HAL          src/include/mos_platform.h  (7 con trỏ hàm)       │
│              ▲                 ▲                  ▲            │
│      platform/host    platform/win32      platform/arm        │
│      (PC, file)       (cửa sổ GDI)         (stub, RAM)        │
└──────────────────────────────────────────────────────────────┘
```

Đây là kiến trúc **một tầng HAL phẳng**: mọi ngoại vi đi qua đúng một struct, không có bus abstraction, không có device model, không có registry. Điều này rất tốt cho giai đoạn hiện tại (UI và VM giống byte-for-byte giữa PC và ARM), nhưng nó là **trần** cho mọi thứ tiếp theo.

### 1.2 `mos_platform` — bề mặt phần cứng duy nhất

`src/include/mos_platform.h:39-59`:

| Hook | Ý nghĩa | ARM hôm nay | Hệ quả |
|---|---|---|---|
| `uart_write` | sink log | ring RAM 4 KB (`arm_main.c:62-70`) | log chỉ đọc được bằng debugger |
| `panel_present` | đẩy frame RGB565 | **rỗng** (`arm_main.c:72-78`) | panel tối |
| `key_poll` | lấy phím | queue RAM, `arm_key_push()` cho ISR tương lai (`arm_main.c:43-60`) | không có input thật |
| `millis` | thời gian monotonic | **đếm vòng lặp** (`arm_main.c:80-85`) | xem §8, rủi ro R-2 |
| `halt` | dừng khẩn cấp | `wfi` loop (`arm_main.c:87-92`) | OK |
| `settings_read` | đọc blob | `MOS_NULL` (`arm_main.c:104`) | RAM only |
| `settings_write` | ghi blob | `MOS_NULL` (`arm_main.c:105`) | RAM only |

**Không có** hook cho: đèn nền, RTC, pin, âm thanh, Bluetooth, block device, camera, nhiệt độ, USB. Đây là danh sách đóng, không phải "chưa grep thấy".

### 1.3 Cách "khả năng" đang được kiểm tra (de-facto capability)

Toàn bộ tree dùng đúng một mẫu: `con_trỏ != MOS_NULL`.

| Vị trí | Câu hỏi thực sự được hỏi |
|---|---|
| `src/core/mos_settings.c:201-202` | có cả read+write ⇒ `mos_settings_persistent()` |
| `src/core/mos_settings.c:208` | có read ⇒ thử load |
| `src/core/mos_log.c:9` | có uart ⇒ ghi log |
| `src/jvm/natives.c:64` | có millis ⇒ `ticks()` |
| `src/jvm/natives.c:72` | có key_poll ⇒ `key()` |
| `src/jvm/natives.c:87` | có panel ⇒ `present()` |
| `src/ui/shell.c:97` | có millis ⇒ đồng hồ bấm giây |
| `src/platform/arm/arm_main.c:112,140` | có panel ⇒ present |

**Vấn đề cốt lõi:** `panel_present == MOS_NULL` hôm nay có nghĩa "chưa viết driver", **không** có nghĩa "máy không có màn hình". Mọi chỗ đọc theo mẫu này đang ngầm trả lời sai câu hỏi. Chính yêu cầu "không được báo NOT_PRESENT chỉ vì chưa có driver" là để chặn kiểu nhầm này lan sang UI và log chẩn đoán.

### 1.4 Đường build (đã kiểm)

`build.sh`:

| Đích | Nguồn | Ghi chú |
|---|---|---|
| `build/moshost` | `COMMON` + `host_main.c` | chạy headless, xuất PPM |
| `build/mostest` | `COMMON` + `tests/test_main.c` | **462 checks** |
| `build/mosemu.exe` | `COMMON` + `win32_main.c` + Flint J2ME | chỉ Windows, cần `.tools/mingw32` |
| `build/masstelos.elf/.bin/.dhtb` | `COMMON` + `arm_main.c` + `start_arm.S` | `-target arm-freestanding-eabi -nostdlib` |

`COMMON` (build.sh) **không** chứa `j2me/src` và **không** chứa `j2me/flint`. Nghĩa là: J2ME hoàn toàn không tồn tại trong ảnh ARM. `board.Audio`/`board.Lcd` chỉ là lớp Java của bản PC.

### 1.5 Kiểm chứng đã chạy trong đợt audit này

```
$ python -m ziglang cc ... tests/test_main.c -o build/mostest && ./build/mostest
MasstelOS host tests
462 checks, 0 failure(s)
```

Số liệu khớp `README.md` và `HANDOFF.md`. **Đây là toàn bộ mức độ kiểm chứng hiện có** — không có test nào chạm phần cứng, và không thể có, vì repo không có driver thật.

---

## 2. MODULE ĐÃ HOẠT ĐỘNG (có bằng chứng)

| Module | File | Mức hoạt động | Chạy trên |
|---|---|---|---|
| Framebuffer RGB565 + clip | `src/ui/fb.c` | đầy đủ primitive, test phủ | host + ARM (cùng code) |
| Font 5×7 | `src/ui/font5x7.c` | 59 glyph | host + ARM |
| Pack BE565 cho panel | `src/ui/fb.c` (`mos_fb_to_be565`) | có test, chưa dùng trên ARM | host |
| Launcher grid S60 | `src/ui/launcher.c` | điều hướng, cuộn cột, palette | host + ARM |
| Shell + 4 app phụ | `src/ui/shell.c`, `apps.c` | home/menu/clock/calc/cal/timer/conv | host + ARM |
| Settings UI 3 tầng | `src/ui/settings.c` | nhóm → item → editor, modal, reset | host + ARM |
| Settings model | `src/core/mos_settings.c` | default/palette/blob/bảng item | host + ARM |
| Settings persist (file) | `host_main.c:78-105`, `win32_main.c:401-430` | đọc/ghi file 29 B | **chỉ PC** |
| Class parser | `src/jvm/classfile.c` | bounds-checked, CP 45–69 | host + ARM |
| Bytecode interpreter | `src/jvm/vm.c` | int/static, 24 frame | host + ARM |
| Natives `mos/native` | `src/jvm/natives.c` | 9 hàm | host + ARM (nhưng panel rỗng) |
| Image format `MOSIMG01` | `src/ui/image.c` | parse + validate size | host + ARM |
| Log / printf freestanding | `src/core/mos_*.c` | không libc | host + ARM |
| J2ME (Flint + MIDP) | `j2me/**` | chạy .jar thật | **chỉ PC (i686)** |

**Điểm quan trọng về "đã hoạt động":** mọi dòng ghi "host + ARM" ở trên nghĩa là *cùng một mã nguồn được biên dịch cho cả hai*, không có nghĩa là đã chạy trên máy thật. Ảnh ARM biên dịch và link được, nhưng chưa ai nạp lên TA-1272.

---

## 3. MODULE CHƯA HOÀN THIỆN

| # | Thiếu gì | Bằng chứng | Chặn cái gì |
|---|---|---|---|
| M-1 | **Device model / phát hiện phần cứng** | không tồn tại trong `src/` | mọi thứ ở §4, §5 |
| M-2 | **Capability API** | không tồn tại | Settings không mở được nhóm mới mà không sửa code |
| M-3 | Panel driver (SPI + init sequence) | `arm_main.c:72-78` rỗng | màn hình tối |
| M-4 | Keypad driver (matrix/EIC) | `arm_main.c:52-60` chỉ queue RAM | không bấm được |
| M-5 | UART driver | `arm_main.c:62-70` ring RAM | không debug được trên máy |
| M-6 | Timer thật | `arm_main.c:80-85` đếm vòng lặp | timeout, stopwatch, `ticks()` sai |
| M-7 | Backlight | không có hook | BRIGHTNESS, SCREEN TIMEOUT |
| M-8 | RTC | không có hook; `mos_shell_set_time` chỉ PC gọi (`host_main.c:184`, `win32_main.c:623`) | ARM luôn `--:--` |
| M-9 | Block device + filesystem | không có hook | STORAGE, settings bền, đọc game từ thẻ |
| M-10 | Audio (amp/DAC) | không có hook; `board.Audio` chỉ có ở bản Java PC | cả nhóm SOUND |
| M-11 | Battery/ADC | không có hook | chỉ báo pin |
| M-12 | Secure store + lock screen | không có | cả nhóm SECURITY |
| M-13 | J2ME trên ARM | `build.sh` không link `j2me/**` vào `ARMFLAGS` | không chạy .jar trên máy |
| M-14 | Storage backend cho Settings | `arm_main.c:104-105` | cài đặt mất khi tắt máy |
| M-15 | Firmware dump TA-1272 | không có trong repo | mọi driver (M-3…M-11) |

**Phân loại theo khả năng thực thi:**

- **Làm được ngay trên PC (không cần máy):** M-1, M-2, M-14 (phần logic + backend trừu tượng), cải tiến định dạng blob có migrate.
- **Cần dump TA-1272:** M-3, M-4, M-5, M-6, M-7, M-8, M-9, M-10, M-11.
- **Cần quyết định phạm vi:** M-12 (SECURITY), M-13 (J2ME/ARM — khối lượng lớn, xem `docs/J2ME.md`).

---

## 4. THIẾT KẾ HARDWARE DETECTION MANAGER

### 4.1 Mục tiêu thiết kế

1. **Một nguồn sự thật** cho trạng thái mọi thiết bị, dùng chung cho Settings, log, và driver.
2. **Không bao giờ** suy ra `NOT_PRESENT` từ việc thiếu driver.
3. Phân biệt được 8 trạng thái yêu cầu, kể cả lỗi sau khi đã chạy tốt (bus timeout).
4. Chạy được trên **cả ba** nền tảng: host (probe giả lập trong test), win32, ARM (probe thật khi có).
5. Không cấp phát động, không libc, không phụ thuộc địa chỉ thanh ghi khi chưa có dump.

### 4.2 Kiểu trạng thái

```c
/* src/include/mos_dev.h */
typedef enum {
    MOS_DEV_UNKNOWN = 0,   /* chưa có phương tiện dò: KHÔNG phải "không có" */
    MOS_DEV_NOT_PRESENT,   /* dò được và kết luận vắng mặt, có bằng chứng phủ định */
    MOS_DEV_DETECTED,      /* dò thấy, đã nhận dạng, chưa bind driver (trung gian) */
    MOS_DEV_DRIVER_MISSING,/* dò thấy thiết bị nhưng không có driver phù hợp */
    MOS_DEV_INITIALIZING,  /* driver đang init (trung gian) */
    MOS_DEV_AVAILABLE,     /* init xong, dùng được */
    MOS_DEV_INIT_FAILED,   /* có driver, init trả lỗi */
    MOS_DEV_ERROR          /* lỗi runtime sau khi đã AVAILABLE */
} mos_dev_state;
```

Bảng chuyển trạng thái **hợp lệ** (mọi cạnh khác là lỗi lập trình, phải assert trong test):

```
                  ┌──────────┐
   khởi tạo ─────▶│ UNKNOWN  │
                  └────┬─────┘
        probe chưa có │  │ probe có, chạy xong
                      │  ├──────────────▶ NOT_PRESENT   (bằng chứng phủ định)
                      │  │
                      │  ├── thấy + có driver ──▶ DETECTED ──▶ INITIALIZING
                      │  │                                        │
                      │  └── thấy + không driver ──▶ DRIVER_MISSING
                      │                                           ├──▶ AVAILABLE
                      │                                           └──▶ INIT_FAILED
                      │
                      └── (giữ nguyên)                    AVAILABLE ──lỗi bus──▶ ERROR
                                                          ERROR ──reinit OK──▶ AVAILABLE
```

**Quy tắc bắt buộc (đưa vào test):**

- `NOT_PRESENT` chỉ được đặt bởi một `probe` đã trả về `MOS_PROBE_ABSENT`. Không có probe ⇒ `UNKNOWN`.
- `DRIVER_MISSING` **không** được làm UI hiển thị "không có phần cứng"; UI phải hiện "CẦN DRIVER".
- Chỉ `AVAILABLE` mới được coi là "dùng được" bởi `mos_cap_has()`.
- Không có đường tắt từ `UNKNOWN` sang `NOT_PRESENT` hay `AVAILABLE`.

### 4.3 Mô hình dữ liệu

```c
typedef enum {
    MOS_DEV_DISPLAY = 0, MOS_DEV_BACKLIGHT, MOS_DEV_KEYPAD,
    MOS_DEV_STORAGE_NAND, MOS_DEV_STORAGE_SDCARD,
    MOS_DEV_AUDIO_OUT, MOS_DEV_AUDIO_IN,
    MOS_DEV_BLUETOOTH, MOS_DEV_BATTERY, MOS_DEV_RTC,
    MOS_DEV_CAMERA, MOS_DEV_UART, MOS_DEV_USB,
    MOS_DEV_COUNT
} mos_dev_id;

typedef enum { MOS_PROBE_NONE = 0, MOS_PROBE_STATIC_BOARD, MOS_PROBE_BUS_ID, MOS_PROBE_FDT } mos_probe_kind;
typedef enum { MOS_PROBE_OK = 0, MOS_PROBE_ABSENT, MOS_PROBE_UNSUPPORTED } mos_probe_result;

typedef struct {
    /* Trả MOS_PROBE_ABSENT chỉ khi có bằng chứng phủ định (ví dụ ID đọc được
     * toàn 0xFF/0x00 trên bus đã biết, hoặc board table nói rõ vắng mặt). */
    mos_probe_result (*probe)(mos_dev_id id, u16 *vendor, u16 *device);
    int (*init)(mos_dev_id id);
} mos_dev_driver;

typedef struct {
    mos_dev_id id;
    const char *name;          /* "DISPLAY", "BACKLIGHT", … */
    mos_probe_kind probe;      /* MOS_PROBE_NONE ⇒ luôn UNKNOWN */
    mos_dev_state state;
    u16 vendor_id, device_id;  /* 0 khi chưa biết */
    const mos_dev_driver *drv;
    int last_error;            /* MOS_DEV_ERR_* */
} mos_dev;
```

Bảng thiết bị là **mảng tĩnh** (`static mos_dev g_devs[MOS_DEV_COUNT]`), khởi tạo toàn `UNKNOWN`, `probe = MOS_PROBE_NONE`. Không malloc, không chuỗi động — phù hợp `-nostdlib` và 64 MB RAM.

### 4.4 API

```c
void          mos_dev_init(void);                    /* điền tên, reset về UNKNOWN */
int           mos_dev_bind(mos_dev_id, const mos_dev_driver *);
mos_dev_state mos_dev_state_of(mos_dev_id);
const char   *mos_dev_state_name(mos_dev_state);     /* "AVAILABLE", "DRIVER_MISSING"… */
const char   *mos_dev_name(mos_dev_id);
int           mos_dev_init_all(void);                /* probe → bind → init theo thứ tự phụ thuộc */
void          mos_dev_fault(mos_dev_id, int err);    /* AVAILABLE → ERROR khi bus lỗi */
int           mos_dev_recover(mos_dev_id);           /* ERROR → INITIALIZING → AVAILABLE/INIT_FAILED */
int           mos_dev_count(void);
const mos_dev *mos_dev_at(int index);                /* cho màn hình chẩn đoán */
```

**Thứ tự init** (phụ thuộc thật, không phải thứ tự khai báo): `UART` (log sớm) → `DISPLAY` + `BACKLIGHT` (hiện được lỗi) → `KEYPAD` → `RTC` → `STORAGE_*` → `BATTERY` → `AUDIO` → `BLUETOOTH` → `CAMERA`. Nếu `DISPLAY` không `AVAILABLE`, mọi thông báo lỗi còn lại chỉ đi ra `uart_write` — hệ thống vẫn phải chạy tiếp, không panic.

**Với host/win32:** bind driver "PC" có `probe` trả `MOS_PROBE_OK` — nhưng phải **ghi rõ trong tên driver** (`"HOST-FILE"`, `"WIN32-GDI"`) để log không bao giờ bị đọc nhầm thành phần cứng thật. Đây là test double cho logic, không phải driver giả cho máy.

### 4.5 Điều gì xảy ra với code hiện tại

Không xoá, không viết lại. Chỉ **thay dần chỗ đọc con trỏ** bằng truy vấn trạng thái:

| Hiện tại | Sau này |
|---|---|
| `mos_plat->panel_present != MOS_NULL` | `mos_cap_has(MOS_CAP_DISPLAY_RGB565)` |
| `mos_settings_persistent()` | `mos_cap_has(MOS_CAP_SETTINGS_STORE)` |
| `mos_plat->millis != MOS_NULL` | `mos_cap_has(MOS_CAP_TIME_MONOTONIC)` |

Giai đoạn chuyển tiếp: `mos_cap_has()` được cài **bên trên** kiểm tra con trỏ cũ + trạng thái device, nên hành vi host không đổi và 462 test vẫn xanh. Không có bước nào phải sửa test cũ.

---

## 5. THIẾT KẾ CAPABILITY API

### 5.1 Nguyên tắc

- Capability là **câu hỏi của ứng dụng**, device là **câu trả lời của nền tảng**. Ứng dụng không được biết `mos_dev_id`.
- Capability **không** phải boolean. Ba giá trị tối thiểu: `AVAILABLE`, `UNAVAILABLE` (có bằng chứng), `UNKNOWN` (chưa biết). Thêm `BLOCKED` cho "có phần cứng nhưng thiếu driver" để UI nói đúng.
- Một capability có thể do nhiều device phục vụ; mapping là bảng tĩnh một chiều.

```c
typedef enum {
    MOS_CAP_AVAILABLE = 0, /* dùng được ngay */
    MOS_CAP_NO_DRIVER,     /* thiết bị có, driver chưa có */
    MOS_CAP_ABSENT,        /* đã dò: không có thiết bị */
    MOS_CAP_UNKNOWN        /* chưa dò được */
} mos_cap_state;
```

`MOS_CAP_UNKNOWN` là giá trị **mặc định** — đúng yêu cầu "không tự thêm khả năng chưa xác minh".

### 5.2 Danh mục capability (chỉ những gì đã có trong yêu cầu)

| Capability | Device nguồn | Hôm nay trên ARM |
|---|---|---|
| `MOS_CAP_DISPLAY_RGB565` | DISPLAY | UNKNOWN (probe chưa có) |
| `MOS_CAP_DISPLAY_PARTIAL_UPDATE` | DISPLAY | UNKNOWN |
| `MOS_CAP_BACKLIGHT_LEVEL` | BACKLIGHT | UNKNOWN |
| `MOS_CAP_KEYPAD_MATRIX` | KEYPAD | UNKNOWN |
| `MOS_CAP_TIME_MONOTONIC` | (timer) | UNKNOWN |
| `MOS_CAP_STORAGE_INTERNAL` | STORAGE_NAND | UNKNOWN |
| `MOS_CAP_STORAGE_REMOVABLE` | STORAGE_SDCARD | UNKNOWN |
| `MOS_CAP_STORAGE_CAPACITY` | STORAGE_* | UNKNOWN |
| `MOS_CAP_AUDIO_PLAYBACK` | AUDIO_OUT | UNKNOWN |
| `MOS_CAP_AUDIO_VOLUME` | AUDIO_OUT | UNKNOWN |
| `MOS_CAP_BT_PRESENT` | BLUETOOTH | UNKNOWN |
| `MOS_CAP_BATTERY_LEVEL` | BATTERY | UNKNOWN |
| `MOS_CAP_BATTERY_CHARGING` | BATTERY | UNKNOWN |
| `MOS_CAP_RTC_READ` / `MOS_CAP_RTC_WRITE` | RTC | UNKNOWN |
| `MOS_CAP_CAMERA_CAPTURE` | CAMERA | UNKNOWN (TA-1272 nhiều khả năng ABSENT — xem §7) |
| `MOS_CAP_SETTINGS_STORE` | STORAGE_* | UNKNOWN |

**Không** thêm capability cho: Wi-Fi, GPS, NFC, cảm ứng, gia tốc, đèn flash — không có trong yêu cầu và không có bằng chứng phần cứng.

### 5.3 Hình dạng API

```c
mos_cap_state mos_cap_query(mos_cap_id);
int           mos_cap_available(mos_cap_id);          /* == AVAILABLE */
const char   *mos_cap_state_text(mos_cap_state);      /* "OK" / "NO DRIVER" / "NONE" / "?" */

/* Truy vấn có tham số, chỉ hợp lệ khi capability AVAILABLE. */
typedef struct { int width, height, bpp, partial_update; } mos_cap_display;
typedef struct { u32 total_bytes, free_bytes, block_bytes; } mos_cap_storage;
typedef struct { int percent; int charging; } mos_cap_battery;

int mos_cap_get_display(mos_cap_display *out);
int mos_cap_get_storage(mos_cap_id which, mos_cap_storage *out);
int mos_cap_get_battery(mos_cap_battery *out);
```

Mọi hàm `get_*` trả `0` khi capability không `AVAILABLE` — không trả số 0 giả để UI vẽ "0%" hay "0 MB".

### 5.4 Ánh xạ sang Settings (thay bảng cứng)

Bảng cứng `mos_settings_item_supported()` (`mos_settings.c:285-298`) được thay bằng **bảng item → capability**, khai báo tĩnh cạnh bảng tên:

| Nhóm | Item | Capability cần |
|---|---|---|
| DISPLAY | WALLPAPER, THEME, FONT SIZE, CLOCK, DATE, HOUR FORMAT, SECONDS | không cần (thuần phần mềm) |
| DISPLAY | BRIGHTNESS | `BACKLIGHT_LEVEL` |
| DISPLAY | SCREEN TIMEOUT | `TIME_MONOTONIC` |
| SOUND | VOLUME / RING / NOTIFY / SILENT | `AUDIO_VOLUME` |
| SOUND | RINGTONE / NOTIFY SOUND | `AUDIO_PLAYBACK` |
| STORAGE | INTERNAL / AVAILABLE / USED | `STORAGE_INTERNAL` + `STORAGE_CAPACITY` |
| STORAGE | MEMORY CARD | `STORAGE_REMOVABLE` |
| SECURITY | DEVICE LOCK / PIN / AUTO LOCK | `SECURE_STORE` (chưa có trong danh mục ⇒ luôn `UNKNOWN`) |
| SYSTEM | SETTINGS STORE | `SETTINGS_STORE` |

Giá trị hiển thị phải phân biệt được ba trạng thái, không chỉ `N/A`:

| `mos_cap_state` | Chuỗi UI |
|---|---|
| `AVAILABLE` | giá trị thật |
| `NO_DRIVER` | `NO DRIVER` |
| `ABSENT` | `NOT PRESENT` |
| `UNKNOWN` | `?` |

Đây chính là chỗ sửa "không được báo NOT_PRESENT chỉ vì chưa có driver": `NO DRIVER` và `NOT PRESENT` là hai chuỗi khác nhau trên màn hình và trong log.

### 5.5 Kiểm thử capability trên host (không cần phần cứng)

Hoàn toàn làm được ngay, đúng mẫu `test_main.c` hiện tại (đã có platform giả):

- Device không bind driver → `UNKNOWN`, không phải `ABSENT`.
- Probe trả `ABSENT` → `NOT_PRESENT`; Settings hiện `NOT PRESENT`.
- Probe trả `OK`, không bind → `DRIVER_MISSING`; Settings hiện `NO DRIVER`.
- `init` trả lỗi → `INIT_FAILED`; `mos_cap_available()` = 0.
- `AVAILABLE` → `mos_cap_get_battery` trả số; `mos_dev_fault` → `ERROR`; `mos_dev_recover` → `AVAILABLE`.
- Chuyển trạng thái không hợp lệ bị từ chối (không có `UNKNOWN → AVAILABLE`).

Đây là **kiểm thử logic**, không phải bằng chứng phần cứng — phải ghi đúng như vậy trong commit message.

---

## 6. ĐÁNH GIÁ SETTINGS PERSISTENCE

### 6.1 Vì sao ARM đang lưu bằng RAM (nguyên nhân chính xác)

Chuỗi nhân quả, không suy đoán:

1. `src/platform/arm/arm_main.c:104-105` đặt `.settings_read = MOS_NULL, .settings_write = MOS_NULL`.
2. `mos_settings_persistent()` đòi **cả hai** khác `MOS_NULL` ⇒ trả `0` (`mos_settings.c:201-203`).
3. `mos_settings_load()` thấy `settings_read == MOS_NULL` ⇒ gọi `mos_settings_defaults()` rồi `return 0` (`mos_settings.c:207-210`).
4. `mos_settings_save()` thấy `settings_write == MOS_NULL` ⇒ `return 0` (`mos_settings.c:221-223`).
5. UI hiện `RAM ONLY` vì `persistent() == 0` (`mos_settings.c:386`).
6. Shell gọi save khi rời app nhưng kết quả bị bỏ qua (`shell.c:633-637`).

Không có lỗi ở đây. **Nguyên nhân duy nhất là thiếu driver flash/block device**, và driver đó bị chặn bởi M-15 (chưa có dump).

### 6.2 Các vấn đề của thiết kế hiện tại (kể cả khi đã có driver)

| # | Vấn đề | Bằng chứng | Hệ quả |
|---|---|---|---|
| S-1 | Ghi **vô điều kiện** mỗi lần rời Settings, kể cả khi không đổi gì | `shell.c:637` | mài flash vô ích; NAND page 2 KB một lần ghi |
| S-2 | **Không đọc lại để xác minh** sau khi ghi | `mos_settings.c:229` chỉ so độ dài | báo "đã lưu" dù nội dung hỏng |
| S-3 | **Không có atomicity**: một lần ghi duy nhất, không A/B | `mos_settings.c:219-230` | mất điện giữa lúc ghi ⇒ blob rác |
| S-4 | Decode **all-or-nothing**: một byte sai ⇒ mất toàn bộ | `mos_settings.c:145-166` | người dùng mất hết cấu hình vì 1 bit |
| S-5 | Checksum **8-bit** | `mos_settings.c:132-136` | 1/256 xác suất chấp nhận blob hỏng |
| S-6 | **Không có trường độ dài / số thứ tự** | blob 29 B cố định | không phân biệt "blob cũ" và "blob rác" |
| S-7 | Kiểm tra `version == 1` tuyệt đối, không nhánh migrate | `mos_settings.c:145` | firmware mới gặp blob lạ ⇒ mất cấu hình |
| S-8 | Lỗi đọc **không được báo** cho UI | `mos_settings.c:205-217` (`return 0`) | "SAVED" và "hỏng, dùng mặc định" nhìn giống nhau |
| S-9 | Không có đường **factory reset xoá cả store** | `settings.c:505` chỉ reset RAM rồi ghi đè khi thoát | store cũ có thể sống sót ngoài ý muốn |
| S-10 | Layer sai: `mos_settings.c` (core) gọi trực tiếp `mos_plat` | `mos_settings.c:205-230` | không thay được backend (file / NAND / SD) mà không sửa core |

S-1…S-3 ảnh hưởng trực tiếp đến tuổi thọ flash trên máy thật; S-4…S-8 ảnh hưởng đến niềm tin của người dùng ("máy tự đổi theme").

### 6.3 Thiết kế backend lưu trữ bền vững

Ba tầng, không tầng nào biết địa chỉ phần cứng:

```
mos_settings (model)                src/core/mos_settings.c
        │  encode/decode + status
        ▼
mos_store  (chọn slot, CRC, seq)    src/core/mos_store.c        ← MỚI
        │  read_slot / write_slot / erase_slot / sync
        ▼
mos_store_backend                   src/core/mos_store.h        ← MỚI (interface)
        ├── host_file   (host_main.c)      test + dev
        ├── win32_file  (win32_main.c)     emulator
        └── nand_region / sdcard_file      ARM, khi có dump
```

```c
typedef struct {
    const char *name;                                  /* "HOST-FILE", "NAND@?" */
    int  (*probe)(void);                               /* 0 nếu không dùng được */
    int  (*read)(int slot, u8 *dst, int cap);          /* >0 = bytes, 0 = trống, <0 = lỗi */
    int  (*write)(int slot, const u8 *src, int len);   /* == len khi OK */
    int  (*erase)(int slot);
    int  (*sync)(void);                                /* flush, 0 khi OK */
} mos_store_backend;
```

**Hai slot A/B + commit:** mỗi slot có header `{magic, ver, seq, len, crc16}`.

- Đọc: chọn slot có `seq` lớn hơn **và** CRC hợp lệ; nếu slot mới hỏng, dùng slot cũ (đây là điều S-3/S-4 cần).
- Ghi: ghi vào slot **không** phải slot đang dùng → `sync` → đọc lại verify → chỉ khi verify OK mới coi là commit (giải S-2, S-3).
- Xoá: `erase` cả hai slot là "factory reset" thật (giải S-9).
- Chỉ ghi khi `dirty` (so sánh với blob đã load bằng `memcmp`) — giải S-1, và phải sửa ở `shell.c:637`.

**Định dạng v2 — TLV (đề xuất, chưa triển khai):**

```
header (12 B): "MS2T" | ver=2 | flags | seq(u16) | len(u16) | crc16(u16) | reserved(u16)
records:      id(u8) | len(u8) | value[len]         … lặp
```

- Record lạ ⇒ **bỏ qua nhưng giữ nguyên byte** khi ghi lại (forward-compatible).
- Record thiếu ⇒ dùng default cho trường đó (partial recovery — giải S-4).
- CRC-16/CCITT thay checksum 8-bit (giải S-5).
- Có `seq` để phân biệt cũ/mới (giải S-6).

### 6.4 Tương thích khi thay đổi blob 29 byte

**Quy tắc: không sửa encoder v1.** Giữ nguyên `mos_settings_encode()` sinh đúng 29 byte như hôm nay — nó là định dạng "đã phát hành", và mọi test hiện có phụ thuộc nó.

Đường migrate, làm đúng thứ tự:

1. `mos_settings_decode()` (v1) **giữ nguyên** trong cây, đổi tên thành `mos_settings_decode_v1()` khi thêm v2 — chỉ đổi tên, không đổi hành vi.
2. Load: thử v2 (theo magic `MS2T`) → nếu không, thử v1 (`MSST`) → nếu không, defaults + `status = CORRUPT`.
3. Khi load được v1: **giữ nguyên blob v1 trên slot cũ**, chỉ ghi v2 vào slot kia khi người dùng thực sự đổi giá trị. Không migrate "nhân dịp khởi động" — tránh ghi flash mà người dùng không yêu cầu.
4. Sau khi v2 đã verify: slot v1 trở thành bản dự phòng; lần ghi tiếp theo mới ghi đè.
5. **Downgrade:** firmware cũ gặp blob v2 sẽ thấy magic sai ⇒ dùng defaults. Chấp nhận được **với điều kiện** slot v1 còn đó; nếu đã bị ghi đè thì phải nói rõ trong release note rằng hạ firmware sẽ mất cấu hình.

**Không được làm:** đổi nghĩa byte 4 thành "2" mà vẫn giữ 29 byte. Firmware cũ sẽ từ chối (đúng), nhưng firmware mới sẽ đọc blob cũ là hỏng và ghi đè — mất dữ liệu hai chiều. Đây là cái bẫy phải tránh.

### 6.5 Xử lý lỗi đọc/ghi (thay cho im lặng)

```c
typedef enum {
    MOS_SET_OK = 0,
    MOS_SET_EMPTY,      /* chưa từng lưu */
    MOS_SET_CORRUPT,    /* có dữ liệu nhưng không qua CRC */
    MOS_SET_IO_ERROR,   /* backend lỗi */
    MOS_SET_UNSUPPORTED /* không có backend */
} mos_settings_status;

mos_settings_status mos_settings_last_status(void);
```

Ánh xạ UI (SYSTEM → SETTINGS STORE):

| status | Chuỗi |
|---|---|
| `OK` + persistent | `SAVED` |
| `EMPTY` | `DEFAULT` |
| `CORRUPT` | `CORRUPT: DEFAULTS` |
| `IO_ERROR` | `SAVE FAILED` |
| `UNSUPPORTED` | `RAM ONLY` |

Và: **reset mặc định** phải là "xoá store + dùng defaults", không chỉ reset RAM (`settings.c:505`), nếu không lần khởi động sau blob cũ quay lại.

---

## 7. PHẦN CỨNG NOKIA TA-1272 — ĐÃ XÁC MINH / CHƯA XÁC MINH

Nguồn trong bảng là nguồn **thứ cấp** đã dẫn trong `docs/hardware/MASSTELOS_HARDWARE_REPORT.md`; không có mục nào là đo trên máy.

### 7.1 Đã xác minh (theo tài liệu công khai)

| Hạng mục | Giá trị | Trạng thái |
|---|---|---|
| Model | Nokia 215 4G (2020), biến thể TA-1272 | có nguồn (GSMArena/Wikipedia) |
| SoC | Unisoc UMS9117 (họ T117) | có nguồn |
| CPU | 1× Cortex-A7 @ ~1.0 GHz | có nguồn (datasheet tóm tắt) |
| RAM | 64 MB LPDDR2 (SIP) | có nguồn |
| Bộ nhớ trong | 128 MB SPI NAND | có nguồn |
| Màn hình | TFT 2.4", **240×320**, ~256K màu | có nguồn |
| Khe thẻ | microSDHC | có nguồn |
| Camera | **Không có** | có nguồn (GSMArena) |
| Wi-Fi / GPS | Không có | có nguồn |
| Bluetooth | BT 5.0 (theo GSMArena) | có nguồn — **nhưng không dùng được từ payload** (§7.4) |
| Pin | Li-Ion 1150 mAh, tháo rời | có nguồn |
| OS gốc | S30+ trên Mocor RTOS (ThreadX) | có nguồn |
| J2ME gốc | Không có runtime, không có installer | có nguồn (nhiều nguồn, xem report §5.2) |
| Chuỗi boot | BootROM → FDL1 @0x6200 → FDL2 @0x80100000 | có nguồn (spreadtrum_flash) |
| Secure Boot | Có, mọi tầng kiểm chữ ký | có nguồn; mở được trên Nokia 235 |
| Tiền lệ chạy code tự viết | fpdoom trên **TA-1278**, LCD **GC9305** | có nguồn — **khác model** |

### 7.2 Chưa xác minh (không được dùng làm cơ sở thiết kế)

| # | Hạng mục | Vì sao chưa biết | Cách lấy |
|---|---|---|---|
| U-1 | Chip ID/revision thực của TA-1272 (T107/T117/T127?) | chưa có log `spd_dump` | log nạp FDL1, `0x9818xxxx` |
| U-2 | **LCD controller** (GC9305 hay khác) | TA-1278 mới là GC9305 | `fptest` hoặc init sequence trong kernel dump |
| U-3 | **Keypad matrix / EIC / pinmap** | chưa có dump | `fphelper_t117` trên kernel dump |
| U-4 | Boot key của TA-1272 | chưa đo | thử tổ hợp; TA-1278 dùng phím mềm trái |
| U-5 | Phân vùng flash thật (boot0/boot1/kernel/user, offset, kích thước) | chưa dump | `read_flash` |
| U-6 | **Vùng trống an toàn để ghi settings** | chưa dump | đọc partition table + kiểm tra block trống |
| U-7 | Băng thông SPI LCD thực ⇒ FPS khả dụng | chưa đo | đo blit toàn khung |
| U-8 | **RAM thực còn trống** cho payload + framebuffer + JVM | chưa đo sau FDL2 | đo trên máy |
| U-9 | Đèn nền: điều khiển bằng gì (PWM? register? I2C?) | không có tài liệu | kernel dump, tìm PWM/backlight |
| U-10 | RTC: có chip riêng hay dùng counter trong SoC | không có tài liệu | kernel dump |
| U-11 | ADC pin, ngưỡng % pin, chân sạc | không có tài liệu | kernel dump |
| U-12 | Audio: amp, I2S/PCM, có loa ngoài không | không có tài liệu | kernel dump + đo |
| U-13 | SD card chạy được từ payload không (fpdoom có SD — trên TA-1278) | khác model | thử trên TA-1272 |
| U-14 | Sự khác nhau TA-1272 / TA-1281 / TA-1284 / TA-1264 | chưa có nguồn | tài liệu HMD, dump từng máy |

### 7.3 Phân biệt với các "Nokia 215" khác (bắt buộc, tránh lẫn)

| Máy | Năm | Nền tảng | Ghi chú cho audit |
|---|---|---|---|
| **Nokia 215 4G (TA-1272)** | 2020 | UMS9117 + S30+/Mocor | **mục tiêu của dự án** |
| Nokia 215 4G TA-1281 / TA-1284 / TA-1264 | 2020 | cùng họ, khác thị trường/SIM | **[CHƯA XÁC MINH]** không giả định chung firmware, chung pinmap |
| Nokia 215 4G (TA-1278) | 2020 | UMS9117, LCD GC9305 | nơi fpdoom chạy được — **không** phải TA-1272 |
| Nokia 215 4G (2024) / 2nd Edition | 2024–2026 | cùng họ chip, firmware mới hơn | **[CHƯA XÁC MINH]** khoá Secure Boot có thể khác |
| Nokia 215 (bản 2015, không 4G) | 2015 | thế hệ S30 MediaTek | **hoàn toàn khác**; mọi địa chỉ/tài liệu của máy này **không** áp dụng |
| Nokia 235 (TA-1614) | — | UMS9117 | nơi chuỗi boot được mở — dùng làm **phương pháp**, không phải địa chỉ |

Quy tắc: bất kỳ thông số nào lấy từ máy khác phải ghi rõ model nguồn trong comment code, và **không** được nâng thành hằng số biên dịch cho đến khi đo lại trên TA-1272.

### 7.4 Driver cần thiết và giao diện cần nghiên cứu

| Thiết bị | Driver cần | Giao diện cần biết | Chặn bởi |
|---|---|---|---|
| Display | SPI init sequence + window/fill + flush | controller ID, chân CS/DC/RST, tốc độ SPI, MADCTL | U-2 |
| Backlight | PWM/regulator set | kênh PWM, tần số, cực tính, dải % | U-9 |
| Keypad | matrix scan + debounce + ISR | hàng/cột, EIC, pinmap, keymap | U-3 |
| RTC | đọc/ghi giờ | thanh ghi hoặc counter, nguồn pin nuôi | U-10 |
| Storage (NAND) | đọc/ghi/xoá + ECC | partition table, page/block, ECC 40-bit, bad block | U-5, U-6 |
| Storage (SD) | SDIO/SPI + FAT | bus, chân detect | U-13 |
| Audio | PCM/I2S + amp enable | định tuyến, mức âm lượng | U-12 |
| Battery | ADC + ngưỡng | kênh ADC, đường chia áp, chân sạc | U-11 |
| UART | cấu hình + ghi | base, clock, chân | U-1 |
| Bluetooth | **không khả thi từ payload** | stack BT nằm trong kernel đã ký | — |
| Camera | không cần | **phần cứng không có** (GSMArena) | xác nhận lại bằng dump |
| FM | không cần trong phạm vi | — | — |

---

## 8. RỦI RO KỸ THUẬT

| # | Rủi ro | Mức | Bằng chứng / lý do | Giảm thiểu |
|---|---|---|---|---|
| R-1 | **Capability nói dối**: thiếu driver bị đọc thành "không có phần cứng", rồi bị hard-code vào UI và tài liệu | Cao | mẫu `!= MOS_NULL` ở 8 chỗ (§1.3) | §4.2 quy tắc trạng thái + test chuyển trạng thái + 4 chuỗi UI khác nhau |
| R-2 | **`millis` giả** làm sai mọi thứ đo thời gian | Cao | `arm_main.c:80-85` tăng mỗi vòng lặp; `shell.c:97`, `natives.c:64` dùng trực tiếp | Cấm mở SCREEN TIMEOUT/stopwatch trên ARM cho đến khi có timer thật; đánh dấu `TIME_MONOTONIC = UNKNOWN` |
| R-3 | **Ghi flash khi chưa biết phân vùng** ⇒ brick hoặc mất dữ liệu người dùng | Rất cao | chưa có dump (U-5, U-6) | Không viết driver ghi cho đến khi có backup 4 phân vùng; chỉ `read_flash` trước |
| R-4 | **Bẫy định dạng blob**: đổi 29 byte tại chỗ ⇒ firmware cũ/mới ghi đè lẫn nhau | Cao | `mos_settings.c:145` kiểm `version == 1` tuyệt đối | §6.4: không sửa v1, thêm v2 + 2 slot, giữ slot v1 làm dự phòng |
| R-5 | **Mất cấu hình vì 1 bit**: checksum 8-bit + all-or-nothing | Trung bình | `mos_settings.c:132-136`, `145-166` | CRC-16 + TLV partial recovery (§6.3) |
| R-6 | **Mài flash**: ghi mỗi lần thoát Settings, không dirty-check | Trung bình | `shell.c:637` | cờ dirty + chỉ ghi khi đổi + A/B (S-1) |
| R-7 | **Keypad không có** ⇒ không thể vận hành máy thật, không thể nghiệm thu bất kỳ driver nào | Cao | `arm_main.c:52-60` | Keypad là driver **ưu tiên 1** sau dump; test màn hình bằng UART log trước |
| R-8 | **Ngân sách RAM chưa đo**: 150 KB framebuffer + 1.9 MB jar blob + JVM | Cao | `arm_main.c:26`; `build.sh` không link `jars_blob` vào ARM | Đo U-8 trước khi cam kết tính năng; giữ framebuffer một buffer, dirty-rect |
| R-9 | **Host test bị đọc thành bằng chứng phần cứng** | Cao (quy trình) | 462 check không chạm ngoại vi nào | Mọi báo cáo phải ghi "host only"; driver thật cần log UART từ máy |
| R-10 | **Phụ thuộc một tác giả** cho toàn bộ công cụ UMS9117 | Trung bình | report §7 | Lưu bản sao công cụ + ghi lại quy trình trong `docs/` |
| R-11 | **Secure Boot siết ở firmware mới** | Trung bình | report §9.3 | Không nâng firmware; giữ đường payload RAM |
| R-12 | **Phạm vi trôi**: J2ME/ARM là dự án nhiều năm | Cao | `docs/J2ME.md` | Tách J2ME khỏi lộ trình Settings/HAL; không hứa .jar trên máy |
| R-13 | **Comment lỗi thời** tạo niềm tin sai | Thấp | `shell.c:12`, `launcher.c:10` nói "signal + battery" nhưng không có code vẽ pin/sóng | Sửa comment khi chạm file, hoặc thêm ghi chú "chưa vẽ" |

---

## 9. LỘ TRÌNH TRIỂN KHAI THEO THỨ TỰ ƯU TIÊN

Nguyên tắc: **làm hết những gì không cần phần cứng trước**, để khi có dump thì chỉ còn việc điền driver vào khuôn đã có test.

### P0 — Chốt an toàn dữ liệu (làm được ngay, không cần dump)

| Việc | File | Điều kiện hoàn thành |
|---|---|---|
| P0.1 Thêm `mos_settings_status` + 5 trạng thái | `mos_settings.h/.c` | test: EMPTY/CORRUPT/UNSUPPORTED phân biệt được |
| P0.2 Thêm cờ `dirty`; chỉ ghi khi khác blob đã load | `shell.c`, `mos_settings.c` | test: rời Settings không đổi gì ⇒ không gọi write |
| P0.3 Đọc lại sau khi ghi để verify | `mos_settings.c` | test: backend giả trả sai ⇒ `SAVE FAILED` |
| P0.4 **Không đổi định dạng 29 byte** — chỉ ghi chú "đóng băng v1" trong `docs/SETTINGS.md` | docs | không có test nào phải sửa |

Lý do ưu tiên: đây là thứ duy nhất có thể **mất dữ liệu người dùng** ngay khi có driver, và làm được mà không cần biết gì về phần cứng.

### P1 — Hardware Detection + Capability (không cần dump, giá trị cao nhất)

| Việc | File | Điều kiện hoàn thành |
|---|---|---|
| P1.1 `mos_dev` manager + bảng 13 device + 8 trạng thái | `src/include/mos_dev.h`, `src/core/mos_dev.c` | test: mọi chuyển trạng thái hợp lệ/không hợp lệ |
| P1.2 `mos_cap` + bảng item→capability + 4 chuỗi UI | `src/include/mos_cap.h`, `src/core/mos_cap.c` | test: UNKNOWN/NO DRIVER/NOT PRESENT phân biệt |
| P1.3 Nối `mos_settings_item_supported()` qua capability | `mos_settings.c` | 462 test cũ vẫn xanh; UI host không đổi |
| P1.4 Màn hình chẩn đoán đọc từ `mos_dev_at()` (tuỳ chọn, chỉ khi cần) | `settings.c` | hiển thị được trạng thái từng device |
| P1.5 Bind driver "HOST-FILE"/"WIN32-GDI" có tên rõ ràng | `host_main.c`, `win32_main.c` | log không thể nhầm là phần cứng thật |

Đây là hạng mục **phải xong trước mọi driver**, vì nếu không mọi driver sẽ tự phát minh cách báo "không có".

### P2 — Lấy dữ kiện phần cứng (chặn bởi máy thật)

| Việc | Cần | Ghi chú |
|---|---|---|
| P2.1 Dump `boot0/boot1/kernel/user` + backup | TA-1272 + USB + pin | chỉ `read_flash`, không ghi |
| P2.2 `fphelper_t117` → pinmap/keymap | kernel dump | mở U-3, U-4 |
| P2.3 Chip ID + partition table | log `spd_dump` | mở U-1, U-5, U-6 |
| P2.4 Nhận dạng LCD controller | init sequence trong kernel | mở U-2 |
| P2.5 Đo RAM trống + băng thông SPI | payload thử | mở U-7, U-8 |

**Cổng kiểm soát:** không chuyển sang P3 khi chưa có P2.1 (backup) — quy tắc trong `tools/flash.py` đã đúng, giữ nguyên.

### P3 — Driver hiển thị (giá trị người dùng lớn nhất sau khi có dump)

| Thứ tự | Việc | Mở khoá |
|---|---|---|
| P3.1 | UART thật (log ra ngoài) | chẩn đoán mọi bước sau |
| P3.2 | Panel: init + flush toàn khung (dùng `mos_fb_to_be565`) | màn hình sáng |
| P3.3 | Panel: dirty-rect / partial update | FPS dùng được |
| P3.4 | Keypad matrix + debounce | **vận hành được máy** |
| P3.5 | Timer thật → thay `millis` giả | SCREEN TIMEOUT, stopwatch, `ticks()` |

### P4 — Lưu trữ bền vững (sau P2.3/P2.4, trước mọi thứ cần ghi)

| Việc | Điều kiện |
|---|---|
| P4.1 `mos_store` + backend interface + 2 slot A/B + CRC-16 | test host với backend giả (mất điện mô phỏng) |
| P4.2 Backend thật: vùng NAND an toàn, hoặc file trên SD/FAT | cần U-6 (và U-13 nếu dùng SD) |
| P4.3 Định dạng v2 TLV + migrate từ v1 (§6.4) | test: blob v1 cũ → đọc đúng → ghi v2 → đọc lại đúng |
| P4.4 SETTINGS STORE hiện `SAVED` trên ARM | lần đầu tiên cấu hình sống qua reboot |
| P4.5 Storage figures (INTERNAL/AVAILABLE/USED/CARD) | cần `MOS_CAP_STORAGE_*` AVAILABLE |

### P5 — Ngoại vi phụ (giá trị trung bình)

| Việc | Mở khoá | Ghi chú |
|---|---|---|
| P5.1 Backlight → BRIGHTNESS | U-9 | kèm `TIME_MONOTONIC` cho SCREEN TIMEOUT |
| P5.2 RTC → đồng hồ đúng, hết `--:--` | U-10 | gọi `mos_shell_set_time` mỗi frame |
| P5.3 Battery ADC → chỉ báo pin | U-11 | chỉ vẽ khi `AVAILABLE`, không vẽ 100% giả |
| P5.4 Audio → cả nhóm SOUND | U-12 | kèm `board.Audio` cho J2ME nếu port |

### P6 — Việc lớn, cần quyết định phạm vi (không hứa)

| Việc | Vì sao để cuối |
|---|---|
| P6.1 Port J2ME lên ARM (5 mảnh trong `docs/J2ME.md`) | khối lượng nhiều năm, và **chưa có màn hình/keypad để nghiệm thu** |
| P6.2 Secure store + lock screen → nhóm SECURITY | cần nơi lưu an toàn (P4) trước |
| P6.3 Bluetooth | stack nằm trong kernel đã ký — **ngoài phạm vi payload** |
| P6.4 Ghi vào flash để boot độc lập | rủi ro brick cao nhất; chỉ sau khi P2.1–P2.3 ổn định |

---

## 10. NHỮNG ĐIỀU KHÔNG ĐƯỢC LÀM (nhắc lại để chặn bước sau)

1. Không đặt `NOT_PRESENT` khi chưa có probe trả `ABSENT`.
2. Không thêm địa chỉ thanh ghi "chắc là 0x…". Thiếu dump thì ghi `UNKNOWN`.
3. Không đổi 29 byte blob tại chỗ; mọi thay đổi phải có v1 đọc được + 2 slot.
4. Không ghi flash trước khi có backup 4 phân vùng.
5. Không mở BRIGHTNESS/SCREEN TIMEOUT bằng `millis` giả.
6. Không dùng host test làm bằng chứng "đã chạy trên TA-1272".
7. Không thêm capability cho Wi-Fi/GPS/NFC/cảm ứng — không có trong yêu cầu, không có bằng chứng.
8. Không tạo driver giả cho máy thật; test double phải có tên `HOST-*`/`WIN32-*`.

---

## 11. KẾT LUẬN

Kiến trúc hiện tại **đúng hướng nhưng đã tới trần**: một tầng HAL phẳng đủ cho UI + VM trên PC, nhưng không đủ để mô tả phần cứng thật, và mọi "khả năng" đang bị suy ra từ con trỏ hàm. Settings hoạt động đúng như tài liệu (DISPLAY + SYSTEM thật, còn lại N/A), nhưng N/A đó là **hằng số biên dịch**, không phải kết quả dò — nên nó sẽ phải viết lại bằng tay cho từng máy nếu không có Capability API.

Việc đúng và làm được ngay, không cần điện thoại: **P0 (an toàn dữ liệu) → P1 (device manager + capability + test)**. Hai bước này không thêm driver giả, không đổi định dạng blob, không phá 462 test hiện có, và biến "thiếu driver" thành một trạng thái có tên thay vì một con trỏ NULL.

Mọi thứ từ P3 trở đi **chặn cứng bởi một firmware dump TA-1272**. Cho đến khi có dump đó, không có tuyên bố nào về phần cứng TA-1272 là có bằng chứng.

---

*Hết báo cáo. Đợt này không sửa code, không tạo driver, không thao tác trên thiết bị.*
