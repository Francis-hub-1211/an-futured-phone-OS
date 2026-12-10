# MCR — Nghiên cứu nguồn sâu (2026-12-10)

Mức tin cậy: **A** = đọc trực tiếp source/mã hoặc đo trên file thật; **B** = suy ra từ
mã; **C** = chưa kiểm chứng.

Mục tiêu: xác định **chính xác** cách một file `.vxp` thật (Tank City 240x320) được
đóng gói, khối code bên trong là gì, và MCR cần gì để đọc nó. Tài liệu này chỉ ghi
những gì đã đọc/đo; phần không đọc được ghi rõ.

## 1. Nguồn đã đọc thực sự

| Nguồn | Đã lấy | Commit/bản | Mức |
|---|---|---|---|
| `XimikBoda/TinyMRESDK` | cây file đầy đủ (Git tree), `PackApp/main.cpp` toàn bộ, `PackRes/main.cpp` toàn bộ | tree `aa53f475a1571de8290bd0cf5d6e41173659f67b` | A |
| `XimikBoda/MREmu` | `MREngine/ArmApp.cpp` toàn bộ, `LICENSE` (GPL-2.0), danh sách file `MREngine/`, `docs/` | nhánh `master` | A |
| RE Stack Exchange câu hỏi 30490 | toàn bộ câu hỏi + câu trả lời + bình luận | trang công khai, 2022-06-08 | A |
| `raspiduino/mre-sdk` thảo luận #1 | toàn bộ 4 bình luận | 2022-09-05 | A |
| `fplinux` UMS9117 | **chưa đọc** | — | C |
| `raspiduino/mre-sdk` source/header | **chưa đọc** | — | C |
| `XimikBoda/CmakeMreTemplate` | **chưa đọc** | — | C |
| `UstadMobile/ustadmobile-mre` | **chưa đọc** | — | C |
| `BitcoinComfy/BitcoinMRE` | **chưa đọc** | — | C |

Nói thẳng: bốn repo cuối **chưa được đọc** trong đợt này. Mọi kết luận dưới đây không
dựa vào chúng. Không có kết luận nào được lấy từ README mà không đối chiếu source.

## 2. Kết quả lớn nhất: file Tank City khớp đúng một nhánh mã có thật

`MREmu/MREngine/ArmApp.cpp` có hàm `check_format()`:

```cpp
if (!memcmp(buf.data() + 1, "ELF", 3)) return true;
if (buf[0] == 0x78)                       // zlib
    switch (buf[1]) { case 0x01: case 0x5E: case 0x9C: case 0xDA: return true; }
```

Tức MREmu **công nhận** hai dạng file: ELF và zlib. Tank City có `78 DA` → dạng zlib.

Trong `preparation()`, nhánh `is_zipped` (tag 0x22) đọc:

```cpp
uint32_t elf_info_size = *(uint32_t*)(file_context.data() + tags.tags_offset - 4);
if (elf_info_size != sizeof(compress_ads_elf_info)) return false;
compress_ads_elf_info* info =
    (compress_ads_elf_info*)(file_context.data() + tags.tags_offset - 4 - elf_info_size);
uncompress(mem_location, &dL, file_context.data() + info->ro_offset, info->ro_size);
uncompress(mem_location + info->org_ro_size, &dL,
           file_context.data() + info->rw_offset, info->rw_size);
resources.vm_res_offset = info->res_offset;
resources.vm_res_size   = info->res_size;
entry_point = offset_mem;
```

với struct 9 trường u32: `ro_offset, ro_size, org_ro_size, rw_offset, rw_size,
org_rw_size, zi_size, res_offset, res_size`.

Đo trên Tank City (A):

```
tại 0x57500 (ngay trước tags): 0x00000024 = 36 = sizeof(compress_ads_elf_info)
tại 0x574DC..0x574FF (36 byte):
  0x00000000 ro_offset        = 0
  0x0001765A ro_size          = 95.834   (đúng bằng độ dài stream zlib đầu)
  0x0003874C org_ro_size      = 231.244  (đúng bằng output giải nén)
  0x0001765A rw_offset        = 95.834
  0x0000002B rw_size          = 43
  0x0000004C org_rw_size      = 76
  0x000014F0 zi_size          = 5.360
  0x00017685 res_offset       = 95.877
  0x0003FE57 res_size         = 261.719
```

Khớp **chín trên chín** trường. Đây là bằng chứng A, không phải phỏng đoán: bố cục
container của Tank City chính là dạng "zipped ADS" mà MREmu mô tả, và bản thân file
mang tag 0x21 = 5 ("svxp (ADS)") + tag 0x22 = 1 (is_zipped) theo đúng bảng
`filetypes` của `PackApp/main.cpp`.

## 3. TinyMRESDK nói gì (A)

`PackApp/main.cpp` (13.351 byte, đọc toàn bộ) cho biết:

- VXP "chuẩn" = file ELF đầu vào (`-a`) + section `.vm_res` chứa file `.res`
  (`PackRes`), sau đó là **tags**: lặp `u32 id, u32 size, bytes`, kết thúc bằng id 0.
