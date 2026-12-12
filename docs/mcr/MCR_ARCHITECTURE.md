# MCR — Kiến trúc (v0.1)

Mức tin cậy: **A** cho phần code + test trong repo, **B** cho kết luận về định dạng VXP,
**C** cho mọi con số RAM/CPU của máy thật TA-1272 (chưa đo được).

## 1. MCR là gì

MCR = runtime tương thích MRE/VXP nằm trong MasstelOS. Nó:

- đọc và kiểm tra file VXP (ELF32 LE, `.vm_res`, symbol `vm_entry`);
- nạp metadata và bảng tài nguyên;
- quản lý vòng đời ứng dụng (mở, chạy, tạm dừng, tiếp tục, đóng);
- cung cấp 6 hàm `vm_*` có chữ ký đã xác minh, gắn vào framebuffer/keypad của MasstelOS;
- cấp phát bộ nhớ bằng arena + pool cố định, reset một lần khi đóng app.

MCR **không** phải HAL thứ hai và **không** chứa địa chỉ thanh ghi, chân GPIO, bus SPI.
Mọi tác động phần cứng đi qua `mos_plat` (`src/include/mos_platform.h`) hoặc qua
`mos_fb` (`src/include/mos_fb.h`). MCR không gọi `malloc`, không dùng libc.

## 2. Tầng

```
ứng dụng MRE (VXP)                 <- dữ liệu, không tin cậy
        |  vm_* (6 hàm)
   MREApi        api/mcr_api.c
        |
 AppLifecycle + AppManager + AppLoader      loader/mcr_app.c
        |                       |
 ExecutionBackend          VXPParser / VXPValidator / VXPMetadata
 backend/mcr_backend.c     parser/mcr_parser.c, parser/mcr_validate.c
        |
 GraphicsBridge  KeypadBridge  FileSystemBridge  TimerService  ResourceManager
 graphics/       input/        filesystem/       core/         resources/
        |
 MemoryManager (arena + pool bitmap)   memory/mcr_mem.c
        |
 mos_plat / mos_fb  <- MasstelOS HAL (không phải MCR)
```

Diagnostics (`diagnostics/mcr_diag.c`) chỉ đọc trạng thái, không sở hữu gì.

## 3. File và module

| # | Module | Header | Source | Trạng thái |
|---|--------|--------|--------|-----------|
| 1 | VXPParser | `mcr_vxp.h` | `parser/mcr_parser.c` | IMPLEMENTED |
| 2 | VXPValidator | `mcr_vxp.h` | `parser/mcr_validate.c` | IMPLEMENTED |
| 3 | VXPMetadata | `mcr_vxp.h` | `parser/mcr_parser.c` | IMPLEMENTED |
| 4 | AppManager | `mcr_app.h` | `loader/mcr_app.c` | IMPLEMENTED |
| 5 | AppLoader | `mcr_app.h` | `loader/mcr_app.c` | IMPLEMENTED |
| 6 | ExecutionBackend | `mcr_backend.h` | `backend/mcr_backend.c` | INTERFACE_ONLY (backend thật BLOCKED) |
| 7 | MREApi | `mcr_api.h` | `api/mcr_api.c` | PARTIAL (6/14) |
| 8 | GraphicsBridge | `mcr_gfx.h` | `graphics/mcr_gfx.c` | IMPLEMENTED |
| 9 | KeypadBridge | `mcr_input.h` | `input/mcr_input.c` | IMPLEMENTED |
| 10 | FileSystemBridge | `mcr_fs.h` | `filesystem/mcr_fs.c` | PARTIAL |
| 11 | TimerService | `mcr_time.h` | `core/mcr_time.c` | IMPLEMENTED |
| 12 | AudioBridge | `mcr_audio.h` | `audio/mcr_audio.c` | INTERFACE_ONLY |
| 13 | ResourceManager | `mcr_res.h` | `resources/mcr_res.c` | PARTIAL |
| 14 | MemoryManager | `mcr_mem.h` | `memory/mcr_mem.c` | IMPLEMENTED |
| 15 | AppLifecycle | `mcr_app.h` | `loader/mcr_app.c` | IMPLEMENTED |
| 16 | MCRDiagnostics | `mcr_diag.h` | `diagnostics/mcr_diag.c` | IMPLEMENTED |

