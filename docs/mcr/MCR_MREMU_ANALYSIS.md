# MCR — Phân tích MREmu

Nguồn: `https://github.com/XimikBoda/MREmu`, nhánh `master`. Đã đọc **toàn bộ**
`MREngine/ArmApp.cpp` (6.881 byte) và `LICENSE`. Đã xem danh sách file của
`MREngine/` và `docs/`. **Chưa** đọc `Bridge.cpp`, `Memory.cpp`, `MREngine/MREApi/*`,
`Tests/*`.

License: **GPL-2.0** (đọc file LICENSE, bản đầy đủ). Hệ quả: **không** được chép code
vào MCR nếu MCR phát hành theo giấy phép khác. Tài liệu này chỉ mô tả hành vi.

## 1. Kiến trúc (theo file, mức B)

```
MREmu/MREmu.cpp              khung ứng dụng desktop
MREngine/App.cpp             mô tả app
MREngine/ArmApp.cpp          nạp ELF / nạp zipped ADS  <- đọc hết
MREngine/Bridge.cpp          cầu sang CPU (QEMU) + vm_get_sym_entry
MREngine/Memory.cpp          heap của app
MREngine/MREApi/*            cài đặt vm_* (nhiều file)
MREngine/ARModuleBin.h       460 KB, có vẻ là module ARM nhúng
deps/                        imgui, mresdk, miniz, ...
```

Thư viện dùng: ELFIO (đọc ELF), miniz (`uncompress`), QEMU (chạy ARM), Capstone
(disassembly), imgui (UI). Đây là **emulator desktop** dùng CPU thật (QEMU), không
phải interpreter tự viết. Không thể mang sang UMS9117.

## 2. Điểm quan trọng nhất: hai dạng VXP (A)

```cpp
bool ArmApp::check_format(App* app) {
    if (buf.size() < 10) return false;
    if (!memcmp(buf.data() + 1, "ELF", 3)) return true;
    if (buf[0] == 0x78)                        // zlib
        switch (buf[1]) { case 0x01: case 0x5E: case 0x9C: case 0xDA: return true; }
    return false;
}
```

- Dạng ELF: `7f 45 4c 46` (MREmu kiểm tra từ byte 1, hơi lạ, nhưng tương đương).
- Dạng zlib: 4 giá trị FLG hợp lệ. Tank City là `78 DA`.

Sau đó `preparation()` chia hai nhánh theo `tags.is_zipped()`.

### 2.1 Nhánh không nén (ELF)

- `is_ads` (tag file type ADS): đọc section `ER_RO`, `ER_RW`, `ER_ZI`; nạp vào
  `mem_location` từ offset 0x8000; `entry = mem + (e_entry - er_ro_vaddr)`.
- Ngược lại: nạp theo program header vào `mem + p_vaddr`; `entry = mem + e_entry`.
- Áp `.rel.dyn` / `.rel.plt`:
  - type `0x17` (R_ARM_RELATIVE): `*(u32*)at += base`
  - type `0x02` / `0x16` (ABS32 / JUMP_SLOT): `*(u32*)at = 0`
  - cảnh báo nếu `r_offset & 3`.
- Đọc `.vm_res` để lấy resource.

### 2.2 Nhánh nén (zipped ADS) — dùng cho Tank City

```cpp
uint32_t elf_info_size = *(uint32_t*)(file + tags.tags_offset - 4);
if (elf_info_size != sizeof(compress_ads_elf_info)) return false;
compress_ads_elf_info* info = (void*)(file + tags.tags_offset - 4 - elf_info_size);
uncompress(mem_location, &dL, file + info->ro_offset, info->ro_size);
uncompress(mem_location + info->org_ro_size, &dL, file + info->rw_offset, info->rw_size);
resources.vm_res_offset = info->res_offset;
resources.vm_res_size   = info->res_size;
entry_point = offset_mem;
```

**Không** áp relocation ELF ở nhánh này. **Không** đọc ELF header. Code chạy từ
`base + 0`.

Điều này khớp 100% với số đo trên Tank City: hai stream zlib liền nhau, info 36 byte
ngay trước tags, `res_offset` trỏ tới thư mục resource.

### 2.3 Kích thước bộ nhớ

```cpp
mem_size = tags.get_ram() * 1024;
mem_size = max(1 MiB, mem_size);
mem_location = Memory::shared_malloc(mem_size, true, 0x100000);  // 1 MiB aligned
```

Tank City khai 800 KB → cấp 1 MiB. Sau khi nạp, MREmu giữ thêm
`reserved_size = segments + 0x80 + rw_size + zi_size + 2 KiB heap`.

Đây là dữ liệu thật để tính ngân sách RAM cho MCR: **1 MiB là mức MREmu thấy đủ** cho
game 800 KB. Không phải số đo trên máy thật, nhưng là mốc hợp lý.

### 2.4 Cách app lấy hàm `vm_*`

```cpp
uint32_t p = Bridge::vm_get_sym_entry("vm_get_sym_entry");
Bridge::ads_start(entry_point, p, data_base, heap_base, heap_limit, 3 KiB);
```

App nhận con trỏ `vm_get_sym_entry` từ loader, rồi **tự** gọi nó để lấy địa chỉ từng
hàm `vm_*` và lưu vào vùng dữ liệu của mình. Đây là lý do trong khối code có 59 tên
`vm_*` dạng chuỗi và một đoạn code ở offset 0 làm việc đó.

Hệ quả cho MCR: backend không cần bảng import tĩnh; nó cần một hàm
`vm_get_sym_entry(name)` trả con trỏ hàm, và một cách chạy code ARM.

## 3. Những gì MCR học được (không chép code)

| Điều học | Áp dụng |
|---|---|
| Hai dạng VXP, dạng zlib nhận diện bằng `78 01/5E/9C/DA` | `mcr_container_parse` (đã làm) |
| Info 36 byte nằm ngay trước tags, size word ngay trước tags | `mcr_container_parse` (đã làm) |
| Bố cục 9 trường của info | `mcr_container` (đã làm) |
| RAM = max(1 MiB, tag 0x0F * 1024) | dùng để đối chiếu profile 64MB (arena 1 MiB) |
| App tự xin symbol qua `vm_get_sym_entry` | thiết kế backend (chưa làm) |
| Relocation ELF chỉ có 2 loại 0x17/0x02/0x16 | nếu sau này gặp VXP dạng ELF |

## 4. Những gì **không** mang sang

- QEMU/Capstone/imgui/ELFIO/miniz: quá lớn, không chạy được trên 64 MB.
- Heap 1 MiB cấp bằng `malloc` của hệ điều hành: MCR dùng arena + pool.
- Ký tự do MREmu hỗ trợ API bằng C++ (`MREApi/*`): MCR phải tự viết bằng C.

## 5. Chưa xác minh

- Hành vi chính xác của `Bridge::ads_start` (thanh ghi vào, stack, alignment) — chưa
  đọc `Bridge.cpp`. Đây là **điều kiện bắt buộc** trước khi viết backend.
- Ý nghĩa `data_base`, `heap_base`, `heap_limit` và cách app dùng r9/r11.
- Relocation tự thân trong code app (đoạn ở offset 0) — xem
  `MCR_RELOCATION_SPEC.md`.
- MREmu có chạy được Tank City không: **chưa thử**, không có kết quả để báo.
