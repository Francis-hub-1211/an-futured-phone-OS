# MRE Runtime — kiến trúc (MasstelOS)

Ngày: 2026-12-12. Phạm vi: subsystem MRE/VXP trong MasstelOS, sau Phase 5 (ARM engine).
Nhãn bằng chứng dùng trong tài liệu: **CONFIRMED**, **STRONGLY_SUPPORTED**, **INFERRED**,
**UNKNOWN**. Mọi con số RAM dưới đây đo bằng `sizeof` trên build host, không phải ước lượng.

## 1. Mục tiêu

- Chạy file `.vxp` của MediaTek MRE trên MasstelOS, dùng ARM engine có sẵn.
- Tách mỗi chức năng thành một module C riêng, không gộp một file.
- Không chiếm RAM khi không chạy VXP; trả hết bộ nhớ khi app đóng.
- Không bịa prototype `vm_*`; không copy code GPL từ MREmu; không sửa file game.

## 2. Tầng và luồng gọi

```
             file .vxp (dữ liệu, không tin cậy)
                      |
        mre_loader.c  : container -> RO/RW/ZI + vùng guest
                      |
   mre_runtime.c  : state machine + cửa SVC  (*)
      |        |        |         |        |         |
  mre_api.c  mre_gfx  mre_mem  mre_res  mre_timer  mre_event / mre_input
      |                                   |
  bảng registry                    mcr_arm.c (interpreter A32)
                      |
        screen buffer (RGB565) -> mos_fb (platform blit)
```

`(*)` Ba số SVC, giống hệt harness `tools/mcr_host/mcr_host.py`:

| SVC | Nghĩa |
|---|---|
| `0x123456` | semihosting; `r0 = 0x18` là SYS_EXIT |
| `0x700001` | `vm_get_sym_entry(tên)`; trả địa chỉ trampoline |
| `0x800000 \| idx` | một import; handler đặt `r0` rồi trả về LR |

## 3. Module

| # | Module | File | Trạng thái | Bằng chứng |
|---|---|---|---|---|
| 1 | Runtime Manager | `src/mcr/runtime/mre_runtime.c` | IMPLEMENTED | chạy thật 4211 lệnh |
| 2 | VXP Loader | `src/mcr/runtime/mre_loader.c` | IMPLEMENTED | layout khớp harness; 55 resource |
| 3 | API Registry | `src/mcr/runtime/mre_api.c` | PARTIAL (22 dòng, xem matrix) | 2 import gọi thật |
| 4 | Memory Manager | `src/mcr/runtime/mre_mem.c` | IMPLEMENTED | test: align 8, chặn vượt heap |
| 5 | Graphics Bridge | `src/mcr/runtime/mre_gfx.c` | PARTIAL (fill/rect/clip/color) | test + logic theo harness |
| 6 | Event Dispatcher | `src/mcr/runtime/mre_event.c` | PARTIAL (chỉ ghi nhận callback) | harness ghi 3 callback |
| 7 | Input Bridge | `src/mcr/runtime/mre_input.c` | PARTIAL (hàng đợi, chưa giao) | chưa có ABI sự kiện |
| 8 | Timer Service | `src/mcr/runtime/mre_timer.c` | PARTIAL (ghi nhận, chưa tick) | harness ghi interval + cb |
| 9 | Resource Manager | `src/mcr/runtime/mre_res.c` | IMPLEMENTED | 55 resource có tên + offset |
| 10 | Application Lifecycle | `src/mcr/runtime/mre_lifecycle.c` | IMPLEMENTED | test chuyển trạng thái |
| 11 | ARM Execution Backend | `src/mcr/exec/mcr_arm.c`, `src/mcr/exec/mcr_thumb.c` | IMPLEMENTED (ARMv5TE + Thumb, có interworking; chưa Thumb-2) | unit test + chương trình C biên dịch thật |

Header: `src/include/mre_runtime.h` (công khai), `src/include/mre_internal.h` (nội bộ).

## 4. Bố cục bộ nhớ guest

| Vùng | Địa chỉ | Kích thước |
|---|---|---|
| image (RO + RW + ZI) | `0x00100000` | 512 KiB |
| stub SVC + trampoline import | `0x00200000` | 16 KiB |
| idle (`b .`) | `0x002F0000` | 4 B |
| context (5 word ở `data-0x80`) | `0x01FFF000` | 4 KiB |
| data (`sl`) | `0x02000000` | 64 KiB |
| stack | `0x02100000` | 64 KiB |
| heap (bump) | `0x04000000` | 1 MiB |
| screen RGB565 240×320 | cuối backing block | 150 KiB |

Stack được để **0** (không tô `0xAB` như harness). Lý do có bằng chứng: khi tô `0xAB`,
app rẽ nhánh khác tại lệnh `0x131cd4` và ghi vào `0xABABABAB`; với 0, app trả về sạch.

## 5. Lifecycle

```
EMPTY --open--> LOADED --run--> RUNNING --(app returns / SYS_EXIT)--> STOPPED --close--> EMPTY
                                  |                                       
                                  +--(lỗi giải mã, bộ nhớ, SVC)--> FAULT --close--> EMPTY
```