Tầng thực thi MRE dùng bộ thực thi ARM `exec/mcr_arm.c` và 10 module runtime trong
`runtime/mre_*.c` (loader, API registry, memory, graphics, event, input, timer, resource,
lifecycle, runtime manager). Kiến trúc và bảng RAM: `MRE_RUNTIME_ARCHITECTURE.md`.

Ghi chú trung thực: AppManager, AppLoader và AppLifecycle nằm chung một file
(`loader/mcr_app.c`) vì cả ba thao tác trên cùng struct `mcr_runtime`. Chúng có
interface riêng trong header nhưng không tách file.

## 4. Trạng thái ứng dụng

```
        mcr_app_open()                  mcr_app_start()
FREE --------------> LOADED ---------------------> RUNNING
                       |  (parse/validate sai,          |  mcr_app_pause()
                       |   backend từ chối)            v
                       +------------> FAILED        PAUSED
                                        |              |  mcr_app_resume()
                                        |              +--> RUNNING
                                        +-- mcr_app_close() --> FREE
```

- `FAILED` luôn kèm `refusal` (chuỗi tĩnh, không cấp phát) để UI hiện lý do.
- `mcr_app_close()` gọi `mcr_gfx_shutdown` + `mcr_mem_arena_reset` + kiểm leak pool.
- Chỉ một app ở `RUNNING` tại một thời điểm (`mcr_app_current`), phù hợp máy 1 màn hình.

## 5. Backend thực thi

| Tên | `can_run` | `start` | Trạng thái | Ghi chú |
|-----|-----------|---------|-----------|---------|
| `mre-elf-arm` | VXP hợp lệ | trả `MCR_ERR_UNSUPPORTED` | BLOCKED | thiếu interpreter ARM + MRE kernel call |
| `host-test` | luôn nhận | chạy | PARTIAL | chỉ dùng trong test, đăng ký sau cùng |
| `none` | từ chối hết | — | NOT_IMPLEMENTED | lưới an toàn cuối bảng |

Thứ tự đăng ký: `mre-elf-arm`, `none`, rồi `host-test` (khi `mcr_runtime_allow_test(1)`).
Vì vậy ở bản release, VXP thật luôn nhận `MCR_ERR_UNSUPPORTED` **có lý do**, chứ không
bị chạy sai. Không có backend nào giả vờ tương thích.

## 6. Quyền sở hữu bộ nhớ

| Vùng | Ai cấp | Ai trả |
|------|--------|--------|
| Arena (bump) | `mcr_mem_alloc` | `mcr_mem_arena_reset` khi đóng app |
| Pool slot (bitmap) | `mcr_mem_pool_get` | `mcr_mem_pool_put` (đúng module) |
| Pixel của layer | arena, gắn vào `mcr_layer` | `mcr_gfx_delete_layer` |
| Ảnh VXP đã mount | người gọi `mcr_runtime_mount` | người gọi (MCR chỉ đọc) |
| Bảng API | `static const` | không giải phóng |

`mcr_mem_check_leaks()` trả số slot còn sống; test dùng nó sau mỗi lần đóng app.

## 7. Điều MCR không làm (v0.1)

- Không thực thi mã MRE (xem `MCR_IMPLEMENTATION_STATUS.md`, mục BLOCKED).
- Không giải nén tài nguyên (chưa có bằng chứng định dạng nén trong VXP mẫu).
- Không đọc/ghi FAT hay phân vùng; `mcr_fs` chỉ đọc từ ảnh trong RAM do người gọi đưa.
- Không tạo long-press/repeat cho keypad (chưa xác minh ngưỡng thời gian của MRE).
- Không phát âm thanh (chưa có hook HAL âm thanh).
