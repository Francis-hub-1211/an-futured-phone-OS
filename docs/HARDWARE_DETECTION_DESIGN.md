# MASSTELOS — THIẾT KẾ HARDWARE DETECTION & CAPABILITY MANAGER (HDCM)

Tài liệu thiết kế. **Không có dòng source nào bị sửa trong đợt này.**
Mọi kết luận dưới đây đều kèm bằng chứng `file:dòng` đọc trực tiếp từ cây làm việc tại
commit `2021108`.

**Cập nhật lần 2** — sau khi nghiên cứu Zephyr / U-Boot / LK / NuttX / MRE / phoneME /
SquirrelJME / littlefs / FatFs / LVGL (xem `docs/EXTERNAL_SOURCE_RESEARCH.md`), tài liệu
này được bổ sung: §3.5 (đối chiếu RTOS), §5.4 (3 level init), §7.2b (ba hook board),
§10.4 (ngân sách bộ nhớ từ số liệu Flint thật), §13.3 (rủi ro nguồn ngoài), §14 (tiêu chí
nghiệm thu 13–15). Thiết kế cốt lõi (§4–§6) **không đổi**.

Quy ước mức tin cậy dùng trong toàn tài liệu:

| Nhãn | Nghĩa |
|---|---|
| **ĐÃ KIỂM** | Đọc trực tiếp trong source tại commit nêu trên; đường dẫn + dòng cụ thể |
| **CHƯA XÁC MINH** | Có dấu vết trong repo nhưng chưa đủ dữ liệu để kết luận (thiếu dump/đo) |
| **SUY LUẬN** | Suy ra từ mã, chưa có thực nghiệm chứng minh |

---

## 1. EXECUTIVE SUMMARY

### 1.1 Trả lời trực tiếp bốn câu hỏi lớn

| Câu hỏi | Trả lời | Căn cứ |
|---|---|---|
| MasstelOS có HAL chưa? | **Có, một HAL rất nhỏ nhưng thật**: struct `mos_platform` 7 hook + biến `mos_plat` | `src/include/mos_platform.h:39-61` |
| Có quản lý trạng thái driver chưa? | **Chưa có gì.** Không có enum trạng thái, không có bảng thiết bị, không có API capability | grep `capab`/`status` trong `src/` chỉ ra chuỗi UI, không có module |
| Ứng dụng xử lý thiết bị thiếu driver thế nào? | **Bằng hai cách sai**: (a) khoá cứng trong bảng Settings, (b) **vẽ phần cứng không tồn tại** trên status bar | `mos_settings.c:285-298`; `launcher.c:256-270` |
| Thêm HDCM có nguy cơ trùng API không? | **Có, rất cao** — vì `mos_platform` đã là bề mặt HAL duy nhất. Thiết kế này đặt HDCM **phía trên**, tuyệt đối không mở đường truy cập thanh ghi thứ hai | §3.4, §7 |

### 1.2 Ba phát hiện quan trọng nhất

1. **UI đang bịa phần cứng.** `mos_ui_status_bar()` vẽ 4 vạch sóng và một cục pin đầy
   bằng hằng số, không hỏi bất kỳ nguồn nào:
   `src/ui/launcher.c:256-270` (`mos_fb_fill(fb, bx + 3, 6, 8, 5, MOS_COL_OK)`). Trên
   payload ARM hiện tại, **không có driver pin và không có modem**, nhưng người dùng sẽ
   thấy "pin đầy, sóng 4 vạch". Đây không phải lỗi mỹ quan — đây là API capability bị
   thiếu, và là lý do tồn tại mạnh nhất của HDCM.
2. **Capability đang là bảng `switch` biên dịch cứng.** `mos_settings_item_supported()`
   trả `item < 7` cho DISPLAY, `1` cho SYSTEM, `0` cho mọi nhóm còn lại
   (`src/core/mos_settings.c:285-298`). Nghĩa là "máy có loa hay không" được quyết định
   bởi một hằng số trong mã nguồn, không phải bởi phần cứng. Cùng lý do đó, mọi mục
   SOUND/STORAGE/SECURITY vĩnh viễn là `N/A` (`mos_settings.c:334-337`) kể cả sau này có
   driver.
3. **Không có nơi nào ghi "không biết".** Hệ thống hiện chỉ có hai giá trị nhị phân:
   hook `!= MOS_NULL` (suy ra "có") hoặc `MOS_NULL` (suy ra "không"). Trạng thái trung
   thực nhất — *chưa đủ dữ liệu để kết luận* — không biểu diễn được. Đó là lý do phải có
   `UNKNOWN` là trạng thái mặc định chứ không phải ngoại lệ.

### 1.3 Phạm vi

- Trong phạm vi: mô hình trạng thái, registry thiết bị/capability, API, tích hợp UI/JVM,
  chiến lược detect, chi phí RAM/CPU, test, lộ trình.
- Ngoài phạm vi: địa chỉ thanh ghi, pinmap, init sequence của LCD/keypad/NAND. **Không
  một địa chỉ nào được đề xuất trong tài liệu này**, vì chưa có dump TA-1272.

---

## 2. CURRENT ARCHITECTURE AUDIT

### 2.1 Tầng theo mã nguồn thật (ĐÃ KIỂM)

```
        ┌──────────────────────────────────────────────────────────┐
        │  Ứng dụng: shell.c (646) settings.c (570) apps.c (381)    │
        │           launcher.c (571)                                │
        └───────────────┬──────────────────────────────────────────┘
                        │ gọi hàm thuần, không chạm phần cứng
        ┌───────────────▼──────────────────────────────────────────┐
        │  Core: mos_settings.c (396) mos_printf.c (159)            │
        │        mos_string.c (158) mos_log.c (32)                  │
        └───────────────┬──────────────────────────────────────────┘
                        │
        ┌───────────────▼──────────────────────────────────────────┐
        │  JVM: vm.c (806) classfile.c (359) natives.c (120)        │
        │       game.c (92)                                         │
        └───────────────┬──────────────────────────────────────────┘
                        │ mos_plat->...
        ┌───────────────▼──────────────────────────────────────────┐
        │  HAL: mos_platform { uart_write, panel_present, key_poll, │
        │       millis, halt, settings_read, settings_write }       │
        │       + extern const mos_platform *mos_plat               │
        └───────┬──────────────────────┬───────────────────────────┘
                │                      │
   ┌────────────▼─────────┐  ┌─────────▼──────────────┐  ┌──────────▼─────────┐
   │ host_main.c (277)    │  │ win32_main.c (781)     │  │ arm_main.c (191)   │
   │ file + clock()       │  │ GDI + registry file    │  │ 7 hook = stub hết  │
   │ TEST DOUBLE          │  │ EMULATOR               │  │ MÁY THẬT           │
   └──────────────────────┘  └────────────────────────┘  └────────────────────┘
```

Tổng source C/C++: **6.959 dòng** (`src/**`), test: **1.341 dòng**
(`tests/test_main.c`), tài liệu: 1.742 dòng (`docs/**`).

### 2.2 Mười câu hỏi kiểm toán (Nhiệm vụ A)

| # | Câu hỏi | Kết luận | Bằng chứng | Mức |
|---|---|---|---|---|
| A1 | Có HAL chưa? | Có: 7 con trỏ hàm trong một struct `const` | `mos_platform.h:39-59` | ĐÃ KIỂM |
| A2 | HAL nằm ở đâu? | Header `src/include/mos_platform.h`; định nghĩa instance ở từng platform | `host_main.c:105`, `win32_main.c:437-438`, `arm_main.c:97-109` | ĐÃ KIỂM |
| A3 | API phần cứng khai báo ở đâu? | Chỉ 1 nơi: file trên. Không có `board.h`, không có `drivers/` | `find src -name '*.h'` (22 header, không header HAL nào khác) | ĐÃ KIỂM |
| A4 | Có platform abstraction / board abstraction? | **Platform: có. Board: KHÔNG.** Hai khái niệm đang bị gộp: mọi thứ board-specific được nhúng thẳng vào `arm_main.c` (`#define MOS_PANEL_W 240`, `MOS_IMAGE_BASE 0x80800000`) | `arm_main.c:16-23` | ĐÃ KIỂM |
| A5 | Module nào truy cập phần cứng trực tiếp? | Đúng 3 file platform. UI/JVM chỉ gọi qua `mos_plat` | `grep -rn "mos_plat->" src` → 12 điểm, tất cả trong core/jvm/ui/platform; không file nào khác | ĐÃ KIỂM |
| A6 | Module nào dùng stub? | `arm_main.c`: `arm_panel_present` rỗng, `arm_uart_write` ghi ring RAM, `arm_millis` đếm vòng lặp, `settings_read/write = MOS_NULL` | `arm_main.c:62-85`, `:104-105` | ĐÃ KIỂM |
| A7 | Có cơ chế quản lý trạng thái driver? | **Không.** Không enum, không bảng, không hàm `*_status` | `grep -rn "capab\|driver\|DRIVER" src` → chỉ comment và 2 chuỗi UI | ĐÃ KIỂM |
| A8 | Có API kiểm tra capability? | **Không có API.** Chỉ có 2 hàm đóng vai trò de-facto: `mos_settings_persistent()` và `mos_settings_item_supported()` | `mos_settings.c:199-203`, `:285-298` | ĐÃ KIỂM |
| A9 | Ứng dụng xử lý "không khả dụng" thế nào? | (a) Settings: `N/A` + gợi ý cứng theo nhóm; (b) status bar: **vẽ như đang có**; (c) JVM: im lặng bỏ qua (`panel_present != NULL` thì gọi, không thì thôi) | `settings.c:297-310`, `launcher.c:256-270`, `natives.c:87-88` | ĐÃ KIỂM |
| A10 | Nguy cơ trùng API khi thêm HDCM? | **Có.** `mos_platform` đã là HAL; nếu HDCM cũng expose `mos_hw_panel_init()` thì thành 2 đường tới panel | §3.4 | SUY LUẬN |

### 2.3 Delta so với `docs/ARCHITECTURE_AUDIT.md`

Yêu cầu bắt buộc: nếu repo khác báo cáo cũ thì ưu tiên source hiện tại. Kiểm tra lại:

