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

## 7. Môi trường CPU lúc gọi entry (nghiên cứu Bridge.cpp)

Nguồn: `XimikBoda/MREmu`, nhánh `master`, commit
`48a30d32cafbfd5ff4300106212ae04c0dfcb2bb` (2026-12-09). Đã đọc toàn bộ
`MREngine/Bridge.cpp` (660 dòng), phần liên quan của `MREngine/ArmApp.cpp`,
`MREngine/Cpu.cpp`, `MREngine/Memory.cpp`, `MREngine/Memory.h`. Đây là mã của một
**emulator desktop dùng Unicorn**, không phải loader của MediaTek. Mọi kết luận dưới
đây nói về **MREmu**, không phải về firmware thật.

Nhãn: **VERIFIED** = đọc trực tiếp trong source; **INFERRED** = suy ra từ luồng gọi,
có giải thích; **UNKNOWN** = không có bằng chứng trong source.

### 7.1 Luồng gọi tới entry

```
ArmApp::start()                     ArmApp.cpp:253
  data_base = mem + segments + 0x80         :260
  heap_base = data_base + rw + zi            :262
  heap_limit = heap_base + 2 KiB             :263
  p = Bridge::vm_get_sym_entry("vm_get_sym_entry")   :255
  Bridge::ads_start(entry, p, data_base, heap_base, heap_limit, 3072)  :266
    |
    +-- Bridge.cpp:568  ads_start(uint32_t entry, uint32_t p, uint32_t data_base,
                                  uint32_t heap_base, uint32_t heap_limit,
                                  uint32_t stack_size)
          write r9 = data_base                        :569
          block = data_base - 0x80                    :571
          push idle_p ; push 0                        :573-574
          ctx[5] = {SP, p, heap_base, heap_limit, stack_size}  :578-584
          memcpy(block, ctx, 20)                      :586-589
          run_cpu(entry, 0)                           :591
            |
            +-- run_cpu(adr, n=0, ...)                :594
                  (không ghi r0..r3 vì n = 0)         :600-604
                  LR = idle_p                         :607
                  uc_emu_start(adr, idle_p & ~1, 0, 0) :613
```

Bằng chứng A: `ads_start` chỉ ghi **r9** rồi gọi `run_cpu(entry, 0)`. Với `n = 0`,
vòng lặp ở dòng 600-604 không chạy, nên **không** thanh ghi r0-r3 nào bị đặt.

### 7.2 Bảng thanh ghi tại thời điểm nhảy vào entry (nhánh zipped ADS)

| Thanh ghi | Giá trị | Mức | Bằng chứng |
|---|---|---|---|
| r0 | không đặt | VERIFIED là không đặt | `Bridge.cpp:591` gọi `run_cpu(entry, 0)`; `:600-604` không chạy |
| r1-r3 | không đặt | VERIFIED là không đặt | như trên |
| r4-r8 | không đặt | VERIFIED là không đặt | không có `write_reg` nào cho các thanh ghi này |
| **r9** | **= data_base** | **VERIFIED** | `Bridge.cpp:569` |
| r10 | không đặt | VERIFIED là không đặt | — |
| r11 | không đặt | VERIFIED là không đặt | không có `write_reg(R11)`; app tự đặt `r11 = r0 - 1` ở offset 0x10 |
| r12 | không đặt | VERIFIED là không đặt | — |
| **SP** | **= đỉnh stack - 8** | **VERIFIED** (tương đối) | `:573-574` đẩy 2 word; đỉnh stack ở `Cpu.cpp:295` |
| **[SP]** | 0 | **VERIFIED** | `:574` `put_to_reg(uc, 0)` |
| **[SP+4]** | idle_p | **VERIFIED** | `:573` `put_to_reg(uc, (uint32_t)idle_p)` |
| **LR** | **= idle_p** (`| 1` = Thumb) | **VERIFIED** | `:607`; `idle_p` tạo ở `:557` |
| PC | = entry | VERIFIED | `:613` |
| CPSR | không ghi ở nhánh thường | **VERIFIED là không ghi** | không có `write_reg(CPSR)` ngoài nhánh `GDB` (`:626-631`) |
| Trạng thái ARM/Thumb | **ARM** (entry chẵn) | **INFERRED** | `uc_emu_start` của Unicorn chọn state theo bit 0 của địa chỉ; entry = `offset_mem` chẵn (`ArmApp.cpp:266`). Không có dòng nào trong MREmu đặt T bit cho nhánh này |

