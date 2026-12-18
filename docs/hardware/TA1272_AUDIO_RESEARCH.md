# Nghiên cứu loa / âm thanh — Nokia 215 4G (TA-1272, UMS9117/T117)

Ngày: 2026-12-18. Trạng thái: dịch vụ âm thanh của OS **OS INTEGRATED** (giả lập
web + host test); driver loa TA-1272 **RESEARCHED**, chưa có code, chưa DEVICE
VERIFIED. Không có địa chỉ thanh ghi nào trong tài liệu này: chưa có
nguồn đáng tin, và repo cấm tự đặt.

## 1. Phần cứng âm thanh đã biết (nguồn công khai)

| Điểm | Nội dung | Nguồn | Mức |
| --- | --- | --- | --- |
| Bộ phận | Loa ngoài (loudspeaker), loa thoại (earpiece), micro, cổng tai nghe 3,5 mm | HMD user guide "Keys and parts", áp dụng TA-1272 | RESEARCHED |
| Tính năng gốc | FM radio (có dây & không dây), MP3 player | Trang thông số HMD Nokia 215 4G | RESEARCHED |
| SoC | Unisoc T117 (Cortex-A7 1 GHz), có BT 5.0, FM | HMD specs; techinfodepot | RESEARCHED |
| Codec âm thanh | Unisoc công bố chip anh em **T107** "hỗ trợ Audio Codec", gộp baseband + BT/FM. Với T117 **không tìm thấy datasheet công khai** | unisoc.com (trang T107) | SUY LUẬN, chưa xác minh cho T117 |
| PMIC | Họ PMIC Spreadtrum SC27xx (sc2720/2721/2723/2730/2731) có binding trong Linux. **Chưa biết** TA-1272 dùng PMIC nào và codec nằm trong SoC hay PMIC | kernel.org `sprd,sc2731.yaml` | CHƯA BIẾT |
| Mạch khuếch đại loa | Không có schematic công khai cho TA-1272. Không biết có IC khuếch đại ngoài (class-D/AB) và chân bật/tắt (PA enable) hay không | — | CHƯA BIẾT |

## 2. Dự án mở tham khảo

- **fpdoom** (ilyakurdyukov) chạy được trên UMS9117 và có liệt kê Nokia 215 4G
  (TA-1278, GC9305, phím boot "left soft"). README chính và README UMS9117
  **không nhắc tới âm thanh**: không có driver âm thanh mở nào để đối chiếu.
- Driver ASoC `sound/soc/sprd` trong Linux mainline là cho SoC smartphone
  Spreadtrum, không phải T117 — chỉ dùng để hiểu kiến trúc chung
  (DMA + MCDT + codec), không dùng làm nguồn địa chỉ.

## 3. Trong OS hiện tại

- `src/board/board_ta1272.c`: `MOS_DEV_AUDIO` = `SERVICE`, `UNKNOWN`.
- `mos_platform` chưa có hook âm thanh.
- Runtime MRE: `vm_midi_*`, `vm_audio_*`, `vm_set_volume`, `vm_vibrator_once`
  đều trả về thành công nhưng **im lặng** (ghi rõ "no audio driver yet").

## 4. Những gì còn thiếu để có tiếng trên máy thật

Theo thứ tự phụ thuộc:

1. Codec ở đâu (SoC hay PMIC), giao tiếp điều khiển (ADI/SPI tới PMIC hay MMIO).
2. Đường dữ liệu PCM: khối giao tiếp âm thanh số (VBC/I2S hoặc tương đương) +
   DMA, tần số lấy mẫu hỗ trợ.
3. Chân bật bộ khuếch đại loa (nếu có PA ngoài) — nằm trong `pinmap` của firmware.
4. Trình tự bật nguồn codec (LDO, clock) để tránh tiếng "bụp" khi bật.

Nguồn khả dĩ duy nhất hiện có: **phân tích tĩnh firmware gốc của chính máy**
(bản `.PAC` người dùng đã cung cấp trước đó, product `UMS9117`, bản TA-1172):
tìm chuỗi tên driver/âm thanh, bảng pinmap, và chỗ ghi thanh ghi trong hàm khởi
tạo âm thanh. Đây là việc đọc firmware của thiết bị mình sở hữu để viết driver
tương thích, không đụng tới cơ chế bảo mật. File `.PAC` hiện **không có** trong
máy làm việc cloud — cần tải lại.

## 4b. Kết quả đọc chuỗi trong firmware gốc (2026-12-18)

Nguồn: `.PAC` bản `17.00.17.00 UMS9117 240X320BAR 64MB` (TA-1172 label), chỉ
đọc tên file nguồn và chuỗi debug còn trong KernelImg/UserImg. Không có địa chỉ
thanh ghi nào được rút ra.