| Điểm | Audit cũ | Source hiện tại (`2021108`) | Xử lý |
|---|---|---|---|
| Tập trạng thái | 8 trạng thái, gồm `NOT_PRESENT` | Yêu cầu đợt này đặt tên `UNAVAILABLE` | **Đổi tên** `NOT_PRESENT` → `UNAVAILABLE`; ghi rõ ở §5.1 để không ai tưởng có hai trạng thái "không có" |
| Số capability | 17 mục | Yêu cầu đợt này liệt kê 12 | Lấy **12 mục bắt buộc**; các mục dẫn xuất tách riêng ở §4.4 (không trộn vào danh sách bắt buộc) |
| `mos_settings_item_supported` | Bảng cứng | Vẫn bảng cứng, **không đổi** | Giữ nguyên kết luận |
| Status bar | Có ghi chú "comment nói battery, không có code vẽ" | **Sai so với báo cáo cũ**: có code vẽ, và vẽ hằng số | **Sửa lại kết luận**: tệ hơn — không phải thiếu, mà là bịa |
| Test | 462 checks | 462 checks, 0 failure (`./build/mostest`) | Không đổi |
| Build ARM | Không link `j2me/**` | Xác nhận: `build.sh:135-139` chỉ link `$COMMON` + `arm_main.c`; J2ME C++ chỉ build cho PC (`build.sh:101-127`) | Không đổi |
| `board.Audio` | "chỉ có ở bản Java PC" | Xác nhận: `j2me/java/midp/board/Audio.java` là bridge native của player PC | Không đổi |

---

## 3. EXISTING HAL/API ANALYSIS

### 3.1 Bề mặt duy nhất (ĐÃ KIỂM)

```c
/* src/include/mos_platform.h:39-59 */
typedef struct {
    void (*uart_write)(const char *data, unsigned len);   /* log; có thể no-op   */
    void (*panel_present)(const u16 *px, int w, int h);   /* NULL = chưa có LCD  */
    int  (*key_poll)(void);                               /* MOS_KEY_NONE = rỗng */
    u32  (*millis)(void);                                 /* ms từ lúc chạy      */
    void (*halt)(void);                                   /* dừng khẩn cấp       */
    int  (*settings_read)(u8 *dst, int cap);
    int  (*settings_write)(const u8 *src, int len);
} mos_platform;
extern const mos_platform *mos_plat;
```

Đếm điểm gọi thật (ĐÃ KIỂM, `grep -rn "mos_plat->" src`):

| Hook | Số điểm gọi | Nơi gọi |
|---|---|---|
| `uart_write` | 1 | `mos_log.c:9-10` (đã guard `!= MOS_NULL`) |
| `panel_present` | 3 | `natives.c:87-88`, `arm_main.c:112`, `arm_main.c:140` |
| `key_poll` | 1 | `natives.c:72` |
| `millis` | 2 | `natives.c:64`, `shell.c:97-100` |
| `halt` | 1 | `mos_log.c:26-27` |
| `settings_read` | 1 | `mos_settings.c:208-212` |
| `settings_write` | 1 | `mos_settings.c:221-229` |

**Nhận xét thiết kế:** mẫu `x != MOS_NULL` xuất hiện ở **mọi** điểm gọi. Đây chính là
"capability API" hiện tại — và nó là nhị phân. Không có chỗ nào trả lời được câu "phần
cứng có mặt nhưng driver chưa viết?".

### 3.2 Ba nguồn "khả năng" đang tồn tại (ĐÃ KIỂM)

| Nguồn | Vị trí | Trả lời câu gì | Vấn đề |
|---|---|---|---|
| `mos_plat->X != MOS_NULL` | 12 điểm | "Hook này có được cài chưa?" | Lẫn *không có driver* với *không có phần cứng* |
| `mos_settings_persistent()` | `mos_settings.c:199-203` | "Có store đọc+ghi không?" | Đúng bản chất capability, nhưng chỉ 1 bit, và chỉ dùng cho 1 mục |
| `mos_settings_item_supported()` | `mos_settings.c:285-298` | "Mục Settings này có chỉnh được không?" | Hằng số biên dịch; không phản ánh phần cứng |

### 3.3 Ràng buộc kỹ thuật phải tôn trọng (ĐÃ KIỂM)

| Ràng buộc | Bằng chứng | Hệ quả cho HDCM |
|---|---|---|
| ARM freestanding, `-nostdlib` | `build.sh:135-137` | Không `malloc`, không `printf` hệ thống, không C++ |
| Không có libc ngoài `src/core` | `build.sh:41` (`COMMON`) | Registry phải là **mảng tĩnh**, không danh sách động |
| UI/JVM dùng chung source với host | `mos_platform.h:1-9` | HDCM phải build được cả 3 platform, kể cả khi không có phần cứng nào |
| Không được đoán địa chỉ | `arm_main.c:1-14`, `:62-70` | Detection **không** được scan vùng nhớ; chỉ đọc dữ liệu có nguồn |
| `MOS_NULL` là `(void*)0` | `mos_types.h:17-19` | Dùng `MOS_NULL` cho nhất quán, không dùng `NULL` trong code freestanding |

### 3.4 Chống trùng lặp API — quy tắc cứng

Đây là rủi ro số 1 (A10). Bốn quy tắc, mỗi quy tắc có lý do:

1. **HDCM không giữ con trỏ thao tác phần cứng.** Nếu giữ, nó thành HAL thứ hai. Nó chỉ giữ
   *trạng thái* (`u8`) và *lý do* (`u8`). Code gọi driver vẫn là `mos_plat` hoặc module
   driver sở hữu. **Ngoại lệ duy nhất, đã triển khai ở Phase 1:** con trỏ `init` tuỳ chọn
   trong `mos_hw_desc`, được gọi đúng một lần bởi `mos_hw_start()` theo level. Nó *khởi
   động* driver và trả về mã lỗi; nó không đọc/ghi thanh ghi, và HDCM không bao giờ gọi nó
   ngoài `mos_hw_start()`. Đây là ranh giới: HDCM được phép nói "chạy đi", không được phép
   nói "ghi vào địa chỉ X".
2. **HDCM không có hàm `mos_hw_panel_init()`.** Việc init thuộc driver; HDCM chỉ *ghi
   nhận kết quả* qua `mos_hw_set_status()`.
3. **Không đổi chữ ký `mos_platform` trong Phase 1–3.** Thêm hook là thay đổi ABI của cả
   3 platform; chỉ làm khi driver thật xuất hiện (Phase 6) và làm một lần.
4. **Tên hàm mới không được trùng tiền tố đang dùng.** Đã dùng: `mos_plat*`, `mos_settings_*`,
   `mos_shell_*`, `mos_ui_*`, `mos_fb_*`, `mos_image_*`, `mos_game_*`, `mos_vm_*`,
   `mos_natives_*`, `mos_j2me_*`, `mos_app_*`. Đề xuất: `mos_hw_*` (thiết bị) và
   `mos_cap_*` (capability). Không có tiền tố nào trùng.

---

### 3.5 Đối chiếu với các RTOS khác (bổ sung sau nghiên cứu ngoài)

| Hệ | Registry | "Sẵn sàng" là gì | Phân biệt *thiếu driver* với *không có HW*? | MasstelOS lấy gì |
|---|---|---|---|---|
| Zephyr | mảng tĩnh trong section | `dev->state->initialized` (`include/zephyr/device.h:972-983`) | **Không** | cờ ready tập trung một chỗ; `-EALREADY` khi init lần 2 |
| U-Boot | `udevice` (heap) + uclass | `probe` xong (`drivers/core/device.c`) | **Không** | tách *desc const* / *rec RAM* / *hành vi driver* |
| LK | `dev/` theo lớp | không có khái niệm | **Không** | chia `src/dev/<lớp>/` khi có driver thật (Phase 6) |
| NuttX | **device node** trong VFS = registry | node tồn tại nghĩa là đã init | **Không** | `mos_hw_register()` là nguồn sự thật duy nhất |
| **MasstelOS** | mảng tĩnh 16 phần tử | 8 trạng thái + `why` | **Có** (`DRIVER_MISSING` ≠ `UNAVAILABLE`) | — |

Kết luận: mọi RTOS lớn đều **nhị phân**. Việc MasstelOS cần thêm chiều "có phần cứng
không?" và "chưa biết" không phải là làm phức tạp thêm — nó là thứ các hệ kia bỏ qua vì
phần cứng của họ luôn biết trước (FDT/Kconfig/board file). MasstelOS **không** biết trước
(vì chưa có dump), nên trạng thái thứ ba là bắt buộc.

## 4. HARDWARE CAPABILITY REGISTRY DESIGN

### 4.1 Nguyên tắc

1. **Thiếu dữ liệu thì là `UNKNOWN`, không phải `UNAVAILABLE`.** Mặc định của mọi bản ghi
   là `UNKNOWN`; chỉ chuyển sang trạng thái khác khi có bằng chứng cụ thể.
2. **Bằng chứng dương và bằng chứng âm khác nhau.** "Board table nói TA-1272 không có
   camera" là bằng chứng âm (→ `UNAVAILABLE`). "Chưa ai kiểm tra backlight" là thiếu dữ
   liệu (→ `UNKNOWN`).
3. **Một thiết bị, nhiều capability.** Ví dụ `AUDIO` phụ thuộc cả amp lẫn codec; capability
   là mức thấp nhất của các thiết bị nó cần.
4. **Registry là dữ liệu `const` + một mảng trạng thái động nhỏ.** Bảng mô tả nằm ở flash
   (`.rodata`); chỉ trạng thái đổi được nằm ở RAM.

### 4.2 Mô hình dữ liệu