Ghi chú quan trọng: **r0-r3 không mang tham số**. Ứng dụng không nhận context qua
thanh ghi. Đây là điểm khác với ARM EABI thông thường, và là lý do không được suy ra
ABI từ tài liệu ARM.

### 7.3 Context mà app nhận (VERIFIED rằng MREmu ghi; UNKNOWN ai đọc)

`ads_start` ghi 5 word vào `data_base - 0x80` trước khi nhảy:

| Offset | Giá trị | Nguồn |
|---|---|---|
| `[data_base-0x80]` | SP tại thời điểm ghi (= đỉnh stack - 8) | `Bridge.cpp:576,579` |
| `+4` | con trỏ `vm_get_sym_entry` | `:580` |
| `+8` | heap_base | `:581` |
| `+12` | heap_limit | `:582` |
| `+16` | stack_size = 3072 (ADS) | `:583`, `ArmApp.cpp:15` |

Vùng 0x80 này được tính vào `reserved_size` (`ArmApp.cpp:239`), tức MREmu chừa chỗ
cho nó. **UNKNOWN**: dòng code nào của app đọc 5 word đó. Trong 26 word đầu của
Tank City không thấy `ldr` với offset âm từ r9. Có thể nó được đọc ở chỗ khác, hoặc
chỉ dùng cho app do SDK khác tạo.

### 7.4 Stack

| Câu hỏi | Trả lời | Mức | Bằng chứng |
|---|---|---|---|
| Stack của emulator | **128 KiB** | VERIFIED | `Cpu.cpp:22` `stack_size = 128 * 1024` |
| Cấp phát | `shared_malloc(stack_size)` | VERIFIED | `Cpu.cpp:235` |
| SP ban đầu | đỉnh stack (cao nhất) | VERIFIED | `Cpu.cpp:295` `SP = stack_p + stack_size` |
| SP khi vào entry | đỉnh - 8 | VERIFIED | 2 lần `put_to_reg` = 2 lần `SP -= 4` (`:65-70`) |
| Alignment | **8 byte** | VERIFIED (emulator) | `Memory.h:59` `shared_malloc(..., align = 8)`; `stack_size` là bội của 8 |
| Stack size báo cho app | **3072** | VERIFIED | `ArmApp.cpp:15`, truyền qua `:266`, ghi vào context `+16` |
| Stack size thật bị giới hạn? | **không** | VERIFIED | không có kiểm tra nào; `stack_size` chỉ là số ghi vào context |

### 7.5 LR và cách app "thoát"

- `LR = idle_p`, và `idle_p = ADDRESS_TO_EMU(func_ptr + func_count*2) | 1`
  (`Bridge.cpp:557`). Bit 1 nghĩa là địa chỉ **Thumb**.
- `uc_emu_start(adr, idle_p & ~1, 0, 0)` (`:613`) dừng khi PC chạm `idle_p & ~1`.
- Vì vậy `bx lr` của app (hoặc `mov pc, lr`) là **kết thúc phiên chạy**, không phải
  trở về hàm C. MREmu đọc `r0` sau đó làm giá trị trả về (`:659`).

### 7.6 Cách app gọi `vm_*` (VERIFIED)

- `vm_get_sym_entry(name)` trả `(func_ptr + i*2) | 1` (`Bridge.cpp:492-501`): địa chỉ
  của một stub 2 byte, có bit Thumb.
