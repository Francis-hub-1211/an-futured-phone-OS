# MCR — Thumb và sửa bộ giải mã ARM (2026-12-16)

## 1. Mục tiêu

Trình thông dịch chỉ chạy được ARM (A32). Avengers gọi hàm Thumb. Mục tiêu của
đợt này: chạy được Thumb, và sửa các lệnh ARM bị giải mã sai mà không báo lỗi.

## 2. Nguyên nhân gốc lỗi Avengers (STRONGLY_SUPPORTED)

Đoạn code ở `0x113c74`:

```
add  r0, r1, #0x12
blx  0x11f6a0        ; hàm Thumb, tính độ dài
mov  r2, r0          ; r2 = độ dài cho memcpy
bl   0x11f314        ; memcpy(r6, r1+0x12, r2)
```

`blx <label>` có mã điều kiện `1111`. Bộ giải mã cũ đưa mã này vào hàm kiểm tra
điều kiện. Hàm đó trả 0 cho `1111`, nên lệnh bị **bỏ qua im lặng**. Hàm Thumb
không chạy, `r0` vẫn là con trỏ `0x04001682`, và con trỏ đó thành độ dài
memcpy.

Số liệu khớp với log fault cũ:

| | Giá trị |
|---|---|
| Byte đã chép (0x02010000 − 0x02000c0c) | 0xF3F4 |
| r2 đã giảm (0x04001682 − 0x03ff2286) | 0xF3FC |
| Chênh lệch | 8 byte (vòng lặp trừ r2 trước khi ghi) |

Test `arm-v5te` số 1 tái hiện đúng đoạn này. Với bộ giải mã cũ, test cho ra
`r2 = 0x04001682`, đúng như trong log.

Chưa kiểm chứng: chưa chạy lại Avengers.vxp (file game không có trong repo).
Hàm Thumb `0x11f6a0` có thể dùng lệnh mà MCR chưa hỗ trợ; nếu vậy, giờ nó sẽ
dừng với `MCR_ARM_ERR_THUMB` và PC rõ ràng thay vì chạy sai.

## 3. Các lệnh ARM bị chạy sai mà không báo lỗi (đã sửa)

| Lệnh | Bộ giải mã cũ làm gì |
|---|---|
| `blx <label>`, mọi lệnh cond `1111` | bỏ qua như điều kiện sai |
| `UMULL/SMULL/UMLAL/SMLAL` | chạy như lệnh data-processing, ghi sai thanh ghi |
| `SMULxy/SMLAxy/SMULWy/SMLAWy/SMLALxy` | chạy như TST/TEQ/CMP/CMN, không ghi gì |
| `CLZ`, `MRS`, `MSR`, `QADD/QSUB/QDADD/QDSUB` | chạy như data-processing |
| `SWPB` | rơi vào nhánh data-processing |
| `LDRD/STRD` | từ chối (đã có mã dừng), nay đã cài |
| `ROR` theo thanh ghi khi Rs = 0 | thực hiện RRX (sai), nay giữ nguyên giá trị |
| `ROR` theo thanh ghi khi Rs ≥ 32 | dịch bit với số âm/quá lớn (hành vi không xác định trong C) |
| `SVC` có điều kiện (`svcne`) | luôn gọi, bỏ qua điều kiện |
| Không gian media (bit 25 và bit 4 = 1) | đọc như `LDR` có dịch thanh ghi |
| `LDR pc` / `LDM {..pc}` với bit 0 = 1 | xoá bit 0, ở lại ARM (ARMv5T phải chuyển Thumb) |
| SVC trả về LR có bit 0 = 1 | xoá bit 0, ở lại ARM |

Chương trình `prog.c` biên dịch **chỉ ARM** cũng cho kết quả sai với bộ giải mã cũ
(`fixmul`, dùng `SMULL`). Vì vậy game chỉ dùng ARM cũng có thể tính sai số. Đây là
nghi vấn cần kiểm tra với Aladdin và Asphalt (chưa kiểm chứng).

Lệnh nào MCR vẫn chưa biết thì dừng với `MCR_ARM_ERR_OPCODE` và PC, không đoán.

## 4. Thumb

File mới `src/mcr/exec/mcr_thumb.c`. Bit T của CPSR chọn bộ giải mã.

- Toàn bộ tập lệnh Thumb ARMv5T, gồm cặp `BL/BLX`, `PUSH/POP`, `LDMIA/STMIA`,
  `SVC`.
- Một số lệnh 16-bit của ARMv6/v7 không thể nhầm: `SXTH/SXTB/UXTH/UXTB`,
  `REV*`, `CBZ/CBNZ`, lệnh hint.
- Lệnh Thumb-2 32-bit (trừ BL/BLX), `IT`, `BKPT`, `CPS`, `SETEND`: dừng với
  `MCR_ARM_ERR_THUMB`.
- Interworking: `BX`, `BLX` (thanh ghi và nhãn), `LDR pc`, `LDM/POP {pc}`, SVC
  trả về, và callback có địa chỉ lẻ trong `mre_event_call`.

`mre_event_call` trước đây trả `MCR_ERR_UNSUPPORTED` cho callback địa chỉ lẻ. Nay
callback Thumb chạy được.

## 5. Kiểm chứng

| Mức | Trạng thái |
|---|---|
| CODE IMPLEMENTED | có |
| BUILD PASSED | có (gcc 13 và clang 18 trên Linux; ARM payload bằng clang + lld) |
| UNIT TESTED | có |
| HOST TESTED (game thật) | **chưa** — không có file .vxp |
| GAMEPLAY / DEVICE VERIFIED | **chưa** |

Test:

- `arm-v5te`: 12 nhóm test tay, mỗi nhóm ghi rõ bộ giải mã cũ làm sai thế nào.
  Mã lệnh lấy từ `llvm-mc`.
- `thumb`: 6 nhóm (cặp BL, push/pop, nhánh điều kiện, Thumb-2 bị từ chối, IT,
  `LSRS/ASRS #32`, SVC từ Thumb trả về ARM).
- `arm-programs`: `tests/mcr/armprog/` biên dịch cho ARMv5TE thành 3 ảnh: ARM,
  Thumb, và ARM→Thumb→ARM(SVC). Mỗi ảnh chạy với 3 bộ input. Kết quả so với
  cùng mã C chạy trực tiếp trên PC. Ảnh nằm trong
  `tests/mcr/armprog_fixture.h`; tạo lại bằng `tools/mkarmprog.sh`.
- Kiểm tra ngược: chạy bộ test mới với bộ giải mã cũ ra 59 lỗi trên 1007 check.
  Cố ý làm hỏng 8 chỗ trong code mới (dấu LDRSH, carry ADC, offset nhánh,
  LSR #32, SMULL, bit 0 khi SVC trả về ở cả ARM và Thumb, writeback LDMIA):
  test bắt được cả 8.
- Chạy `mcrtest` và `mostest` dưới ASan + UBSan (gcc): không có lỗi.

Kết quả: `mostest` 576/0, `mcrtest` 1007/0, `mcrpacktest` 45/0.

## 6. Việc tiếp theo

1. Chạy lại 5 game bằng `mredbg3`. Lệnh build `mredbg3.exe` phải thêm
   `src/mcr/exec/mcr_thumb.c`.
2. Avengers: xem hàm Thumb `0x11f6a0` giờ chạy tới đâu.
3. Aladdin, Asphalt, Assassin's Creed: chạy lại để xem fault cũ có liên quan tới
   các lệnh ARM bị giải mã sai không (nhất là `SMULL/UMULL`).
4. Tank City: chạy lại toàn bộ bài test để kiểm tra hồi quy.