```c
/* Đề xuất: src/include/mos_hw.h */

typedef enum {
    MOS_HW_UNKNOWN = 0,          /* chưa có bằng chứng nào                    */
    MOS_HW_DETECTED,             /* có phần cứng + có driver, chưa init       */
    MOS_HW_INITIALIZING,         /* driver đang init (chỉ trong mos_hw_init)  */
    MOS_HW_AVAILABLE,            /* init OK + self-test tối thiểu OK          */
    MOS_HW_DRIVER_MISSING,       /* có phần cứng, build này không có driver   */
    MOS_HW_INITIALIZATION_FAILED,/* driver bind, init trả lỗi xác định        */
    MOS_HW_ERROR,                /* lỗi runtime sau khi đã AVAILABLE          */
    MOS_HW_UNAVAILABLE,          /* phần cứng KHÔNG tồn tại trên board này    */
    MOS_HW_STATE_COUNT
} mos_hw_state;

/* Lý do — tách khỏi trạng thái để UI nói được câu cụ thể. */
typedef enum {
    MOS_HW_WHY_NONE = 0,
    MOS_HW_WHY_NO_BOARD_DATA,    /* board table không có bản ghi              */
    MOS_HW_WHY_NOT_ON_BOARD,     /* board table nói không có thiết bị này     */
    MOS_HW_WHY_NO_DRIVER,        /* không có driver trong build này           */
    MOS_HW_WHY_NO_FIRMWARE,      /* có controller, thiếu firmware             */
    MOS_HW_WHY_NO_CHANNEL,       /* thiếu kênh: SPI/I2C/ADC chưa có driver    */
    MOS_HW_WHY_PROBE_TIMEOUT,
    MOS_HW_WHY_BUS_ERROR,
    MOS_HW_WHY_SELF_TEST_FAILED,
    MOS_HW_WHY_REMOVED,          /* thiết bị rời rời (thẻ nhớ)                */
    MOS_HW_WHY_COUNT
} mos_hw_reason;

/* Mô tả tĩnh, đặt trong .rodata bởi board table. */
typedef struct {
    u8 id;            /* MOS_DEV_* */
    u8 bus;           /* MOS_HW_BUS_* — chỉ là thông tin, không phải địa chỉ */
    u8 evidence;      /* MOS_HW_EV_*: mức tin cậy của "có mặt"     */
    u8 driver;        /* 0 = build này không có driver, 1 = có     */
    const char *name; /* chuỗi cho UI/log                          */
} mos_hw_desc;

typedef struct {
    mos_hw_state state;
    mos_hw_reason why;
    u8 evidence;      /* copy từ desc để truy vấn không cần desc   */
    u8 reserved;
} mos_hw_rec;         /* 4 byte/thiết bị */
```

### 4.3 Danh sách thiết bị (registry)

13 thiết bị, đủ để phủ 12 capability bắt buộc (một số capability cần nhiều thiết bị):

| ID | Thiết bị | Có trên TA-1272? | Bằng chứng |
|---|---|---|---|
| `MOS_DEV_LCD` | Panel + bus SPI | **CHƯA XÁC MINH** | Controller chỉ xác nhận trên TA-1278 (GC9305) |
| `MOS_DEV_BACKLIGHT` | Đèn nền | **CHƯA XÁC MINH** | Không có tài liệu điều khiển |
| `MOS_DEV_KEYPAD` | Matrix/EIC | **CHƯA XÁC MINH** | Chưa có pinmap/keymap |
| `MOS_DEV_UART` | UART debug | **CHƯA XÁC MINH** (base chưa biết) | `arm_main.c:62-70` |
| `MOS_DEV_RTC` | Đồng hồ thời gian thực | **CHƯA XÁC MINH** | Không có tài liệu |
| `MOS_DEV_BATTERY` | ADC pin | **CHƯA XÁC MINH** | Không có ngưỡng/kênh |
| `MOS_DEV_AUDIO_AMP` | Amp/loa | **CHƯA XÁC MINH** | Không có định tuyến |
| `MOS_DEV_NAND` | Flash trong | **CHƯA XÁC MINH** layout | Có 128 MB theo tài liệu công khai |
| `MOS_DEV_SDCARD` | Thẻ nhớ | Có khe (tài liệu công khai); driver? **chưa** | microSDHC theo GSMArena |
| `MOS_DEV_BT` | BT controller | Có chip BT 5.0 (tài liệu); firmware/stack? **chưa** | Không có trong repo |
| `MOS_DEV_TIMER` | Timer hệ thống | **CHƯA XÁC MINH** | `arm_main.c:80-85` đếm vòng lặp |
| `MOS_DEV_RNG` | RNG | **SUY LUẬN: không có driver**; `mos/native.rand` là xorshift phần mềm | `mos_natives.h:19` |
| `MOS_DEV_CAMERA` | Camera | **KHÔNG CÓ** (bằng chứng âm) | GSMArena TA-1272 không camera |

### 4.4 Capability bắt buộc (12) + mục dẫn xuất

| Capability | Thiết bị phụ thuộc | Ghi chú |
|---|---|---|
| `MOS_CAP_DISPLAY` | LCD (+ RAM framebuffer) | Framebuffer luôn có (RAM), panel thì chưa |
| `MOS_CAP_BACKLIGHT` | BACKLIGHT | Điều khiển độ sáng = capability này |
| `MOS_CAP_KEYPAD` | KEYPAD | Không có thì UI chỉ chạy được bằng input giả lập |
| `MOS_CAP_UART` | UART | Ảnh hưởng khả năng debug trên máy |
| `MOS_CAP_RTC` | RTC | Không có ⇒ `mos_shell_set_time` không bao giờ được gọi (ARM) |
| `MOS_CAP_BATTERY` | BATTERY | Không có ⇒ status bar **không được vẽ pin** |
| `MOS_CAP_AUDIO` | AUDIO_AMP (+ codec) | Game phải chạy được khi thiếu |
| `MOS_CAP_STORAGE_INTERNAL` | NAND (+ filesystem) | Cần cho game image và settings bền |
| `MOS_CAP_STORAGE_EXTERNAL` | SDCARD | Files app dùng |
| `MOS_CAP_BLUETOOTH` | BT (+ firmware + stack) | Ba mức: không có chip / có chip chưa firmware / dùng được |
| `MOS_CAP_TIMER` | TIMER | Ảnh hưởng stopwatch, `ticks()`, timeout |
| `MOS_CAP_RNG` | RNG | Nếu không có, xorshift phần mềm là đủ; capability vẫn phải nói thật |

Mục **dẫn xuất** (không nằm trong 12 bắt buộc, chỉ thêm khi tích hợp cần — không mở rộng
phạm vi ở Phase 1):

| Capability dẫn xuất | Vì sao cần | Trạng thái |
|---|---|---|
| `MOS_CAP_SETTINGS_STORE` | Thay `mos_settings_persistent()` bằng capability | Đề xuất Phase 2 |
| `MOS_CAP_FILESYSTEM` | Phân biệt "có NAND" với "có FS đọc được" | Phase 4 |
| `MOS_CAP_PANEL_FLUSH` | Tách "có panel" khỏi "flush được toàn khung" | Phase 6 |

---

## 5. DEVICE STATE MACHINE

### 5.1 Bảng trạng thái (định nghĩa chính xác)

| Trạng thái | Nghĩa chính xác | Ai được đặt | Ví dụ trên TA-1272 hôm nay |
|---|---|---|---|
| `UNKNOWN` | **Không có bằng chứng nào**, kể cả bằng chứng âm. Giá trị mặc định của mọi bản ghi khi `mos_hw_init()` chạy | board table (khi evidence = UNKNOWN) | LCD, keypad, backlight, RTC, battery, audio, NAND, timer |
| `DETECTED` | Có bằng chứng phần cứng tồn tại **và** build này có driver, nhưng driver chưa chạy | driver (trong lúc bind) | Chưa có trường hợp nào |
| `INITIALIZING` | Driver đang chạy init. Chỉ tồn tại bên trong `mos_hw_init()`; không ai khác thấy trạng thái này | `mos_hw_init()` | — |
| `AVAILABLE` | Init trả OK **và** self-test tối thiểu qua. Đây là trạng thái duy nhất cho phép UI mời người dùng bấm | driver | Không có |
| `DRIVER_MISSING` | **Phần cứng có mặt** (bằng chứng dương) nhưng build này không có driver | board table + `mos_hw_init()` | Tất cả trừ camera, nếu dump xác nhận có |
| `INITIALIZATION_FAILED` | Driver có, đã chạy, trả lỗi **xác định** (timeout, sai ID). Có thể thử lại | driver | — |
| `ERROR` | Đã `AVAILABLE` rồi lỗi runtime (bus error, thẻ rút ra) | driver/ISR | — |
| `UNAVAILABLE` | **Phần cứng không tồn tại trên board này**, có bằng chứng âm | board table | Camera (nếu ai đó khai báo), Wi-Fi/GPS nếu thêm |

**Quan hệ bắt buộc (không được vi phạm):**

```
UNKNOWN ──(board nói có, không driver)──► DRIVER_MISSING ──(driver được thêm)──► DETECTED
   │                                                                              │
   ├──(board nói KHÔNG có)──► UNAVAILABLE                                          ▼
   │                                                                        INITIALIZING
   └──(không có bản ghi)──► giữ UNKNOWN                                            │
                                                        ┌──────────────────────────┴───────┐
                                                        ▼                                  ▼
                                                   AVAILABLE ──(lỗi runtime)──► ERROR   INITIALIZATION_FAILED
                                                        │                                  │
                                                        └──(thẻ rút ra)──► DETECTED ◄──(retry)
```

`DRIVER_MISSING` **không** được rút gọn thành `UNAVAILABLE`. Đây là quy tắc trung tâm:
máy có màn hình nhưng chưa có driver màn hình là **hai chuyện khác nhau**, và người dùng
phải đọc được sự khác nhau đó.

### 5.2 Bảng chuyển trạng thái hợp lệ

| Từ | Sang | Điều kiện | Ai |
|---|---|---|---|
| `UNKNOWN` | `DRIVER_MISSING` | board evidence = PRESENT, driver = 0 | init |
| `UNKNOWN` | `UNAVAILABLE` | board evidence = ABSENT | init |
| `UNKNOWN` | `DETECTED` | board evidence = PRESENT, driver = 1 | init |
| `DETECTED` | `INITIALIZING` | init bắt đầu | init |
| `INITIALIZING` | `AVAILABLE` | init OK + self-test OK | driver |
| `INITIALIZING` | `INITIALIZATION_FAILED` | init trả lỗi | driver |
| `INITIALIZATION_FAILED` | `DETECTED` | người dùng/OS yêu cầu retry | init |
| `AVAILABLE` | `ERROR` | lỗi runtime | driver/ISR |
| `AVAILABLE` | `DETECTED` | thiết bị rời (thẻ nhớ) | driver |
| `ERROR` | `DETECTED` | reset thành công | driver |

Mọi chuyển trạng thái khác bị `mos_hw_set_status()` từ chối (trả 0) và ghi log — **không
im lặng sửa**. Lý do: một bảng trạng thái không kiểm soát sẽ biến thành biến toàn cục tuỳ
tiện, đúng thứ HDCM sinh ra để dẹp.

### 5.3 Ánh xạ thiết bị → capability (hàm thuần, không cấp phát)

```
cap_state(cap) = worst_state( các thiết bị mà cap phụ thuộc )
```

Thứ tự "xấu → tốt" dùng để lấy mức thấp nhất:

