# Loa và âm thanh — Nokia 215 4G (TA-1272, UMS9117/T117)

Cập nhật: 2026-12-23. Mức bằng chứng của driver loa: **CODE IMPLEMENTED, HOST
TESTED (mô hình thanh ghi), chạy trong giả lập**. **Chưa DEVICE VERIFIED**: chưa
ai nghe thấy tiếng từ máy thật. Các bản cũ của tài liệu này (ghi "chưa có địa
chỉ") nằm trong git trước ngày này.

## 1. Đường đi của âm thanh

```
game / nhạc / phím / báo thức
  -> bộ trộn 16 kHz mono            src/audio/mos_audio.c, mos_clip.c, mos_mp3.c
  -> vòng đệm, lọc thông cao, 48 kHz src/audio/mos_audio_out.c
  -> FIFO DAC của VBC (CPU đẩy tay)  src/platform/arm/t117_audio.c
  -> khối AUD -> liên kết nối tiếp -> codec trong PMIC SC2720
  -> ampli loa có sẵn trong SC2720   src/drivers/spk_sc2720.c
```

Vòng chính trộn trước 20–256 ms (tự chỉnh theo độ trễ của chính nó). Ngắt timer
2 ms một lần đổ đầy FIFO (320 mẫu = 6,7 ms). Không dùng DMA.

## 2. Nguồn của từng con số

Không disassemble firmware gốc, không dùng tài liệu mật của hãng. Mã GPL chỉ
đọc để lấy sự kiện (địa chỉ, bit, thứ tự); mã trong repo viết mới.

| Sự kiện | Nguồn |
|---|---|
| AUD `0x40000000`, VBC `0x40020000`, chọn clock `0x402d0258`, gate/reset AON `0x402e0000`, FIFO DAC `+0x1000/+0x1004`, trạng thái `+0xbc/+0xc0`, từ cấu hình 48 kHz | FPLinux (`platforms/ums9117`, commit 917e32f, GPL-2.0). Driver này phát được trên Nokia 3210 4G và Nokia 110 4G, cùng chip và PMIC |
| Thanh ghi codec và ampli của SC2720 (`0x700`–`0x838`), thứ tự bật/tắt, thời gian chờ | Như trên |
| Sáu chân âm thanh `0x402a04f0 + 00/08/0c/14/18/1c` | Bảng chân của **chính TA-1272**; trùng từng bit với hai máy trên |
| Dùng ampli có sẵn (play_dev `0x22`), từ cấu hình `0x8c`, mức 2, chín mức âm lượng 70…26 | NV item 425/426/440 của **chính TA-1272**, chế độ "Handsfree" |
| Timer pike2 `0x40050000`, 32 768 Hz, ngắt GIC 60; GIC-400 `0x12001000/0x12002000`, 160 đường | FPLinux; FP_Symbian (commit 2277588) đo trên Nokia 215 4G bản 2024: 99 ngắt/giây ở 100 Hz |
| Generic Timer của Cortex-A7 **không chạy** trên dòng máy này (CNTFRQ = 0) | FP_Symbian, cùng máy đo |

Đính chính: bản trước nói máy có **PA loa ngoài** điều khiển bằng chuỗi MIPI
trong NV. Chuỗi đó có trong firmware dùng chung, nhưng NV của TA-1272 chọn
ampli trong SC2720 (`play_dev 0x22`), không phải PA ngoài.

## 3. An toàn khi chạy trên máy

- Trước khi ghi, driver kiểm: PMIC đúng là SC2720; codec không bị giữ reset;
  chưa có ngõ ra nào đang bật; VBC không do DSP của modem giữ. Sai một điều là
  dừng, không ghi gì.
- Khối AUD/VBC và timer được đọc thử trước. Khối chưa có clock làm CPU báo
  abort; phép đọc thử bắt được và báo lỗi thay vì treo.
- Mở loa: phát im lặng trước, bật DAC, bật ampli, sau cùng mới nối tiếng vào.
  Đóng thì ngược lại. Mức âm lượng không vượt mức Nokia đặt trong NV.
- Sau 6 giây im lặng, ampli tắt và 19 thanh ghi về đúng giá trị ban đầu.
- Không đụng eFuse, không ghi flash. Ngõ tai nghe được giữ tắt.

## 4. Thử trên máy thật

1. Nạp **bản thường** trước (`masstelos-ta1272.dhtb`), không phải bản D-cache.
2. Giữ phím nguồn 1,5 giây để mở Chẩn đoán, bấm **3**: hợp âm Đô trưởng 0,9 giây.
3. Kéo tới dòng **"Loa:"** và chụp lại:

| Dòng "Loa:" | Nghĩa là |
|---|---|
| `đang bật · … hụt 0/0` và nghe tiếng | Chạy đúng. Ghi DEVICE VERIFIED |
| `đang bật` nhưng không nghe gì | Phần số chạy; ampli hoặc đường analog sai. Chụp cả log |
| `hụt` tăng | Vòng chính quá chậm; thử bản D-cache |
| `khối âm thanh đang bị chiếm` | Reset, DSP hoặc ngõ ra không ở trạng thái mong đợi |
| `khối âm thanh không trả lời` | Clock của AUD/VBC chưa bật được |
| `FIFO lỗi` | FIFO không về 0 sau khi xoá |
| `SC2720 từ chối` | Bus ADI lỗi, hoặc ampli không giữ được trạng thái bật |
| `không có ngắt timer` | GIC hoặc pike2 không như máy đã đo |

Bấm 3 lần nữa để thử lại sau lỗi. Nếu màn đỏ "OS STOPPED" hiện ra, chụp cả màn
hình đó: PC, LR, ADDR, STAT chỉ đúng chỗ hỏng.

## 5. Phát được gì

| Loại | Ghi chú |
|---|---|
| MP3 | MPEG-1/2/2.5 Layer III, mọi bitrate. `mos_mp3.c`, số nguyên, chuyển từ minimp3 (CC0). So với bộ mẫu chuẩn ISO: lệch 0,13–0,2 LSB (rms), nhiều nhất 1 LSB |
| WAV | PCM 8/16 bit, mono/stereo, 4–48 kHz |
| MIDI | SMF 0/1, tối đa 48 KB |
| Chưa có | AAC, AMR, iMelody, WAV nén; tai nghe; micro |

Với loa, MP3 được giải mã rút gọn (mono, tới 8 kHz, nửa tần số nếu ≥ 32 kHz):
44,1 kHz stereo cần 9,8 triệu lệnh ARM và 3,5 triệu lần truy cập RAM mỗi giây
nhạc (đếm bằng giả lập CPU), thay vì 22,7 và 9,1.

Game VXP: `vm_audio_*`, `vm_midi_*`, `vm_set_volume`, xem
`src/mcr/runtime/mre_sound.c`. Trong 15 game thử, 10 game có tiếng; 5 game còn
lại không gọi lệnh phát nào trong 60 giây chạy tự động.

Nghe nhạc từ thẻ: Quản lý tệp > mở tệp `.mp3`, `.wav`, `.mid`.

## 6. Kiểm bằng gì

- `tests/test_main.c`: vòng đệm, bộ lọc, MP3 (băm từng bit), WAV, trình phát,
  driver SC2720 trên mô hình thanh ghi (thứ tự, lỗi bus ở mọi bước, trả lại mọi
  thanh ghi). `tests/mcr/mcr_test.c`: API âm thanh MRE với hàm gọi ngược ARM.
- `tools/t117_emu.py`: chạy đúng payload ARM trên mô hình UMS9117 và ghi loa ra
  WAV. Đã thử: phím bấm, hợp âm Chẩn đoán, game MP3, game MIDI, nhạc từ thẻ; ở
  40 triệu lệnh/giây vẫn không hụt mẫu.
- Giả lập **không** chứng minh các con số ở mục 2 đúng với TA-1272.

```bash
python3 tools/t117_emu.py build/masstelos.elf --ms 6000 \
    --keys 1500:pwr:1800,3800:3 --wav /tmp/loa.wav --shot 5000:/tmp/a.png
build/mrerun game.vxp --ms 30000 --keys 9000:sl --wav /tmp/game.wav
```
