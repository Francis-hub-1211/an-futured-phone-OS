# MCR — Trạng thái triển khai (v0.1, 2026-12-09)

Quy ước: chỉ ghi `IMPLEMENTED` khi có code thật **và** test chạy qua.
`PARTIAL` = chạy được một phần đã ghi rõ. `INTERFACE_ONLY` = có vtable/API, không có
đường phần cứng. `NOT_IMPLEMENTED` = chưa có thân hàm. `BLOCKED` = thiếu bằng chứng,
SDK, compiler hoặc HAL.

## 1. Bảng tổng

| Chức năng | Trạng thái | Bằng chứng |
|-----------|-----------|-----------|
| Nhận diện VXP (ELF32 + `.vm_res`) | IMPLEMENTED | 12 check trong nhóm `parse`, `parse-bad` |
| Kiểm tra VXP (biên, marker, giới hạn 8 MB) | IMPLEMENTED | nhóm `validate-bad` |
| Đọc metadata (section, symbol, resource) | IMPLEMENTED | `test_parse`: 20+ check |
| Bảng tài nguyên (256 mục) | IMPLEMENTED | `mcr_meta_find`, `mcr_meta_res` |
| Quản lý slot ứng dụng (4) | IMPLEMENTED | `test_runtime_lifecycle` |
| Nạp ứng dụng từ ảnh trong RAM | IMPLEMENTED | `mcr_runtime_mount` + `mcr_app_open` |
| Vòng đời LOADED/RUNNING/PAUSED/FAILED | IMPLEMENTED | start/pause/resume/tick/close |
| Đóng app + trả toàn bộ bộ nhớ | IMPLEMENTED | 50 vòng mở/đóng, `mem_used == 0` |
| Arena + pool + leak check | IMPLEMENTED | nhóm `memory` |
| 3 profile có chính sách thật | IMPLEMENTED | nhóm `profiles` |
| Graphics: layer, fill, flush RGB565, xuyên màu | IMPLEMENTED | nhóm `graphics`, kiểm pixel thật |
| Dirty rectangle | IMPLEMENTED | `mcr_gfx_take_dirty` |
| Keypad: ánh xạ `MOS_KEY_*` → mã MRE | IMPLEMENTED | nhóm `input`, 13 cặp phím |
| Timer: 8 timer, one-shot/periodic, chống tràn | IMPLEMENTED | nhóm `timer`, test qua mốc 2^32 |
| File: đọc theo handle trên ảnh trong RAM | PARTIAL | không có FAT/thư mục/ghi |
| Resource: đọc trọn + đọc từng khối | PARTIAL | không giải nén |
| API MRE | PARTIAL | 6/14 hàm, 8 hàm bị từ chối có lý do |
| Chẩn đoán: snapshot + báo cáo text | IMPLEMENTED | nhóm `diagnostics` |
| Âm thanh | INTERFACE_ONLY | `mcr_audio_ops`, không có hook HAL |
| Backend chạy mã MRE thật | BLOCKED | xem mục 2 |
| Nạp VXP từ bộ nhớ flash/SD | BLOCKED | HAL chưa có API đọc file |

## 2. Vì sao backend thật BLOCKED

Một VXP là ELF32 ARM đã link với thư viện MRE (`vmgraph.h`, `vmio.h`, `vmsys.h` +
`.a` cho ARM — xem `RDZDX/elite_test` README). Lời gọi MRE bên trong file là lời gọi
tới runtime của MediaTek, không phải mã tự chứa. Trên TA-1272:

1. Không có kernel MRE (SoC là Unisoc UMS9117, không phải MediaTek).
2. Không có thư viện MRE cho Unisoc, không có tài liệu ABI của các lời gọi đó.
3. Không có interpreter ARM nào trong MasstelOS, và thêm một interpreter là quyết định
   kiến trúc lớn hơn phạm vi "tối ưu cho feature phone".

Vì vậy `mre-elf-arm` chỉ trả `MCR_ERR_UNSUPPORTED` kèm lý do tĩnh. Không có nhánh code
nào giả vờ chạy được VXP.

## 3. Điều đã kiểm chứng bằng máy (host)

- `./build.sh` chạy hết: `mostest` 576 check, `mcrtest` 505 check, 0 lỗi.
- Payload ARM vẫn link và tạo `masstelos.bin` 55.700 B, `masstelos.dhtb` 56.212 B.

## 4. Điều **chưa** kiểm chứng

- Chưa chạy trên TA-1272 thật. Mọi con số RAM/CPU của máy là ước lượng (mức C).
- Chưa có VXP thật trong repo để test (không dùng binary ngoài vì license/nguồn gốc).
  Test dùng VXP tự dựng byte-by-byte theo đúng layout đã đo.
- Chưa đo thời gian khởi động MCR trên máy; chỉ đo kích thước code.

## 5. Bước tiếp theo (thứ tự hợp lý)

1. Thêm API HAL đọc file (FAT trên `E:`) rồi nối `mcr_fs` vào đó để mở VXP thật.
2. Kiểm chứng `vm_load_resource` bằng header SDK thật (nếu tìm được bản có kiểu tham số).
3. Đo RAM thật trên máy bằng UART log của `mcr_diag_report`.
4. Chỉ khi có đủ 1–3 mới bàn tới backend thực thi.
