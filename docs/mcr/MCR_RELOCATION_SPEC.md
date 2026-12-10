# MCR — Đặc tả relocation của Tank City (mức PARTIAL)

Đây là phần **chưa** hiểu hết. Tài liệu ghi rõ cái gì đã đo, cái gì chỉ suy ra.
**Không** implement loader relocation dựa trên tài liệu này.

## 1. Vì sao cần

Khối code 231.244 byte không phải ELF, không có `.rel.dyn`. Nó tự sửa con trỏ ở
đoạn khởi động (offset 0). MREmu nhánh zipped ADS đặt `entry = base` và **không**
làm gì thêm; nghĩa là app tự lo. Muốn chạy, MCR phải nạp RO ở một địa chỉ biết
trước và để đoạn khởi động tự sửa — hoặc làm đúng việc đó hộ nó.

## 2. Dữ liệu đo được (A)

```
code size       231.244 (0x3874C)
word 0          e28f80c8   add r8, pc, #0xc8     -> r8 = 0xd0
word 1          e8980003   ldm r8, {r0, r1}
tại 0xd0        u32 0x00038640
tại 0xd4        u32 0x00038664
```

Sau khi cộng base `r8 = 0xd0`:

```
vùng relocation = [0x38710, 0x38734)   = 36 byte
```

36 byte đó (9 word, little-endian):

```
0x38710: 00000000 00000000 00000000
0x3871C: 0000003D 00000002 0000004C
0x38728: 00000089 0000004E 00000000
```

Vòng lặp đọc **12 byte một lần** (`ldmia r0!, {r4,r5,r6}`) rồi dừng khi `r4 == r5`.
Vậy có 3 bản ghi 12 byte: `(0,0,0)`, `(0x3D,2,0x4C)`, `(0x89,0x4E,0)`.

## 3. Vòng lặp làm gì (A cho lệnh, B cho ý nghĩa)

```asm
001c  e8b00070  ldmia r0!, {r4, r5, r6}
0020  e1540005  cmp   r4, r5
0024  0afffffa  beq   0x1c          ; gặp bản ghi rỗng thì sang bản ghi kế
0028  e3140001  tst   r4, #1
002c  1084400b  addne r4, r4, r11   ; r11 = r8 - 1
0030  e3150001  tst   r5, #1
0034  1085500b  addne r5, r5, r11
0038  e3150002  tst   r5, #2
003c  10855009  addne r5, r5, r9    ; r9 = base thứ hai
0040  e3c55003  bic   r5, r5, #3    ; bỏ 2 bit thấp
0044  e2566010  subs  r6, r6, #16
0048  28b4108c  ldmcsia r4!, {r7, r12}
004c  28a5108c  stmcsia r5!, {r7, r12}
0050  8afffffb  bhi   0x44
0054  e1b06e86  lsls  r6, r6, #29
0058  28b4000c  ldmcsia r4!, {r2, r3}
005c  28a5000c  stmcsia r5!, {r2, r3}
0060  44947004  ldrmi r7, [r4], #4
0064  44857004  strmi r5, [r4], #4  ; (đọc thô; cần kiểm lại thanh ghi)
```

Cái chắc chắn: có hai base (`r8`, `r9`), chọn theo bit 0 và bit 1 của từ dữ liệu; sau
đó một vòng sao chép 16 byte/lần từ `r4` sang `r5`, phần dư 4 byte xử lý riêng. Đây
là **chép dữ liệu đã relocation** từ vùng nguồn sang vùng đích, không phải cộng base
vào từng con trỏ.

Hệ quả: bảng 12 byte nhiều khả năng là `(src, dst, count)`:
`(0x3D, 2, 0x4C)` — nhưng nếu là offset thì 0x3D và 2 nằm sát nhau, và count 0x4C = 76
**đúng bằng kích thước RW image**. Đó là một trùng hợp đáng chú ý, chưa đủ kết luận.

## 4. Điều đã loại trừ

- **Không** phải `.rel.dyn` của ELF: không có section header, không có `r_info`.
- **Không** phải kiểu cộng base cho mọi word: có vòng sao chép.
- **Không** phải `__rt_lib_init` của ARM: không có bảng `__aeabi_*`.
- Không có dấu hiệu `SWI`/`SVC` trong đoạn khởi động.

## 5. Cần thêm gì mới kết luận được

1. Đọc `MREmu/MREngine/Bridge.cpp` (`ads_start`, `run_cpu`) để biết loader đặt r9,
   r11, sp thế nào. Đây là mảnh còn thiếu quan trọng nhất.
2. Giải mã đầy đủ 30 lệnh đầu (đã có 26 word) bằng một disassembler (Capstone) để
   chắc chắn thanh ghi và điều kiện.
3. Đối chiếu giá trị 0x3D/0x4C với vùng RW 76 byte: nếu app chép 76 byte từ một chỗ
   sang chỗ khác thì giả thuyết `(src, dst, len)` đúng.
4. Thử trên bản sao trong RAM: nạp, đặt base, chặn trước lệnh `bl`, xem địa chỉ.

## 6. Trạng thái trong MCR

- `mcr_container`: đọc được vị trí/kích thước hai khối. **IMPLEMENTED**.
- Relocation: **NOT IMPLEMENTED**. Không có code nào trong MCR sửa con trỏ.
- Backend: **BLOCKED** — thiếu cả relocation và executor.

Không viết loader "đoán" relocation. Một loader sai sẽ chạy code đã hỏng và làm
người đọc tin rằng file không chạy được vì lý do khác.