- Stub được ghi là `bxlr` (`:552`), và một hook `UC_HOOK_CODE` bắt mọi lần chạy trong
  vùng stub (`:559-560`, `:537-545`). Hook suy ra chỉ số hàm từ địa chỉ:
  `ind = (address - func_ptr) / 2`.
- Muốn gọi đúng, MREmu giả định tham số API nằm ở **r0-r3, sau đó là stack**
  (`read_arg`, `Bridge.cpp:88-93`). Đây là bằng chứng cho ABI của lời gọi **từ app
  vào `vm_*`**, không phải ABI lúc entry.

### 7.7 Khác biệt giữa các loại app

| Loại | Cách gọi | Thanh ghi | Mức |
|---|---|---|---|
| ELF thường | `run_cpu(entry, 3, vm_get_sym_entry_p, 0, 0)` (`ArmApp.cpp:269`) | r0=p, r1=0, r2=0 | VERIFIED |
| ADS (không nén) | cùng nhánh trên | r0=p, r1=0, r2=0 | VERIFIED |
| zipped ADS (Tank City) | `ads_start(...)` | r9=data_base, context ở data_base-0x80 | VERIFIED |
| Khác nhau theo phiên bản MRE (tag 0x11) | không thấy xử lý | — | UNKNOWN |

### 7.8 Câu hỏi còn UNKNOWN

1. r0-r8, r10-r12 thực tế chứa gì lúc entry (MREmu không đặt, nên là giá trị còn lại
   của lần chạy trước — không xác định).
2. Giá trị cờ CPSR lúc entry (chỉ suy ra T bit = 0).
3. Có dòng code nào trong app đọc context ở `data_base-0x80` không.
4. Firmware MRE thật có ghi context giống vậy không (MREmu là emulator, không phải
   loader gốc).
5. Ứng dụng có yêu cầu stack 8-byte alignment trên máy thật không.
6. Có khác biệt giữa app ADS và RVCT/GCC ở phần entry không (chỉ thấy một nhánh).
7. `idle_bin` là lệnh gì (2 byte). Chưa đọc `ARModule`/`Cpu` chỗ định nghĩa.

### 7.9 MasstelOS phải tái tạo gì để tương thích

Chỉ những mục **VERIFIED** mới được dùng làm yêu cầu:

1. Đặt **r9 = data_base** trước khi nhảy. (B)
2. Cấp một **stub kết thúc** và đặt **LR** trỏ vào đó (có bit Thumb), để `bx lr` của
   app dừng phiên chạy và trả quyền cho MCR.
3. Chuẩn bị stack **8-byte aligned** tại đỉnh; SP = đỉnh - 8; `[SP]=0`,
   `[SP+4]=idle`.
4. Ghi context 5 word tại `data_base-0x80` đúng thứ tự (SP, p, heap_base,
   heap_limit, stack_size). Dù chưa biết ai đọc, ghi đúng rẻ hơn là đoán sai.
5. `vm_get_sym_entry` trả con trỏ **có bit 0 = 1** (Thumb) tới stub, và các hàm
   `vm_*` nhận tham số theo **r0-r3 rồi stack**.

Không đưa vào yêu cầu: giá trị r0-r12 khác, CPSR, nội dung `idle_bin`, vì chưa có
bằng chứng.

### 7.10 Điều kiện dừng của nghiên cứu này

- Không tìm được loader gốc của MediaTek trong source công khai → mọi kết luận chỉ
  đúng cho **MREmu**, không đúng cho firmware. Ghi nhận là giới hạn, không suy diễn
  thêm.
- Không sửa code C/C++ của MasstelOS trong đợt này; không thêm API, không executor.
- Bước tiếp theo vẫn là mục 5: giải mã đầy đủ 30 lệnh đầu và kiểm tra `SVC`.