- `PAUSED` chưa dùng: chưa có entry point tạm dừng đã xác minh.
- Mọi chuyển trạng thái ghi một chuỗi lý do (`mre_runtime_reason`).
- `close` bỏ tham chiếu mọi vùng guest; backing block do người gọi giữ.

## 6. Boot integration (thiết kế)

- Boot **không** cấp phát gì cho MRE. `mre_runtime_backing_bytes()` chỉ trả con số.
- Khi người dùng mở một `.vxp`, launcher cấp backing block (1,79 MiB) từ arena MCR,
  gọi `mre_runtime_init` rồi `mre_runtime_open`.
- Khi app đóng: `mre_runtime_close` + trả block về arena. Không còn tham chiếu nào.
- App native của MasstelOS không đi qua MRE; hai bên chỉ chia sẻ `mos_fb` và keypad.
- Trạng thái hiện tại: đường `--vxp` của emulator đã dùng đúng API này; launcher UI
  chưa nối (phase 5 trong bảng kế hoạch).

## 7. RAM

| Thành phần | Byte | Ghi chú |
|---|---:|---|
| `sizeof(mre_runtime)` | 11.352 | chỉ cấu trúc trạng thái, không có pixel |
| backing block | 1.878.016 | 1,79 MiB, cấp khi mở app |
| — image | 524.288 | trần, thực tế 231.244 RO + 76 RW + 5.360 ZI |
| — heap | 1.048.576 | bump, reset một lần khi đóng |
| — screen | 153.600 | RGB565 240×320 |
| — data + stack + ctx + stub | 155.648 | |
| `mre_api_state` (96 import) | 6.944 | nằm trong cấu trúc trên |

Tổng khi chạy một app: **~1,80 MiB**; khi không chạy: **0 B** (không cấp backing).

## 8. ARM compatibility (A32)

| Nhóm lệnh | Trạng thái |
|---|---|
| data processing + shift + nhánh có điều kiện | CONFIRMED |
| `ldr/str` (imm, reg, byte, halfword, có dấu) | CONFIRMED |
| `ldm/stm` (IA/IB/DA/DB, `!`, `^` chưa) | CONFIRMED cho dạng phổ biến |
| `b`, `bl`, `bx`, `blx <reg>` | CONFIRMED |
| `mul`, `mla`, `umull/smull` | CONFIRMED (test) |
| `swp` | CONFIRMED (test) |
| `svc` | CONFIRMED |
| Thumb | **không** — dừng với `MCR_ARM_ERR_THUMB` |
| coprocessor (CP15, VFP) | **không** — dừng với `MCR_ARM_ERR_OPCODE` |
| MMU, cache | **không** |

Không tuyên bố "tương thích ARM đầy đủ": mới là tập con đo được trên file thật.

## 9. Kế hoạch và trạng thái

| Phase | Nội dung | Trạng thái |
|---|---|---|
| 1 | Nghiên cứu tài liệu, container, API audit | XONG (docs/mcr/*) |
| 2 | Parser + validator + memory + lifecycle | XONG |
| 3 | Graphics bridge + input + timer | XONG (partial) |
| 4 | Graphics backend + báo cáo | XONG |
| 5 | ARM engine + chạy lệnh thật | XONG (`7253aef`) |
| 6 | Tách MRE Runtime thành 10 module + registry | **XONG (commit này)** |
| 7 | Giao sự kiện thật (keyboard/pen/sysevt) khi có ABI | CHƯA |
| 8 | Timer tick trong run loop | CHƯA |
| 9 | Nối launcher UI + boot lazy init | CHƯA |
| 10 | `vm_get_time`, `vm_get_tick_count` bằng `mos_plat` | CHƯA |

## 10. Chưa hỗ trợ (ghi rõ để không hiểu nhầm)

- Không vẽ được gì từ Tank City: app thoát sau 4211 lệnh, trước khi vẽ (xem §11).
- Layer MRE chỉ là handle giả; không có pixel của layer.
- Callback đã ghi nhận nhưng chưa gọi: thiếu bộ tham số đã xác minh.
- Timer chưa phát; không có tick source.
- Input chỉ xếp hàng, chưa giao cho guest.
- Không có Thumb, không có VFP, không có MMU.

## 11. Bằng chứng từ lần chạy thật (commit này)

```
$ ./build/mosemu.exe --vxp "D:/Downloads/Tank City 240x320.vxp" --vxp-insns 200000
mre: qvm.tank.qv by GMobi, 55 resource(s), ro 231244 rw 76 zi 5360
mre:   call vm_get_time                   (0210ff9c,00200100,00000000,00000000) = 00000000
mre:   call vm_app_log                    (0210fe80,00200108,0210fe8a,00000000) = 00000000
mre: app returned to its entry caller after 4211 instructions, 2 api call(s),
     2 import(s), 1 unanswered, 0 pixel(s)
```

Kết quả này **giống hệt** bản trước khi tách module: tách file không đổi hành vi.

Điểm lệch với harness tham chiếu (sau khi harness cũng để stack = 0): lệnh 3975,
`0x131500` (`beq` trong vòng quét chuỗi). Harness đi tiếp 50.231 lệnh / 484 lần gọi API;
OS dừng ở 4211. Nguyên nhân còn **UNKNOWN** — cần so chuỗi lệnh dài hơn.