- Cuối file là `add_end()`:
  `{0xB4,'V','D','E','1','0',0x01,0x00,0x00,0x00}` + 64 byte chữ ký + `u32 tags_pos`
  + 8 byte 0. Tổng **86 byte**. Tank City có đúng khối này ở `0x57714`.
- Bảng tag mà PackApp ghi: 0x01 developer, 0x02 appid, 0x03 certid, 0x04 name,
  0x05 version, 0x0F RAM (KB), 0x10 độ phân giải, 0x11 phiên bản MRE engine,
  0x12 IMSI, 0x13 danh sách API (cặp u32 id + 1, id = 5000 + i), 0x16 input mode,
  0x18 background, 0x19 tên 3 ngôn ngữ, 0x1C rotate, 0x21 file type, 0x22 is zipped,
  0x23 UCS2, 0x25, 0x29, 0x00 end.
- **Không** có bước nén trong PackApp: nó ghi ELF trần. Nghĩa là file Tank City
  **không** do PackApp tạo ra; nó do một packer khác tạo theo cùng hệ tag.

`PackRes/main.cpp` cho biết `.res` = các bản ghi `name\0 + u32 offset + u32 size`,
kết thúc bằng chuỗi rỗng, rồi `u32 mre-2.0 offset + u32 reserved`, rồi dữ liệu.
Comment trong file ghi rõ MRE 2.0 resource chưa hỗ trợ. Tank City dùng đúng khuôn
này nhưng tên là `1.dat … 54.dat` + `_VREAppLogo30.img`.

## 4. MREmu nói gì thêm (A)

- Nạp ELF: đọc section `ER_RO`, `ER_RW`, `ER_ZI` (ADS) hoặc segment (GCC), rồi áp
  `.rel.dyn`/`.rel.plt` với hai loại: `0x17` (R_ARM_RELATIVE: cộng base) và
  `0x02`/`0x16` (ABS32/JUMP_SLOT: ghi 0). MREmu cảnh báo relocation lệch 4 byte sẽ
  làm loader ARMv5TE hỏng bộ nhớ.
- Nạp dạng zipped ADS: **không** áp relocation ELF; chỉ `uncompress()` hai khối,
  đặt `entry_point = base`, cấp heap tối thiểu 2 KiB và stack 3 KiB.
- RAM app: `mem_size = max(1 MiB, tag_ram * 1024)`; Tank City khai 800 KB → MREmu
  cấp 1 MiB.
- Sau khi nạp, MREmu gọi `Bridge::vm_get_sym_entry("vm_get_sym_entry")` rồi
  `Bridge::ads_start(entry, vm_get_sym_entry_p, data_base, heap_base, heap_limit,
  ADS_STACK_SIZE)`. Nghĩa là app **tự** xin địa chỉ hàm `vm_*` qua con trỏ
  `vm_get_sym_entry` mà loader truyền vào — không cần bảng import tĩnh.

## 5. Bằng chứng ngoài (A)

- RE.SE 30490: một VXP khác (Asphalt 6) cũng là "zlib compressed data" với **hai**
  stream zlib ở offset 0 và 0x1E194, kèm ảnh GIF; câu trả lời nói app phải ký
  (IMSI hoặc RSA) mới chạy trên Nokia S30+. Điều này khớp cấu trúc 2 stream của
  Tank City.
- mre-sdk discussion #1: VXP cho giả lập Windows là **x86**, VXP cho máy là **ARM**;
  sau khi build cho máy phải ký. Nghĩa là không được lấy VXP trong SDK Windows làm
  mẫu định dạng.

## 6. Kết luận cho MCR

1. Container Tank City = **zipped ADS**: 2 stream zlib + thư mục resource + info
   9 trường + tags + khối kết thúc 86 byte có chữ ký. **Đã xác minh A**.
2. Executable bên trong **không phải ELF**: không có `7f ELF` ở bất kỳ đâu trong
   231.244 byte. Nó là ARM32 (ARM state) tự relocation khi khởi động. **A**.
3. Vì vậy `mcr_vxp_parse` (chỉ nhận ELF) là **đúng** khi từ chối file này; cần một
   module riêng. Đã thêm `mcr_container` + `mcr_inflate`.
4. Loader thật sự khả thi: giải nén 2 khối, zero BSS, đặt base, truyền
   `vm_get_sym_entry`. Nhưng cần 59 hàm `vm_*` và một cách chạy code ARM — xem
   `MCR_UMS9117_BACKEND.md`. Trạng thái: **BLOCKED**.
5. Giấy phép: TinyMRESDK **MIT** (README nói vậy; file LICENSE 1.066 byte chưa đọc
   toàn văn — mức B); MREmu **GPL-2.0** (đã đọc LICENSE). MCR **không** chép code từ
   hai repo này; chỉ dùng làm tài liệu đối chiếu. Xem `MCR_LICENSE_AUDIT.md`.
