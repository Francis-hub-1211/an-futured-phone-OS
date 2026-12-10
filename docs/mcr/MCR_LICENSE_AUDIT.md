# MCR — Kiểm toán giấy phép (cập nhật 2026-12-10)

Nguyên tắc: **không chép code khi chưa đọc giấy phép**. Tài liệu này ghi rõ cái gì đã
đọc, cái gì chưa, và MCR lấy gì từ đâu.

## 1. Bảng

| Nguồn | Giấy phép | Đã đọc? | MCR dùng gì | Mức |
|---|---|---|---|---|
| `XimikBoda/TinyMRESDK` | MIT (theo README) | README: có; `LICENSE`: **chưa đọc toàn văn** | chỉ kiến thức định dạng (tag, khối kết thúc, `.res`) | B |
| `XimikBoda/MREmu` | **GPL-2.0** | đọc toàn bộ `LICENSE` | chỉ kiến thức (nhánh zipped ADS, info 36 byte, cách nạp) | A |
| `raspiduino/mre-sdk` | chưa kiểm | chưa đọc repo | chưa dùng | C |
| `UstadMobile/ustadmobile-mre` | chưa kiểm | chưa đọc repo | chưa dùng | C |
| `BitcoinComfy/BitcoinMRE` | chưa kiểm | chưa đọc repo | chưa dùng | C |
| MediaTek MRE SDK 3.0 | EULA riêng, không phải OSS | không sở hữu | chưa dùng | C |
| `Tank City 240x320.vxp` | thương mại của GMobi | — | chỉ phân tích tĩnh, **không** đưa file vào repo | A |

## 2. Hệ quả

1. **MREmu là GPL-2.0.** Không một dòng code nào của MREmu được chép vào MCR. Những
   gì MCR dùng là *sự thật kỹ thuật* (bố cục trường, hành vi loader) — sự thật không
   thuộc bản quyền, nhưng cách diễn đạt thì có. Vì vậy code MCR được viết lại từ đầu,
   đặt tên khác, và mọi chỗ dựa vào MREmu đều ghi nguồn trong tài liệu.
2. **TinyMRESDK là MIT** nếu LICENSE đúng như README. Dù vậy MCR không chép code —
   bộ đóng gói không thuộc phạm vi runtime.
3. **MRE SDK của MediaTek** không phải mã nguồn mở. Không có header nào của nó trong
   repo. Đây là lý do 40 hàm `vm_*` vẫn `UNKNOWN_SIGNATURE`.
4. **Decoder zlib của MCR** viết từ RFC 1950/1951, không dựa trên zlib/miniz/puff
   source. Tên thuật toán (canonical Huffman) là kiến thức công khai.

## 3. Kiểm tra trong repo

| Kiểm tra | Kết quả |
|---|---|
| Có file game bên thứ ba trong repo? | **Không**. Chỉ có tài liệu phân tích. |
| Có source GPL trong `src/`? | **Không**. |
| Có thư viện mới thêm? | **Không**. Không thêm dependency nào. |
| Có webhook/khóa bí mật bị commit? | Không (`discord_webhook` nằm ngoài repo). |

## 4. Việc còn phải làm

1. Đọc toàn văn `TinyMRESDK/LICENSE` để nâng mức B lên A.
2. Nếu sau này đọc `mre-sdk`, kiểm giấy phép **trước** khi mở header.
3. Nếu dùng header MRE SDK 3.0: chỉ dùng để biết chữ ký hàm; không chép mã nguồn;
   ghi rõ nguồn trong `MCR_MRE_API_AUDIT.md`.
