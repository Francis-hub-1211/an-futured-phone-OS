# MRE — chạy VXP dạng ELF và kiểm tra tương thích bằng app thật (2026-12-18)

## 1. Vì sao

Trước đây runtime chỉ nạp được dạng **packed** (zlib, ADS — Tank City). Khi chạy
thử các app MRE mã nguồn mở, **mọi file đều bị từ chối** ("not a packed VXP
container"): app homebrew build bằng GCC (mre-makefile, TinyMRESDK) và app RVCT
đều là **ELF ARM** + section `.vm_res` + khối tag ở cuối.

## 2. Đã làm

| Phần | Nội dung | Bằng chứng |
| --- | --- | --- |
| Container | Nhận ELF ARM 32-bit LE; đọc tag + khối kết thúc 86 byte; đọc resource từ `.vm_res` (offset là offset trong file, do packer cộng sẵn) | test `mre-elf` |
| Tên UCS-2 | Tag tên của app GCC là UCS-2LE ("B\0i\0t\0…") → trước hiện "B"; giờ đổi sang ASCII | `mre-elf`: "ElfTest", "Francis" |
| Loader | Nạp PT_LOAD theo program header; áp `R_ARM_RELATIVE` (+delta), `ABS32`/`GLOB_DAT`/`JUMP_SLOT` (địa chỉ ký hiệu đã dời, 0 nếu chưa định nghĩa) — quy tắc của MREmu `ArmApp.cpp` (MCR_MREMU_ANALYSIS.md §2.1). Loại relocation lạ → dừng nạp, nêu số loại | `mre-elf` + đột biến bỏ delta → 7 FAIL |
| Entry | `r0 = vm_get_sym_entry`, `r1 = r2 = 0`, LR = idle (MREmu `ArmApp.cpp:269`, MCR_RELOCATION_SPEC.md §7.7) | fixture gọi được import qua r0 |
| API mới (thật) | `vm_sprintf`, `vm_vsprintf` (va_list AAPCS), `vm_get_filename`, `vm_graphic_get_layer_count`, `vm_mul_lang_set_lang/get_lang` | `mre-fmt` (so với snprintf của host) |
| API mới (trả "không có" theo header) | `vm_selector_run`, `vm_input_text/2/3`, `vm_input_set_editor_title`, `vm_sim_card_count`, `vm_sms_get_box_size`, `vm_pmng_set_bg`, `vm_pmng_get_process_property`, `vm_start_app`, `vm_start_native_browser`, `vm_*camera*`, `vm_editor_*` | mã trả về lấy từ header SDK, ghi trong `MRE_API_MATRIX.md` |

Fixture test là **app của chính mình** (`tests/mcr/elfapp/app.c`, build bằng
`tools/mkelfapp.sh`): ELF `-pie` có relocation thật, một resource trong
`.vm_res`, tên UCS-2. Không commit file VXP của bên thứ ba.

## 3. App thật đã chạy thử (chỉ dùng cục bộ, không đưa vào repo)

Nguồn: repo GitHub do chính tác giả công bố mã nguồn kèm bản build.

| Repo | File | Giấy phép |
| --- | --- | --- |
| github.com/BitcoinComfy/BitcoinMRE | `arm/Default.vxp`, `Mainnet.vxp`, `Testnet.vxp` | mã nguồn mở (README) |
| github.com/RDZDX/qrgp, qrsp | `Qrgp.vxp`, `Qrsp*.vxp` (7 file) | MIT |
| github.com/RDZDX/textvp, textvp_v2, tfilec, config_parser, oawpp, ralp, sttxt, photop, niblp | 15 file | không có file LICENSE (mã nguồn công khai) |

Kết quả (`mrerun`, 3 giây, phím OK/xuống/OK/phải):

| | Trước | Sau |
| --- | --- | --- |
| Mở được | 0 / 25 | **25 / 25** |
| API không trả lời | — | **0** (trước khi thêm các hàng ở §2 là 20 tên) |
| App dừng vì lỗi | — | 0 (Niblp, Ralp tự `vm_exit_app` vì là trình khởi chạy app khác) |

BitcoinMRE vẽ đúng giao diện Nuklear (điều khoản, ô "Accept T&C", nút "Next").

## 4. Còn thiếu (cần giao diện hệ thống, chưa có)

- Trình chọn file của hệ thống (`vm_selector_run`) — sẽ nối với app Quản lý tệp
  (nhánh `wip/file-manager`).
- Màn nhập chữ (`vm_input_text*`, `vm_editor_*`) — cần bộ gõ T9 tiếng Việt.
- Chạy app thứ hai (`vm_start_app`).
- Camera, SIM, SMS, trình duyệt: không có phần cứng/stack.

## 5. Tái hiện

```
git clone --depth 1 https://github.com/BitcoinComfy/BitcoinMRE
./build/mrerun BitcoinMRE/arm/Default.vxp --ms 3000 --shots 2900 --out /tmp/vx
```
Dòng `missing:` của `mrerun` liệt kê các import app gọi mà runtime chưa trả lời.