| Điểm | Bằng chứng (chuỗi) | Mức |
| --- | --- | --- |
| Codec analog nằm trong **PMIC SC2720** | `chip_drv/chip_module/audio/codec/sprd/ana/sc2720/sprd_codec_state_v0.c`, `_sprd_codec_sc2720_init` | STRONGLY_SUPPORTED |
| Đường số: **VBC** (voice band codec) trong SoC, có DAC0/DAC1, ADC0/ADC1, cấp dữ liệu bằng **DMA** | `[AUDDRV][VBC]dac0`, `dac dma chan en fail`, `set dac buffer`, `audio_dai_vbc.c` | STRONGLY_SUPPORTED |
| VBC có thể chuyển giữa ARM và DSP | `sprd_vbc_switch_arm_ctl`, `[AUDDRV][VBC]switch to dsp` | STRONGLY_SUPPORTED |
| Có hàm điều khiển **PA loa ngoài** | `__sprd_codec_ext_pa_ctl`, `AUDIO_PA_Ctl` (chưa biết chân GPIO) | SUPPORTED |
| Tầng phần mềm | `audio_api.c`, `armvb_as.c`, `audio_hal.c`, PGA/gain theo mức (`__sprd_codec_level_to_gain`) | RESEARCHED |

Còn thiếu (không suy ra từ chuỗi): base VBC, kênh DMA, cách truy cập thanh ghi
SC2720, chân PA. Mình không đi tiếp theo hướng disassemble firmware; các giá
trị này để mở (UNKNOWN) cho đến khi có nguồn công khai hoặc đo trên máy.

## 5. Kế hoạch đề xuất

| Pha | Việc | Cần phần cứng? | Mức đạt được |
| --- | --- | --- | --- |
| A | API âm thanh của OS: `mos_audio_*` (beep/tone, PCM mono 16-bit, mixer vài kênh, âm lượng) + hook `audio_write` trong `mos_platform` | Không | CODE + HOST TESTED |
| B | Backend web (WebAudio) và host (ghi WAV để test) — nghe được trong bản giả lập; nối `vm_midi_*`/`vm_audio_*` của MRE vào mixer | Không | OS INTEGRATED (giả lập) |
| C | Phân tích tĩnh firmware gốc: xác định codec, đường PCM, chân PA | Cần file `.PAC` | RESEARCHED có bằng chứng |
| D | Driver ARM tối thiểu: phát một tone qua loa | Máy thật | DEVICE VERIFIED khi nghe được |

Pha A–B làm được ngay và không giả định gì về phần cứng; pha D chỉ được ghi
"hoạt động" khi đã nghe tiếng trên máy thật.

## Nguồn

- HMD, Nokia 215 4G user guide — Keys and parts (TA-1272…): https://www.hmd.com/en_in/support/nokia-215-4g-user-guide/keys-and-parts
- HMD, Nokia 215 4G specs: https://www.hmd.com/en_int/nokia-215-4g/specs
- Unisoc, T107: https://www.unisoc.com/en/product/FeaturePhoneUS/T107
- techinfodepot, Unisoc: https://techinfodepot.shoutwiki.com/wiki/Unisoc
- Linux, sprd,sc2731.yaml: https://kernel.org/doc/Documentation/devicetree/bindings/mfd/sprd%2Csc2731.yaml
- fpdoom: https://github.com/ilyakurdyukov/fpdoom (và `ums9117/README.md`)

## 6. Đã làm (pha A + B, 2026-12-18)

- `src/audio/mos_audio.c`, `src/include/mos_audio.h`: bộ trộn 8 giọng, số
  nguyên (không cần FPU, không cần phép chia 64-bit), PCM 16-bit mono 16 kHz.
  Sóng vuông / tam giác / nhiễu, envelope 2 ms lên – 10 ms xuống để không có
  tiếng "tách". Trình phát MIDI chuẩn (SMF 0/1, tempo, âm lượng kênh, kênh 10
  là trống bằng nhiễu), kiểm tra biên đầy đủ với file hỏng.
- Game VXP: `vm_midi_play_by_bytes(_ex)`, `vm_midi_stop`, `stop_all`, `pause`,
  `resume`, `get_time` nối vào trình phát MIDI. `vm_midi_play` (chưa rõ tham
  số) và `vm_audio_play_bytes` (MP3/AAC — không có bộ giải mã) vẫn im lặng.
  Callback MIDI không được gọi vì chưa biết mã sự kiện. Đóng app thì tắt tiếng.
- Shell: tiếng phím ngắn 1400 Hz khi nền tảng có loa (`mos_audio_output()`).
- Web: `web_audio_render/rate/output`, trang có nút Bật/Tắt tiếng; âm thanh
  bắt đầu ở lần bấm phím đầu tiên (quy định của trình duyệt).
- ARM/TA-1272: không gọi render, `output = 0` → máy thật vẫn im lặng; bảng
  phần cứng giữ `AUDIO = UNKNOWN`. Chỉ cần thêm một driver đẩy
  `mos_audio_render()` vào VBC/DMA khi có địa chỉ đã xác minh.

Bằng chứng: mostest 29 kiểm tra âm thanh (tone, im lặng sau release, kẹp biên,
thời gian MIDI ±10 ms, repeat, stop, file từ chối, 300 file hỏng ngẫu nhiên +
cắt cụt không treo/không đọc lố) — thử đột biến sai tempo thì test FAIL;
mcrtest nhóm `mre-audio` (15 kiểm tra) gọi qua bảng API với dữ liệu trong bộ
nhớ game; chạy wasm bằng Node: tiếng phím có đỉnh 2880, im lặng khi tắt tiếng.
