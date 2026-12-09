# MCR — Báo cáo test (2026-12-09)

Nguồn số liệu: chạy thật `./build/mcrtest` sau `./build.sh` trên máy phát triển
(Windows x86-64, Zig cc). Đây là **host test**, không phải test trên TA-1272.

## 1. Kết quả

```
mcr test: parse
mcr test: parse-bad
mcr test: validate-bad
mcr test: memory
mcr test: graphics
mcr test: input
mcr test: timer
mcr test: files
mcr test: lifecycle
mcr test: api
mcr test: diagnostics
mcr test: profiles
mcr tests: 505 checks, 0 failure(s)
```

`mostest` (bộ test cũ của MasstelOS) vẫn qua: `576 checks, 0 failure(s)`.

## 2. Nhóm test và điều nó chứng minh

| Nhóm | Số check | Chứng minh |
|------|----------|-----------|
| `parse` | ~30 | đọc đúng ELF header, `.vm_res` (1 resource), `vm_entry`, Thumb (st_value lẻ), ARM (chẵn), thiếu symbol |
| `parse-bad` | 4 | magic sai → FORMAT; ELF không có `.vm_res` → ELF_OTHER, không nhận là VXP |
| `validate-bad` | 10 | offset resource ngoài file → RANGE + `bad_offset`; mất marker → FORMAT; quá 8 MB → LIMIT; file 0 byte → FORMAT |
| `memory` | ~25 | cấp 1000+1000 B, đỉnh, xin 1 MB khi arena 512 KB → NULL và `failures=1`; pool 2 slot, put sai/2 lần → RANGE; leak check 1→0; reset trả 2000 B; backing nhỏ → NO_MEM |
| `graphics` | ~30 | layer full 240×320; layer thứ hai cùng kích thước → NO_MEM; flush ghi đúng pixel đầu/cuối; dirty rect 240×320 rồi rỗng; xoá layer 2 lần → STATE; giới hạn 2 layer của profile 48MB; xuyên màu giữ pixel dưới; handle ngoài → ARG |
| `input` | ~25 | 13 cặp `MOS_KEY_*`→mã MRE; phím lạ → 0; chưa có handler → STATE + `dropped`; post xuống/lên; poll lấy 2 phím → 4 event |
| `timer` | ~15 | one-shot bắn 1 lần, periodic bắn lặp; stop 2 lần → STATE; timer 0 ms → ARG; **qua mốc 2^32** vẫn đúng |
| `files` | ~25 | mở/đọc/seek/tell trên ảnh; EOF sạch trả 0; ghi → UNSUPPORTED; đóng 2 lần → STATE; mở range ngoài → RANGE; đọc resource 16 B đúng nội dung; cache hit lần 2; buffer nhỏ hơn resource → NO_MEM; đọc từng khối 4 B đủ 16 B |
| `lifecycle` | ~70 | VXP thật → backend `mre-elf-arm` → start UNSUPPORTED + `refusal != NULL`; backend test → RUNNING/PAUSED/RUNNING; **50 vòng mở/đóng**, `mem_used == 0` sau mỗi vòng; file cụt → FAILED có lý do; 4 slot rồi slot 5 → LIMIT |
| `api` | ~20 | width=240, height=320; tạo/xoá/flush layer qua `vm_*`; bind rồi unbind → STATE; bảng 14 mục, 6 implemented; tên trạng thái |
| `diagnostics` | ~12 | báo cáo có `mcr.profile=48MB`, `api.implemented=6`, `mem.cap=...`; snapshot khớp; app bị từ chối vẫn hiện `app.refusal` |
| `profiles` | ~12 | 3 profile khác nhau **về chính sách** (arena, layer, cache, app cap), không chỉ khác tên |

## 3. Giới hạn của bộ test

- Không chạy mã MRE: không có interpreter, và test không chứa binary ngoài.
- Không test driver thật (LCD, keypad vật lý, RTC): HAL hiện chỉ có hook.
- Không test đa nhiệm: thiết kế chỉ 1 app chạy tại một thời điểm.
- "App crash" chỉ được mô phỏng ở mức trạng thái `FAILED` khi backend từ chối; chưa có
  đường báo crash từ mã khách vì mã khách không chạy.

## 4. Cách chạy lại

Xem `MCR_BUILD_GUIDE.md`. Test trả mã thoát 1 nếu có bất kỳ check nào sai, nên dùng
được trong CI.
