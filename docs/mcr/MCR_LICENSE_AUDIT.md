# MCR — Kiểm license nguồn tham khảo

Nguyên tắc: **không sao chép mã** từ nguồn ngoài. MCR chỉ dùng *sự thật kỹ thuật*
(định dạng file, tên hàm, mã phím) — những thứ không thuộc bản quyền — và tự viết code.

## 1. Bảng license

| Nguồn | License (theo trang repo) | Dùng gì | Kết luận |
|-------|---------------------------|---------|----------|
| `gtrxAC/mre-makefile` | MIT cho `Makefile` + `build.py`; **file khác có thể khác** | đọc `sdk/include/vmgraph.h`, `vmio.h` để lấy chữ ký hàm | Chỉ dùng *chữ ký API* (dữ kiện giao diện), không copy mã. Header SDK gốc có bản quyền MediaTek → không chép vào repo |
| `gtrxAC/peanut.vxp` | MIT | đọc README (danh sách máy) | Không dùng mã |
| `gtrxAC/mtmine64` | MIT | đọc README | Không dùng mã |
| `RDZDX/qrsp` | MIT | đọc cấu trúc + README | Không dùng mã |
| `RDZDX/qrgp` | MIT | đọc README | Không dùng mã |
| `RDZDX/mrecp` | Không ghi license | đọc README | Không dùng mã |
| `RDZDX/*` còn lại | Phần lớn không ghi license | chỉ đọc mô tả | Không dùng mã |
| `raspiduino/mre-sdk` | Không ghi license (archive SDK) | đọc README/FAQ | Không dùng; SDK gốc là tài sản MediaTek |
| `Xendale0/MediaTek-MRE` | Không ghi license, chỉ README + logo | đọc thông tin | Không dùng |
| `XimikBoda/MREmu` | Không xác minh được license | không đọc sâu | Không dùng |
| `XimikBoda/CmakeMreTemplate` | Không xác minh được license | đọc mô tả | Không dùng |
| `nectvety-software/VXPEngine` | Không xác minh được license | không đọc sâu | Không dùng |
| `MacDue/LittleDues-Smartwatch-VXP` | Không ghi license | đọc mô tả | Không dùng (có `nuklear.h`, license khác nữa) |
| Wiki (mobileuniverse, lpcwiki, gametechwiki) | CC-BY-SA (wiki) | bối cảnh | Không chép văn bản vào repo |

## 2. Rủi ro đã tránh

1. **Không** đưa header SDK của MediaTek (`vmgraph.h`…) vào repo: bản quyền của
   MediaTek, không có giấy phép tái phân phối. MCR chỉ khai báo lại 6 prototype mà
   nó tự viết thân hàm.
2. **Không** vendor `nuklear` hay engine khác: dependency lớn, license khác nhau.
3. **Không** tải hay chạy binary từ archive MRE: nguồn gốc không rõ.

## 3. Còn mở

- `XimikBoda/MREmu`, `nectvety-software/VXPEngine`, `XimikBoda/CmakeMreTemplate`:
  chưa xác minh license. Nếu sau này cần tham khảo sâu, phải đọc file LICENSE trước.
- Mã trong repo MasstelOS: giữ license hiện có của dự án (không đổi).