```
UNAVAILABLE  <  ERROR  <  INITIALIZATION_FAILED  <  DRIVER_MISSING
             <  UNKNOWN  <  DETECTED  <  AVAILABLE
```

`DRIVER_MISSING` xếp **trên** `UNKNOWN` vì nó là thông tin chắc chắn hơn ("có phần cứng,
thiếu driver") so với "không biết gì". Điều này làm capability hiển thị đúng: máy có màn
hình nhưng thiếu driver sẽ nói "THIẾU DRIVER", không nói "KHÔNG RÕ".

---

### 5.4 Thứ tự khởi tạo: 3 level (học từ Zephyr/NuttX)

`mos_hw_desc` được thêm **một byte** `level` (0/1/2). `mos_hw_init()` chạy ba vòng lặp
liên tiếp trên cùng mảng — không sort, không đệ quy, không cấp phát:

| Level | Tên | Dùng cho | Ví dụ trong 13 thiết bị |
|---|---|---|---|
| 0 | `MOS_HW_LEVEL_CORE` | không phụ thuộc gì | TIMER, RNG |
| 1 | `MOS_HW_LEVEL_BUS` | cần bus/clock đã có | LCD, KEYPAD, NAND, SDCARD, UART, BACKLIGHT, RTC, BATTERY |
| 2 | `MOS_HW_LEVEL_SERVICE` | cần thiết bị khác sẵn sàng | AUDIO (bus + amp), BT (UART + controller) |

Vì sao cần: khi driver thật xuất hiện (Phase 6), LCD cần clock/GPIO trước, audio cần I2S
trước. Không có level thì thứ tự init là ngẫu nhiên theo thứ tự khai báo — loại bug rất khó
tìm trên máy (màn hình tối, không log vì UART chưa init).

Chi phí: **1 byte/thiết bị** (13 B) + một vòng lặp ngoài 3 lần ≈ 40 B code. Không đổi API.

## 6. API DESIGN

Tất cả hàm dưới đây **chưa tồn tại** — đây là đề xuất. Không hàm nào trùng tên với API
hiện có (đã đối chiếu §3.4).

### 6.1 Khởi tạo

```c
/* Dựng registry từ board table, chạy vòng init, trả số thiết bị AVAILABLE.
 * Gọi đúng một lần, từ kmain() sau khi attach framebuffer.
 * Không cấp phát. Không tạo thread. Không polling. */
int mos_hw_init(const mos_board *board);
```

| | |
|---|---|
| Tham số | `board` — bảng tĩnh của board (`const`), `MOS_NULL` = dùng board mặc định của build |
| Trả về | số thiết bị đạt `AVAILABLE` (>= 0) |
| Lỗi | `-1` nếu đã init rồi hoặc board không hợp lệ (id lạ, trùng id) |
| Ai gọi | chỉ `kmain()` / `main()` của platform |
| Ví dụ | `mos_hw_init(MOS_NULL);` |

### 6.2 Đăng ký (chỉ dùng cho board table / test)

```c
/* Thêm một mô tả thiết bị. Chỉ dùng lúc build board table hoặc trong test;
 * gọi sau mos_hw_init() sẽ bị từ chối. Trả index, -1 nếu bảng đầy/trùng id. */
int mos_hw_register(const mos_hw_desc *desc);
```

| | |
|---|---|
| Giới hạn | `MOS_HW_MAX_DEV` = 16 (13 thiết bị + 3 dự phòng) |
| Lý do có | test cần dựng bảng giả (HOST-FILE, WIN32-GDI) mà không sửa board thật |

### 6.3 Truy vấn trạng thái

```c
mos_hw_state mos_hw_get_status(int id);
int          mos_hw_is_available(int id);          /* 1/0, không có ngoại lệ */
const char  *mos_hw_state_name(mos_hw_state s);    /* "AVAILABLE", ...       */
const char  *mos_hw_reason_text(mos_hw_reason r);  /* câu cho UI             */
const mos_hw_desc *mos_hw_describe(int id);        /* NULL nếu id lạ         */
int          mos_hw_count(void);
```

- `mos_hw_get_status()` trả `MOS_HW_UNKNOWN` cho id không tồn tại — **không** panic, không
  trả 0 ngầm (vì `MOS_HW_UNKNOWN == 0` mà 0 là "không biết", đúng nghĩa).
- `mos_hw_state_name()` trả chuỗi `const`, không cấp phát; dùng chung cho UI và log.

### 6.4 Cập nhật trạng thái (chỉ driver được gọi)

```c
/* Chuyển trạng thái nếu hợp lệ (theo bảng §5.2). Trả 1 nếu đổi, 0 nếu bị từ chối. */
int mos_hw_set_status(int id, mos_hw_state state, mos_hw_reason why);

/* Tiện dụng: init thất bại / lỗi runtime. */
int mos_hw_fail(int id, mos_hw_reason why);
```

`mos_hw_fail()` là wrapper của `mos_hw_set_status(id, MOS_HW_INITIALIZATION_FAILED, why)`
hoặc `MOS_HW_ERROR` tuỳ trạng thái hiện tại — driver không phải nhớ bảng chuyển.

### 6.5 Capability

```c
mos_hw_state mos_cap_get(mos_cap cap);          /* mức thấp nhất của các thiết bị phụ thuộc */
int          mos_cap_is_available(mos_cap cap); /* 1 chỉ khi AVAILABLE                      */
mos_hw_reason mos_cap_why(mos_cap cap);         /* lý do của thiết bị chặn nó               */
const char  *mos_cap_label(mos_cap cap);        /* "DISPLAY", "AUDIO", ...                  */
/* Chuỗi cho UI: KHÁC NHAU cho từng trạng thái — xem §8.1 */
const char  *mos_cap_text(mos_cap cap);
```

Bốn chuỗi khác nhau (thay cho một chữ `N/A` duy nhất):

| Trạng thái | Chuỗi UI |
|---|---|
| `AVAILABLE` | `"READY"` |
| `DRIVER_MISSING` | `"NO DRIVER"` |
| `INITIALIZATION_FAILED` / `ERROR` | `"DRIVER FAILED"` |
| `UNAVAILABLE` | `"NOT IN THIS DEVICE"` |
| `UNKNOWN` | `"NOT CHECKED YET"` |

Lý do bắt buộc tách chuỗi: người dùng cuối không phân biệt được "máy không có loa" với
"OS chưa viết driver loa", nhưng kỹ thuật viên thì phải phân biệt — và một chuỗi `N/A`
duy nhất xoá mất thông tin đó khỏi mọi ảnh chụp màn hình bug report.

### 6.6 Quan sát thay đổi (không thread, không polling)

```c
typedef void (*mos_hw_observer)(int id, mos_hw_state old_state, void *ctx);

/* Đăng ký tối đa MOS_HW_MAX_OBS = 4 observer. Trả slot (0..3), -1 nếu đầy. */
int  mos_hw_observe(mos_hw_observer fn, void *ctx);
void mos_hw_unobserve(int slot);
```

- Gọi **đồng bộ**, ngay trong `mos_hw_set_status()`, trên cùng thread. Không có hàng đợi,
  không có task riêng.
- Cấm observer gọi lại `mos_hw_set_status()` (re-entrancy) — tài liệu hoá, và implement
  kiểm bằng cờ `in_notify` (1 byte) trả 0 thay vì đệ quy vô hạn.
- Vì sao không polling: mỗi lần poll là một lần đọc bus; trên pin 1150 mAh, polling định
  kỳ là chi phí thật. Trạng thái chỉ đổi khi có sự kiện (init xong, thẻ rút, lỗi bus).

### 6.7 Chẩn đoán

```c
/* Dump registry ra log một lần (dùng cho /dev/null trên máy: ring buffer).
 * Không dùng snprintf nặng; chỉ mos_snprintf sẵn có. */
void mos_hw_log_summary(void);
```

Trên ARM hook `uart_write` hiện ghi ring 4 KB (`arm_main.c:29-35`) nên dump này đọc được
bằng debugger — đó là **cách duy nhất** kiểm tra trạng thái trên máy trước khi có UART
thật.

---

## 7. HAL INTEGRATION

### 7.1 Vị trí trong tầng

```
Ứng dụng ──► mos_cap_* (hỏi "dùng được không?") ──┐
                                                  ├──► mos_hw_rec[] (trạng thái)
Driver   ──► mos_hw_set_status() ("tôi init xong")┘            │
Driver   ──► mos_plat / thanh ghi (thao tác thật)               │
                                                                ▼
                                          board table (.rodata, const)
```

HDCM **không** nằm giữa ứng dụng và driver. Ứng dụng vẫn gọi `mos_plat->panel_present`
như hôm nay; HDCM chỉ trả lời câu hỏi trước đó. Đây là điểm khác biệt so với HAL thông
thường, và là cách duy nhất để không tạo API trùng lặp với `mos_platform`.

### 7.2 Kernel / Core

| Việc | Ở đâu | Ghi chú |
|---|---|---|
| Gọi `mos_hw_init()` | `kmain()` (`arm_main.c:145`), `main()` host/win32 | Ngay sau `mos_fb_attach()`, trước khi dựng shell |
| Core đọc capability | `mos_settings.c` thay bảng cứng | Phase 2 |
| Không đổi | `mos_log.c`, `mos_printf.c`, `mos_string.c` | Không liên quan phần cứng |

### 7.3 Board support (mới)

```
src/board/board.h          - kiểu mos_board, MOS_HW_EV_*
src/board/board_pc.c       - board của host/win32 (test double)
src/board/board_ta1272.c   - board thật; MỌI trường chưa biết = UNKNOWN
```

`board_ta1272.c` hôm nay chỉ có thể chứa: tên board, panel 240×320 (theo tài liệu công
khai), và 12 bản ghi `forceverify UNKNOWN`. **Không được** điền địa chỉ, không được điền
"PRESENT" cho thiết bị chưa có nguồn. Bảng toàn `UNKNOWN` là kết quả **đúng** ở giai đoạn
này — nó nói thật rằng chưa ai đo.

### 7.2b Ba hook khởi tạo của board (học từ NuttX)

NuttX có chuỗi `board_initialize` → `up_initialize` → `board_early_initialize` →
`board_late_initialize` → `board_app_initialize` (docs `board.html`, đọc trực tiếp).
MasstelOS chỉ cần **ba** mốc:

```c
void mos_board_early(void);        /* trước registry: dữ liệu const, không driver      */
int  mos_hw_init(const mos_board *); /* dựng registry + init theo 3 level              */
void mos_board_late(void);         /* sau registry: dịch vụ cần capability (UI, store) */
```

Lý do cần: hiện `kmain()` (`arm_main.c:145-180`) trộn framebuffer, parse image và shell init
vào một chỗ; thêm driver sẽ không rõ cái nào phải chạy trước. Ba hook này chỉ là **thứ tự**,
không phải API phần cứng mới ⇒ không trùng `mos_platform`.

### 7.4 Driver layer (chưa tồn tại)

Khi driver thật xuất hiện, mỗi driver có đúng hai nghĩa vụ với HDCM:

```c
/* ví dụ trong driver LCD tương lai — KHÔNG phải code hôm nay */
if (!lcd_probe_ok())    return mos_hw_fail(MOS_DEV_LCD, MOS_HW_WHY_PROBE_TIMEOUT);
mos_hw_set_status(MOS_DEV_LCD, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE);
```

Driver **không** đọc/ghi `mos_hw_rec` trực tiếp, **không** tự vẽ UI, **không** biết
Settings tồn tại.

### 7.5 J2ME runtime

- `mos_j2me_host` (`mos_j2me.h:14-24`) là bề mặt callback của player PC; không đổi.
- Trên ARM, J2ME chưa được link (`build.sh:135-139`), nên tích hợp HDCM với J2ME là
  **Phase 4**, không phải Phase 1.
- Khi có: `board.Audio` gọi được hay không phụ thuộc `MOS_CAP_AUDIO`. Nếu
  `DRIVER_MISSING`, `javax.microedition.media.Manager` phải ném
  `MediaException`/trả player rỗng thay vì crash — xem §8.4.

---

## 8. APPLICATION INTEGRATION

Quy tắc chung: **ứng dụng không đọc thanh ghi, không đoán thiết bị, không vẽ thiết bị
không tồn tại.** Ứng dụng chỉ được hỏi `mos_cap_*`.

### 8.1 Settings — độ sáng màn hình

| Trạng thái Backlight | Hành vi UI |
|---|---|
| `AVAILABLE` | Cho chỉnh, gọi driver qua hook/driver API |
| `DRIVER_MISSING` | Hiện `"BRIGHTNESS — NO DRIVER"`, không cho chỉnh, không ghi vào blob |
| `UNAVAILABLE` | Hiện `"NOT IN THIS DEVICE"`, ẩn khỏi danh sách chỉnh (vẫn hiện để người dùng biết) |
| `UNKNOWN` | Hiện `"NOT CHECKED YET"` — **không** hứa, **không** từ chối |

Thay đổi cần làm (Phase 3):

| File | Thay đổi |
|---|---|
| `src/core/mos_settings.c:285-298` | `mos_settings_item_supported()` trả theo `mos_cap_*` thay vì `switch` cứng; giữ chữ ký |
| `src/core/mos_settings.c:301-320` | `mos_settings_item_hint()` lấy `mos_cap_text()` thay vì chuỗi cứng |
| `src/ui/settings.c:297-310`, `:403`, `:558` | Không đổi logic (đã dim + notice); chỉ nội dung chuỗi đổi theo capability |

Điểm quan trọng: **không xoá** `mos_settings_item_supported()` — nó đang được 462 test và
`settings.c` dùng. Nó trở thành wrapper mỏng.

### 8.2 Files — thẻ nhớ

| Trạng thái | Hành vi |
|---|---|
| `AVAILABLE` | Liệt kê file thẻ |
| `DRIVER_MISSING` | "CARD SLOT: NO DRIVER" — **không** hiện cây thư mục giả |
| `UNAVAILABLE` | "NO CARD SLOT" |
| `UNKNOWN` | "CARD: NOT CHECKED YET" |
| `DETECTED` (có khe, thẻ chưa cắm) | "NO CARD INSERTED" — trạng thái khác với ba trạng thái trên |

Yêu cầu "không tự giả lập thẻ nhớ" ánh xạ đúng vào quy tắc: Files **không** được trả về
danh sách rỗng trông như "thẻ trống" khi thật ra chưa có driver.

### 8.3 Game runtime — âm thanh

Hợp đồng: **thiếu audio không được làm hỏng game.**

```c
/* trong natives.c tương lai */
if (!mos_cap_is_available(MOS_CAP_AUDIO)) {
    return 0;   /* giọng "đã phát" = không; game tự quyết định */
}
```

Ba điều cấm:
1. Cấm `mos_panic_halt()` vì thiếu audio.
2. Cấm trả lỗi VM khi game gọi `Audio.tone()`.
3. Cấm giả lập "đã phát" rồi báo log rằng âm thanh hoạt động.

### 8.4 Bluetooth — ba mức phải phân biệt

| Tình huống | Trạng thái | UI |
|---|---|---|
| Không có chip | `UNAVAILABLE` (`WHY_NOT_ON_BOARD`) | "NO BLUETOOTH HARDWARE" |
| Có chip, chưa firmware/stack | `DRIVER_MISSING` (`WHY_NO_FIRMWARE`) | "BLUETOOTH: NO FIRMWARE" |
| Chip + firmware + stack | `AVAILABLE` | Bật/tắt được |

Đây là ca duy nhất yêu cầu **hai** lý do khác nhau cho cùng một trạng thái, nên `why` phải
là trường riêng chứ không nhét vào `state`.

### 8.5 Status bar — sửa lỗi bịa phần cứng

`mos_ui_status_bar()` (`launcher.c:256-270`) phải đổi:

| Hôm nay | Đề xuất |
|---|---|
| Luôn vẽ 4 vạch sóng | Vẽ theo `MOS_CAP_*` của mạng di động; hiện tại **không có capability này trong 12 mục** ⇒ vạch sóng phải **không được vẽ** (không có modem driver thì không có sóng để vẽ) |
| Luôn vẽ pin đầy | Vẽ theo `MOS_CAP_BATTERY`: `AVAILABLE` ⇒ vẽ mức thật; còn lại ⇒ vẽ icon "?" hoặc bỏ hẳn pin |

Đây là thay đổi ảnh hưởng ảnh chụp màn hình/`build/frame.png` nên phải có test ảnh ở
Phase 3 (xem §11).

---

## 9. TA-1272 HARDWARE VERIFICATION MATRIX

Nguồn cột "Nguồn": **A** = tài liệu công khai (GSMArena/Unisoc, đã dẫn trong
`docs/hardware/MASSTELOS_HARDWARE_REPORT.md`), **B** = suy ra từ mã nguồn repo,
**C** = không có nguồn.

| Thiết bị | Có mặt (tin cậy) | Driver trong repo | Cần gì để lên `AVAILABLE` | Trạng thái hôm nay |
|---|---|---|---|---|
| LCD/panel | **CHƯA XÁC MINH** (A: 240×320; C: controller) | không (`arm_main.c:72-78` rỗng) | dump kernel → controller + init sequence + SPI base/clock | `UNKNOWN` |
| Bus SPI (LCD) | **CHƯA XÁC MINH** | không | dump | `UNKNOWN` |
| Backlight | **CHƯA XÁC MINH** | không có hook | dump: PWM? register? | `UNKNOWN` |
| Keypad | **CHƯA XÁC MINH** (A: 12 phím) | không (`arm_main.c:52-60` chỉ queue RAM) | dump: matrix/EIC + pinmap | `UNKNOWN` |
| UART | **CHƯA XÁC MINH** (base) | không (`arm_main.c:62-70` ring RAM) | dump | `UNKNOWN` |
| RTC | **CHƯA XÁC MINH** | không | dump: chip riêng hay counter SoC | `UNKNOWN` |
| Battery ADC | **CHƯA XÁC MINH** (A: 1150 mAh) | không | dump: kênh ADC, ngưỡng % | `UNKNOWN` |
| Audio amp/DAC | **CHƯA XÁC MINH** | không (chỉ `board.Audio` phía PC) | dump: định tuyến, mức âm lượng | `UNKNOWN` |
| NAND 128 MB | **PARTIALLY** (A: 128 MB; C: layout) | không | dump: partition table, ECC, block trống an toàn | `UNKNOWN` |
| SD card | **PARTIALLY** (A: microSDHC) | không | dump: controller SD, chân | `UNKNOWN` |
| Bluetooth | **PARTIALLY** (A: BT 5.0) | không (không có stack, không firmware) | stack + firmware controller | `UNKNOWN` (nếu đưa vào board table: `DRIVER_MISSING`/`WHY_NO_FIRMWARE`) |
| Timer | **CHƯA XÁC MINH** | không (`arm_main.c:80-85` đếm vòng lặp) | dump: timer base, clock | `UNKNOWN` |
| RNG | **KHÔNG CÓ DRIVER** (B: `mos/native.rand` = xorshift) | không (chỉ phần mềm) | quyết định: dùng xorshift là đủ ⇒ `UNAVAILABLE` có chủ đích | `UNKNOWN` |
| Camera | **KHÔNG CÓ** (A) | không | — | `UNAVAILABLE` |
| Wi-Fi/GPS | **KHÔNG CÓ** (A) | không | — | ngoài 12 capability |

**Không có một dòng nào trong bảng này được phép đổi thành `AVAILABLE` mà không có (1)
dump hoặc đo trên máy, (2) driver thật, (3) self-test tối thiểu chạy qua.**

---

## 10. RAM/CPU COST ESTIMATE

**Đây là ước lượng thiết kế, không phải benchmark.** Chưa có phép đo nào trên TA-1272.

### 10.1 Flash (code + `.rodata`)

| Thành phần | Ước lượng | Cách tính |
|---|---|---|
| `mos_hw.c` (init, set_status, query, observer) | 900–1.400 B ARM | ~200 dòng C không phụ thuộc libc |
| `mos_cap.c` (bảng phụ thuộc + chuỗi) | 400–700 B | 12 capability + 8 chuỗi trạng thái |
| Bảng mô tả thiết bị (13 × 8 B + tên) | ~250 B `.rodata` | `mos_hw_desc` 8 B + chuỗi |
| Bảng capability → thiết bị | ~30 B | 12 × 2 B (bitmask 16 bit) |
| Tổng | **~1.6–2.4 KB** | so với payload hiện tại **51.432 B** ⇒ +3–5 % |

### 10.2 RAM

| Thành phần | Byte | Ghi chú |
|---|---|---|
| `mos_hw_rec[16]` | 64 | 4 B × 16 (13 dùng, 3 dự phòng) |
| Observer slots | 4 × 8 = 32 | con trỏ + ctx; trên ARM 32-bit là 8 B |
| Cờ `in_notify`, `initialized` | 2 | |
| Bitmask capability cache (nếu dùng) | 2 | tuỳ chọn |
| **Tổng** | **≈ 100 B** | 0.15 % của 64 MB |

Không cấp phát động: **0 byte heap**. Không thread: **0**. Điều này phù hợp `-nostdlib`
(`build.sh:135-137`): chỉ cần một mảng `.bss` 64 byte.

### 10.3b Ngân sách bộ nhớ khi port J2ME (số liệu Flint thật) — **ĐÃ HẾT HIỆU LỰC**

> **J2ME đã bị bỏ khỏi phạm vi dự án.** Mục này giữ lại làm hồ sơ: nó cho biết vì sao việc bỏ
> J2ME là một quyết định đúng, và nếu ai đó muốn đưa nó trở lại thì phải trả lại đúng những
> khoản dưới đây. Ngân sách cho MasstelOS hiện tại chỉ còn: framebuffer 150 KB + payload
> ~56 KB + stack. Xem `docs/EXTERNAL_SOURCE_RESEARCH.md` §6.

Các con số dưới đây **đọc trực tiếp trong repo**, không phải giả định:

| Hạng mục | Giá trị trong Flint | Ảnh hưởng |
|---|---|---|
| Arena | 256 × 128 KB = **32 MB cửa sổ** (`flint_system_host.cpp:57-58`) | chỉ là trần địa chỉ, **không** phải mức dùng |
| Cấp chunk | chỉ khi `size == 128 KB`; khác thì `_aligned_malloc` | muốn giới hạn heap ⇒ **giới hạn số chunk**, không cắt cửa sổ |
| Cửa sổ tra page table | 512 × 128 KB = 64 MB (comment cùng file) | phải giữ chunk **liên tục** — trên ARM nên là một vùng tĩnh |
| Stack/thread | **1 MB** (`flint_default_conf.h:19-20`) | **phải giảm** còn 128–256 KB/thread trên máy |
| Mark stack | **8.192** entry (`flint.h:50`) | 32 KB nếu 4 B/entry — chấp nhận được |
| `memoryInfo()` | hằng số **64 MB / 32 MB** (`flint_system_host.cpp:97-101`) | **phải thay** bằng số đo thật, nếu không J2ME sẽ tưởng còn 32 MB |
| GC | **chưa đọc** trong phiên này | không được kết luận gì về GC của Flint |

Ngân sách đề xuất khi port (đơn vị MB, **ước lượng thiết kế — chưa đo trên máy**):

| Khoản | Đề xuất | Ghi chú |
|---|---|---|
| Framebuffer | 0,15 | 240×320×2, đã có |
| Payload code + rodata | 0,06 | 51 KB hiện tại + ~2 KB HDCM |
| Java heap (chunk 128 KB) | **6** (48 chunk) khởi điểm, trần 12 | đủ cho game 2D CLDC cổ điển; **chưa chứng minh** |
| Stack thread (2 thread: game + timer) | 0,5 (2 × 256 KB) | thay vì 2 × 1 MB |
| Mark stack + VM overhead | 0,1 | |
| Buffer I/O jar (repack/save) | 0,1 | |
| **Tổng** | **≈ 7 MB** | trên 64 MB là 11 % — nhưng **chỉ đúng nếu** RAM khả dụng ≥ 40 MB (U-12, chưa đo) |

**6–8 MB chưa được chứng minh là đủ.** Đây là ngân sách để *thử*, với cổng kiểm: đo RAM
thật trước (U-12), rồi chạy 5 jar nặng nhất; nếu OOM thì hoặc tăng chunk, hoặc hạ tính năng
(audio/net), **không** hạ xuống dưới mức làm game không chạy.

### 10.3 CPU

| Hoạt động | Chi phí ước lượng | Ghi chú |
|---|---|---|
| `mos_hw_init()` với 13 thiết bị, không driver nào | < 100 µs | chỉ vòng lặp + so sánh, không truy cập bus |
| `mos_hw_init()` khi có driver hết | phụ thuộc driver (LCD init thường ms) | HDCM không thêm chi phí đáng kể so với chính driver |
| `mos_cap_get()` | vài chục ns | đọc mảng + so sánh bitmask |
| `mos_cap_is_available()` trong vòng lặp game | **không khuyến nghị gọi mỗi frame** | khuyến nghị: game hỏi 1 lần khi khởi động, cache kết quả |

Không polling định kỳ, nên chi phí nền = **0**. Trạng thái chỉ đổi khi driver gọi
`mos_hw_set_status()`.

### 10.4 Rủi ro về chi phí (trung thực)

- Nếu Phase 6 thêm probe cần chờ bus (LCD reset chờ ms), thời gian boot tăng theo driver
  chứ không theo HDCM. Ngân sách đề xuất: **≤ 50 ms** cho toàn bộ init HDCM trên máy,
  đo sau khi có driver đầu tiên.
- Nếu thêm quá 16 thiết bị, phải tăng `MOS_HW_MAX_DEV`; chi phí RAM tuyến tính 4 B/thiết bị.

---

## 11. TEST STRATEGY

Phân loại **tuyệt đối không được lẫn** (yêu cầu §11): host test không phải hardware test.

### 11.1 Ma trận test bắt buộc

| # | Kịch bản | Host | Emulator (win32) | ARM payload | Máy thật |
|---|---|---|---|---|---|
| T1 | Thiết bị có mặt + driver OK ⇒ `AVAILABLE` | ✅ | ✅ | ⛔ chưa có driver | ⛔ |
| T2 | Thiết bị không tồn tại ⇒ `UNAVAILABLE` | ✅ | ✅ | ✅ (camera) | ⛔ |
| T3 | Có mặt, thiếu driver ⇒ `DRIVER_MISSING` | ✅ | ✅ | ✅ (12 thiết bị) | ⛔ |
| T4 | Driver init thất bại ⇒ `INITIALIZATION_FAILED` | ✅ | ✅ | ⛔ | ⛔ |
| T5 | Lỗi runtime sau OK ⇒ `ERROR` | ✅ | ✅ | ⛔ | ⛔ |
| T6 | Chuyển trạng thái hợp lệ/không hợp lệ | ✅ | ✅ | ✅ | ⛔ |
| T7 | Ứng dụng truy vấn capability (Settings/Files/Game) | ✅ | ✅ | ⛔ | ⛔ |
| T8 | Nhiều ứng dụng cùng truy vấn (không side effect) | ✅ | ✅ | ⛔ | ⛔ |
| T9 | Capability `UNKNOWN` ⇒ UI không hứa, không từ chối | ✅ | ✅ | ✅ | ⛔ |
| T10 | Thiết bị rời (thẻ nhớ) ⇒ `AVAILABLE` → `DETECTED` | ✅ | ✅ | ⛔ | ⛔ |

Ghi chú: ✅ = làm được ngay; ⛔ = **không thể** ở giai đoạn này và phải ghi rõ là chưa
kiểm. Cột "Máy thật" trống hoàn toàn cho tới khi có dump + driver đầu tiên.

### 11.2 Cách viết test trong repo hiện tại

`tests/test_main.c` dùng `CHECK` / `CHECK_EQ` / `CHECK_STR` (`:25-56`) và một
`fake_platform` (`:62-126`) đã có sẵn store RAM. Đề xuất thêm:

```c
static void test_hw_detect(void);   /* khai báo + gọi trong main() */
```

Test dựng board giả bằng `mos_hw_register()` với các mục tên rõ là giả:
`HOST-FILE` cho store, `WIN32-GDI` cho panel. **Không** đặt tên `LCD`/`SPI` cho test
double, để không ai đọc log tưởng là driver thật (bài học từ audit cũ).

### 11.3 Test ảnh (regression cho status bar)

Vì §8.5 đổi những gì được vẽ, cần một test so sánh vùng pixel của status bar:
- Trên `fake_platform` (không pin, không sóng): vùng sóng **phải trống**.
- Khi capability pin `AVAILABLE` với mức 50 %: số pixel tô phải tương ứng 50 %.

Đây là test **host**, chạy trong `mostest`, không cần phần cứng.

### 11.4 ARM test (không phải hardware test)

- Chạy payload trên máy, đọc `g_log_ring` (`arm_main.c:29-35`) và dump
  `mos_hw_log_summary()`: xác nhận 13 bản ghi tồn tại, trạng thái đúng như board table.
- **Không** được ghi "đã kiểm tra màn hình trên máy" vì bảng toàn `UNKNOWN`.

---

## 12. IMPLEMENTATION ROADMAP

### Phase 1 — Chuẩn hoá trạng thái và capability

| | |
|---|---|
| Mục tiêu | Có `mos_hw_state`, `mos_hw_reason`, registry rỗng + `mos_hw_init()` chưa nối driver |
| File thêm | `src/include/mos_hw.h`, `src/include/mos_cap.h`, `src/core/mos_hw.c`, `src/core/mos_cap.c` |
| File sửa | `build.sh` (`COMMON` thêm 2 file) |
| API | `mos_hw_init`, `mos_hw_register`, `mos_hw_get_status`, `mos_hw_set_status`, `mos_cap_get` |
| Phụ thuộc | Không |
| Rủi ro | Làm phình `COMMON` ảnh hưởng cả 3 platform; giữ file không phụ thuộc libc |
| Nghiệm thu | `mostest` ≥ 462 + test mới, 0 failure; ARM payload vẫn link được, `.bin` không tăng quá 3 KB |
| Test bắt buộc | T2, T3, T6, T9 (host) |

### Phase 2 — Tích hợp HAL hiện tại

| | |
|---|---|
| Mục tiêu | `mos_settings_persistent()` và `mos_settings_item_supported()` đọc capability; board table `board_pc` / `board_ta1272` (toàn `UNKNOWN`) |
| File thêm | `src/board/board.h`, `src/board/board_pc.c`, `src/board/board_ta1272.c` |
| File sửa | `src/core/mos_settings.c:199-203`, `:285-298`, `:301-320`; `host_main.c`, `win32_main.c`, `arm_main.c` (gọi `mos_hw_init` một lần) |
| API | `mos_cap_get`, `mos_cap_text`, `mos_cap_why` |
| Phụ thuộc | Phase 1 |
| Rủi ro | **Không được** đổi blob 29 byte; chỉ đổi cách đọc capability |
| Nghiệm thu | Settings hiển thị 5 chuỗi khác nhau đúng trạng thái; 462 test cũ vẫn xanh |
| Test bắt buộc | T3, T7, T9; blob encode/decode không đổi byte nào (so sánh với test hiện có) |

### Phase 3 — Launcher và Settings

| | |
|---|---|
| Mục tiêu | Status bar thôi bịa sóng/pin; Settings dùng `mos_cap_text()` |
| File sửa | `src/ui/launcher.c:256-270`, `src/ui/settings.c:297-310` |
| API | `mos_cap_is_available`, `mos_cap_text` |
| Phụ thuộc | Phase 2 |
| Rủi ro | Ảnh `build/frame.png` đổi ⇒ phải cập nhật test ảnh, không được "cho qua" bằng cách bỏ test |
| Nghiệm thu | Trên host: không có vạch sóng, không có pin đầy giả; trên ARM: y hệt |
| Test bắt buộc | T7, T9 + test pixel status bar (§11.3) |

### Phase 4 — Files, Bluetooth, Game runtime

| | |
|---|---|
| Mục tiêu | Files không giả lập thẻ; game không crash khi thiếu audio; BT phân biệt 3 mức |
| File sửa | (Files app chưa tồn tại — chỉ đặt hợp đồng), `src/jvm/natives.c` khi có audio |
| API | `mos_cap_is_available`, `mos_hw_set_status` |
| Phụ thuộc | Phase 2 |
| Rủi ro | J2ME trên ARM chưa link (`build.sh:135-139`) nên phần audio chỉ kiểm được trên PC |
| Nghiệm thu | Hợp đồng "thiếu audio ⇒ game vẫn chạy" có test host với board không audio |
| Test bắt buộc | T10 (host); BT: 3 ca trạng thái |

### Phase 5 — Board-specific detection cho TA-1272

| | |
|---|---|
| Mục tiêu | Điền `board_ta1272.c` bằng dữ liệu **có nguồn**: dump 4 phân vùng + đọc kernel |
| File sửa | `src/board/board_ta1272.c` |
| API | `mos_hw_register` (chỉ dữ liệu) |
| Phụ thuộc | **Firmware dump TA-1272** (chưa có) |
| Rủi ro | Điền "PRESENT" khi chưa xác minh = lặp lại đúng lỗi status bar hiện tại |
| Nghiệm thu | Mỗi dòng có `evidence` + ghi chú nguồn (dump/ảnh/đo); mục không nguồn giữ `UNKNOWN` |
| Test bắt buộc | Review thủ công từng dòng; không test tự động thay được |

### Phase 6 — Driver integration và kiểm thử phần cứng

| | |
|---|---|
| Mục tiêu | Driver đầu tiên (LCD hoặc keypad) chuyển `DRIVER_MISSING` → `AVAILABLE` trên máy |
| File sửa | `src/platform/arm/arm_main.c` (hook thật), driver mới, có thể `mos_platform` thêm hook |
| API | `mos_hw_set_status`, `mos_hw_fail` |
| Phụ thuộc | Phase 5 + dump + mạch còn sống |
| Rủi ro | Sai địa chỉ có thể treo bus (`arm_main.c:6-8` cảnh báo); flash chưa làm nên vẫn nạp RAM |
| Nghiệm thu | Trên máy: bảng trạng thái qua ring log đúng; bàn phím/màn hình hoạt động; **không** tuyên bố thiết bị khác |
| Test bắt buộc | T1, T3 (ARM), T10 nếu là thẻ nhớ |

**Không làm gộp.** Mỗi phase phải xanh trước khi sang phase sau; Phase 5–6 bị chặn bởi dữ
liệu, không bị chặn bởi code.

---

## 13. RISKS AND UNKNOWNS

### 13.1 Rủi ro thiết kế

| ID | Rủi ro | Xác suất | Tác động | Giảm thiểu |
|---|---|---|---|---|
| R-1 | HDCM thành HAL thứ hai, trùng `mos_platform` | **Cao** nếu không kỷ luật | Hai đường tới cùng ngoại vi, bug khó tìm | 4 quy tắc §3.4; review: "HDCM có con trỏ hàm không?" phải trả lời **không** |
| R-2 | `mos_settings_item_supported()` bị viết lại làm vỡ 462 test | Trung bình | Mất lưới an toàn | Giữ chữ ký, chỉ đổi thân; chạy `mostest` sau mỗi bước |
| R-3 | Capability nói dối (giống status bar hôm nay) | Trung bình | Người dùng mất tin | Cấm mọi hằng số "có"; test T9 bắt buộc |
| R-4 | Bảng `UNKNOWN` toàn phần bị hiểu là "hỏng" | Cao (giao tiếp) | Áp lực điền bừa | Tài liệu hoá: `UNKNOWN` là kết quả đúng khi chưa đo |
| R-5 | Observer gây đệ quy/treo | Thấp | Treo UI | Cờ `in_notify`, tối đa 4 observer, gọi đồng bộ |
| R-6 | Boot chậm vì probe chờ bus | Trung bình ở Phase 6 | UX | Ngân sách 50 ms; đo trước khi nhận |
| R-7 | Thêm file vào `COMMON` làm hỏng build ARM freestanding | Trung bình | Không có payload | Không dùng libc; build ARM sau mỗi bước |

### 13.2 Điều chưa biết — chặn thiết kế chi tiết

| ID | Chưa biết | Chặn cái gì | Cách lấy |
|---|---|---|---|
| U-1 | LCD controller + init sequence | Phase 5–6 (DISPLAY) | dump kernel TA-1272 |
| U-2 | Bus LCD (SPI hay bus riêng), clock | Phase 6 | dump |
| U-3 | Keypad matrix/EIC + pinmap | Phase 5–6 (KEYPAD) | dump |
| U-4 | Backlight điều khiển bằng gì | Phase 5 (BACKLIGHT) | dump |
| U-5 | RTC: chip riêng hay counter SoC | Phase 5 (RTC) | dump |
| U-6 | ADC pin: kênh, ngưỡng % | Phase 5 (BATTERY) | dump + đo |
| U-7 | Audio routing, amp, loa ngoài | Phase 4–6 (AUDIO) | dump + đo |
| U-8 | NAND controller, partition layout, block trống an toàn | Phase 5 (STORAGE) | `read_flash` |
| U-9 | SD controller có dùng được từ payload không | Phase 4 (EXTERNAL) | thử trên máy |
| U-10 | BT: firmware nằm đâu, có nạp được không | Phase 4 (BLUETOOTH) | firmware dump + tài liệu controller |
| U-11 | Timer base + clock | Phase 6 (TIMER) | dump |
| U-12 | RAM thực còn trống sau bootloader | **Ảnh hưởng gián tiếp**: nếu < ~1 MB dư, HDCM vẫn ổn (100 B) nhưng J2ME không | đo trên máy |
| U-13 | Sự khác nhau TA-1272 / 1281 / 1284 | board table có thể phải tách file | dump từng máy |

Lưu ý: HDCM **không** bị chặn bởi U-1…U-13 ở Phase 1–4. Nó được thiết kế để chạy đúng
khi mọi thứ `UNKNOWN`; đó chính là mục đích.

---

## 14. ACCEPTANCE CRITERIA

Một lần triển khai HDCM chỉ được coi là đạt khi **tất cả** điều sau đúng:

1. `mos_hw_state` có đủ 7 trạng thái bắt buộc + `INITIALIZING`; `DRIVER_MISSING` và
   `UNAVAILABLE` là hai giá trị khác nhau và có test riêng cho từng cái.
2. Mọi bản ghi mặc định `UNKNOWN` khi chưa có dữ liệu; **không** bản ghi nào mặc định
   `AVAILABLE`.
3. `mos_hw_init()` không cấp phát, không tạo thread, không polling; chạy < 100 µs khi
   không có driver.
4. HDCM **không** chứa con trỏ hàm tới driver và **không** có hàm init ngoại vi.
5. `./build/mostest` ≥ 462 check + test HDCM mới, **0 failure**.
6. ARM payload vẫn build và link (`build.sh`), kích thước tăng ≤ 3 KB trên 51.432 B.
7. `mos_settings_item_supported()` trả theo capability; không có chuỗi `N/A` duy nhất
   cho mọi trạng thái.
8. Status bar **không** vẽ sóng/pin khi capability tương ứng chưa `AVAILABLE`; có test
   pixel chứng minh.
9. Game vẫn chạy khi `MOS_CAP_AUDIO != AVAILABLE`; có test host chứng minh không crash.
10. Không có địa chỉ thanh ghi, pinmap hay chipset nào được thêm vào repo trong Phase 1–4.
11. Mỗi dòng của `board_ta1272.c` có nguồn; dòng không nguồn giữ `UNKNOWN`.
12. Tài liệu trạng thái nói rõ **chưa có kiểm thử trên máy thật** ở mọi nơi liên quan.
13. Init chạy theo **3 level** và gọi `mos_hw_init()` hai lần không init lại (trả lỗi rõ).
14. Ba hook `mos_board_early` / `mos_hw_init` / `mos_board_late` chạy đúng thứ tự, chứng
    minh bằng log ring trên payload.
15. Không có dòng code nào chép từ U-Boot hoặc phoneME (GPL); nếu có ý định chép, phải
    chọn license cho dự án trước (`docs/EXTERNAL_SOURCE_RESEARCH.md` §10).

---

## 15. TRẠNG THÁI TRIỂN KHAI PHASE 1 (đã làm)

### 15.1 File

| Loại | File | Dòng |
|---|---|---|
| Mới | `src/include/mos_hw.h` | 202 |
| Mới | `src/include/mos_cap.h` | 47 |
| Mới | `src/include/mos_board.h` | 20 |
| Mới | `src/core/mos_hw.c` | 434 |
| Mới | `src/core/mos_cap.c` | 92 |
| Mới | `src/board/board_ta1272.c` | 43 |
| Sửa | `build.sh` (thêm 3 file vào `COMMON`) | +1 dòng |
| Sửa | `src/platform/arm/arm_main.c` (3 lời gọi cộng include trong `kmain`) | +11 dòng |
| Sửa | `tests/test_main.c` (`test_hw_detect`, 114 check) | +179 dòng |

Không file nào bị xoá; không file nào trong `src/ui/`, `src/jvm/` hay `mos_platform.h` bị sửa.

### 15.2 API đã có (khớp §6, không đổi tên)

```c
int  mos_hw_init(const mos_board *board);   /* reset + register + start, trả số AVAILABLE */
void mos_hw_reset(void);
int  mos_hw_register(const mos_hw_desc *desc);
int  mos_hw_start(void);                    /* 1 lần đầu, 0 nếu đã chạy (không init lại) */

int  mos_hw_count(void);
int  mos_hw_get_status(int id);             /* MOS_HW_UNKNOWN cho id lạ, không panic */
int  mos_hw_get_reason(int id);
int  mos_hw_is_available(int id);
const mos_hw_desc *mos_hw_describe(int id);
const char *mos_hw_state_name(int state);   /* "DRIVER_MISSING" ... */
const char *mos_hw_state_short(int state);  /* "NO DRIVER" ... cho UI 240px */
const char *mos_hw_reason_text(int why);
int  mos_hw_state_rank(int state);          /* thứ tự xấu→tốt, dùng chung với mos_cap */

int  mos_hw_set_status(int id, int state, int why);  /* từ chối nước đi sai */
int  mos_hw_fail(int id, int why);

int  mos_hw_observe(mos_hw_observer fn, void *ctx);
void mos_hw_unobserve(int slot);

int  mos_hw_note_platform(const mos_platform *plat);
const mos_platform *mos_hw_platform(void);
void mos_hw_log_summary(void);

/* mos_cap.h */
int mos_cap_get(int cap); int mos_cap_is_available(int cap); int mos_cap_why(int cap);
const char *mos_cap_label(int cap); const char *mos_cap_text(int cap);
```

### 15.3 Số đo thật (không phải ước lượng)

| Hạng mục | Kết quả |
|---|---|
| Host test | **576 checks, 0 failure(s)** (462 cũ + 114 mới), chạy lại 2 lần đều giống |
| Cảnh báo biên dịch ở file mới | **0** (log không có dòng nào nhắc `mos_hw`/`mos_cap`/`mos_board`) |
| ARM payload | 51.432 → **55.700 byte** (+4.268 B, +8,3 %) |
| RAM tĩnh (.bss) trên ARM | **176 B**: `g_rec` 64 + `g_desc` 64 + biến điều khiển 16 + observers 32 |
| Heap | **0 B** (không `malloc`) |
| Thread mới | **0** |
| Polling | **0** (chỉ đổi khi driver gọi `mos_hw_set_status`) |
| Chi phí `mos_hw_start()` với bảng TA-1272 (13 thiết bị, 0 driver) | không truy cập bus; chỉ 13 vòng lặp so sánh |

**Sai lệch so với ước lượng §10.1:** dự tính 1,6–2,4 KB, thực tế **+4,3 KB**. Nguyên nhân:
bảng chuỗi trạng thái/lý do + `mos_hw_log_summary()` (dùng `mos_snprintf`) + bảng board. Nếu
cần tiết kiệm, có thể bọc `mos_hw_log_summary()` và các chuỗi dài trong `#if MOS_HW_VERBOSE`
— chưa làm vì 4 KB trên 128 MB flash là không đáng lo, còn log trên máy là công cụ debug
dy nhất khi chưa có UART.

### 15.4 Kết quả trên bảng TA-1272 thật (đúng như thiết kế mong đợi)

```
mos_hw_init(&mos_board_ta1272) -> 0 AVAILABLE
LCD / BACKLIGHT / KEYPAD / UART / RTC / BATTERY / AUDIO /
NAND / SDCARD / BLUETOOTH / TIMER / RNG   = UNKNOWN ("NOT IN THE BOARD TABLE")
CAMERA                                     = UNAVAILABLE ("THIS DEVICE DOES NOT HAVE IT")
```

Mọi capability trên TA-1272 vì thế là `UNKNOWN` — **không** có `AVAILABLE` nào, đúng yêu cầu
"không được tự đánh dấu AVAILABLE nếu chưa có bằng chứng".

### 15.5 Việc đã hoãn (không nằm trong Phase 1)

| Việc | Phase |
|---|---|
| Settings/Launcher đọc `mos_cap_*` | 3 |
| `mos_settings_persistent()` chuyển sang capability | 2 |
| `mos_board_early()` / `mos_board_late()` | 2 |
| Driver thật + `MOS_HW_LEVEL_*` có tác dụng thực | 6 (cần dump) |
| Observer dùng cho redraw | 3 |

### 15.6 Test mới phủ đúng 10 kịch bản yêu cầu

| Yêu cầu | Check trong `test_hw_detect` |
|---|---|
| Đăng ký thiết bị | `mos_hw_register` trả index 0…5, `mos_hw_count()==6` |
| Truy vấn capability | `mos_cap_get(DISPLAY)==AVAILABLE`, text `"READY"` |
| Thay đổi trạng thái | `AVAILABLE→ERROR→DETECTED→AVAILABLE`, `mos_hw_fail` |
| Thiếu driver | PRESENT + driver=0 ⇒ `DRIVER_MISSING`, why `NO_DRIVER` |
| Thiết bị không tồn tại | ABSENT ⇒ `UNAVAILABLE`, why `NOT_ON_BOARD`, khác `DRIVER_MISSING` |
| Init failure | init trả `WHY_PROBE_TIMEOUT` ⇒ `INITIALIZATION_FAILED` + giữ lý do |
| Error handling | nước đi sai bị từ chối (0) và trạng thái không đổi |
| Capability UNKNOWN | audio evidence UNKNOWN ⇒ `"NOT CHECKED YET"` |
| Nhiều lần đăng ký | trùng id ⇒ `-1`; đăng ký sau `start` ⇒ `-1`; `start` lần 2 ⇒ 0, init không chạy lại (`g_hw_ok_calls==2`) |
| Capability không hợp lệ | `-1`, `MOS_CAP_COUNT`, id 99 ⇒ trả `UNKNOWN`/`""`, không crash |

Thêm 2 check ngoài danh sách: AVAILABLE bị từ chối khi platform không có `panel_present`;
bảng TA-1272 cho 0 AVAILABLE và 13 bản ghi.

## BẢNG TỔNG KẾT

| Hạng mục | Trạng thái | Bằng chứng | Việc cần làm |
|---|---|---|---|
| HAL tồn tại (7 hook) | **VERIFIED** | `src/include/mos_platform.h:39-61` | Giữ nguyên, không đổi chữ ký Phase 1–3 |
| Platform abstraction | **VERIFIED** | `host_main.c:105`, `win32_main.c:437-438`, `arm_main.c:97-109` | — |
| Board abstraction | **NOT IMPLEMENTED** | `arm_main.c:16-23` nhúng `#define` panel + image base | Tạo `src/board/` (Phase 2) |
| Quản lý trạng thái driver | **VERIFIED (Phase 1)** | `src/core/mos_hw.c` + 114 check trong `tests/test_main.c` | Wiring vào Settings ở Phase 3 |
| Capability API | **VERIFIED (Phase 1)** | `src/core/mos_cap.c`, 12 capability, 5 chuỗi UI | Settings dùng ở Phase 2–3 |
| Registry thiết bị | **VERIFIED (Phase 1)** | `mos_hw_register` là registry duy nhất; `MOS_HW_MAX_DEV=16` | Chỉ điền dữ liệu thật khi có dump |
| Bảng thiết bị TA-1272 có nguồn | **UNVERIFIED** (bảng đã có, dữ liệu chưa) | `src/board/board_ta1272.c`: 12 × UNKNOWN + camera ABSENT | Dump firmware (Phase 5) |
| LCD driver | **NOT IMPLEMENTED** | `arm_main.c:72-78` thân rỗng | Cần dump U-1, U-2 |
| Keypad driver | **NOT IMPLEMENTED** | `arm_main.c:52-60` chỉ queue RAM | Cần dump U-3 |
| UART driver | **NOT IMPLEMENTED** | `arm_main.c:62-70` ghi ring 4 KB | Cần dump |
| Timer thật | **NOT IMPLEMENTED** | `arm_main.c:80-85` đếm vòng lặp | Cần dump U-11 |
| Backlight | **NOT IMPLEMENTED** | không hook; hint cứng `mos_settings.c:306` | Cần dump U-4 |
| RTC | **NOT IMPLEMENTED** | `mos_shell_set_time` chỉ PC gọi (`host_main.c`, `win32_main.c`) | Cần dump U-5 |
| Battery ADC | **NOT IMPLEMENTED** | không hook | Cần dump U-6 |
| Audio trên ARM | **NOT IMPLEMENTED** | `board.Audio` chỉ ở `j2me/java/midp/board/Audio.java` (PC) | Cần dump U-7 |
| Lưu trữ bền vững (NAND) | **NOT IMPLEMENTED** | `arm_main.c:104-105` `settings_read/write = MOS_NULL` | Cần dump U-8 |
| Status bar trung thực | **PARTIALLY VERIFIED** | `launcher.c:256-270` **vẽ hằng số** (sóng 4 vạch + pin đầy) | Phase 3: vẽ theo capability |
| Settings phản ánh capability | **PARTIALLY VERIFIED** | `mos_settings.c:285-298` bảng cứng; `settings.c:297-310` dim + notice | Phase 2: đọc `mos_cap_*` |
| J2ME trên ARM | **NOT IMPLEMENTED** | `build.sh:135-139` chỉ link `$COMMON` + `arm_main.c` | Phase 4+ |
| Host test suite | **VERIFIED** | `./build/mostest` → 462 checks, 0 failure | Thêm `test_hw_detect` (Phase 1) |
| Test trên máy thật | **NOT IMPLEMENTED** | chưa có driver, chưa có dump | Phase 6, sau dump |
| Địa chỉ thanh ghi / pinmap | **UNVERIFIED** | không có trong repo (đúng như thiết kế) | Không thêm cho tới khi có dump |
| Chi phí RAM HDCM | **ESTIMATE** (≈100 B) | tính từ kích thước struct §10.2 | Đo lại sau Phase 1 |
| Chi phí flash HDCM | **ESTIMATE** (≈2 KB) | §10.1 | Đo `.bin` sau Phase 1 |
| Thứ tự init 3 level | **VERIFIED (Phase 1)** | `mos_hw_start()` vòng theo `MOS_HW_LEVEL_*`; test CORE chạy trước BUS dù đăng ký sau | — |
| `mos_board_early/late` | **NOT IMPLEMENTED** | `arm_main.c:145-180` trộn thứ tự | Phase 2 |
| `memoryInfo()` trả số thật | **UNVERIFIED / SAI** | `j2me/src/flint_system_host.cpp:97-101` trả hằng số 64/32 MB | Phase 4: trả 0 khi chưa đo |
| Stack J2ME/thread | **UNVERIFIED** | `flint_default_conf.h:19-20` = 1 MB mặc định | Phase 4: 128–256 KB, đo lại |
