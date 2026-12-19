# Phát triển

## Cấu hình Arduino

| Mục | Giá trị |
|---|---|
| Board | `XIAO_ESP32S3` |
| PSRAM | `OPI PSRAM` (bắt buộc, thiếu thì không đủ bộ đệm) |
| Partition | `Default with spiffs (3MB APP/1.5MB SPIFFS)` |
| Core | arduino-esp32 3.3.x (đã kiểm với 3.3.10) |

Thư mục repo phải trùng tên file `.ino`, nếu không Arduino báo `main file missing from sketch`.

```bash
FQBN="esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB"
arduino-cli compile -b "$FQBN" .
arduino-cli compile --upload -p <CỔNG> -b "$FQBN" .
arduino-cli monitor -p <CỔNG> -c baudrate=115200
```

## Cấu hình

| Muốn đổi | Sửa ở |
|---|---|
| Wi-Fi | `secrets.h` (chép từ `secrets.example.h`, không commit) |
| Địa chỉ server, TLS hay LAN, mã kính | [app_config.h](../app_config.h) |
| Chân GPIO, thời gian thu tối đa, XCLK | [app_config.h](../app_config.h) |
| Model camera | [board_config.h](../board_config.h) |
| Âm lượng, preroll | [audio_player.cpp](../src/audio/audio_player.cpp) |

Nút vặn chỉ một khối dùng thì nằm ngay trong `.cpp` của khối đó.

## Nạp token

Token của kính nằm trong NVS, không nằm trong mã và không được in ra log. Nạp một lần, sống qua các lần nạp firmware.

- Gõ `=<token>` trong Serial Monitor, hoặc
- Đặt `VISIONCARE_DEVICE_CLIENT_TOKEN=...` trong file `.env` (đã bị git bỏ qua) rồi chạy:

```powershell
powershell -ExecutionPolicy Bypass -File tools\nap_token.ps1 -Port <CỔNG>
```

## Đổi bộ clip âm thanh

Chép `assets/cues/` mới từ server, rồi:

```bash
python tools/gen_cue_clips.py
```

Script kiểm sha256 theo `manifest.json` và sinh `src/audio/cue_clips_data.h`. Không sửa file đó bằng tay.

## Lệnh Serial

| Phím | Việc |
|---|---|
| `=<token>` | Lưu token, mở lại phiên |
| `v` | Trạng thái phiên và live (fps, tuổi khung, khung bỏ) |
| `p` / `P` | Giả lập giữ nút 3 s / 6 s |
| `c` | Chụp thử, đo độ sáng và độ nét |
| `l` | Đo mức mic 6 giây |
| `b` | Nghe tiếng báo lỗi |
| `t` / `k` / `m` | Phát sin tăng dần / sin liên tục 30 s / so sánh khe I2S |
| `n` | Đo nhiễu nền khi camera bật và tắt |
| `w` / `s` | Kiểm đường mạng từng chặng / quét Wi-Fi |
| `u` / `d` / `i` | Đo tốc độ đẩy / tải / đẩy gói nhỏ (không TLS) |
| `g` | Bật tắt live giả lập, không qua server |
| `z` | Giả lập clip cảnh báo khẩn |
| `h` / `H` | Giả lập khung `hazard` cũ / kiểm bảng chọn clip |
| `x` | Đổi từng nấc xung cảm biến (chỉ để thử) |
| `r` | Bộ nhớ còn lại |
| `!` | Khởi động lại vào chế độ nạp (dùng khi nạp từ xa) |

Mỗi lượt bấm nút tự in bảng thời gian từng chặng và bộ nhớ.

## Test đầu-cuối

[tools/demo_e2e.py](../tools/demo_e2e.py) (Windows) cho loa máy tính đóng vai người hỏi: mỗi lần kính báo bấm nút, script đọc một câu hỏi tiếng Việt cho mic thu, rồi tổng kết từng lượt từ log Serial.

```bash
python tools/demo_e2e.py --auto 3     # 3 lượt giả lập
```

Cần `pyserial` và giọng đọc tiếng Việt của Windows. Đóng Serial Monitor trước khi chạy.

## Gỡ lỗi nhanh

| Triệu chứng | Kiểm |
|---|---|
| Không vào được Wi-Fi | ESP32-S3 chỉ bắt 2,4 GHz; gõ `s` xem sóng |
| `502 Bad Gateway` khi mở phiên | Server hoặc tunnel không trả lời, không phải lỗi kính |
| Đóng mã `4401` | Sai token |
| Đóng mã `4000` | Phiên khác cùng mã kính đã thay thế |
| Camera init được nhưng không có khung | Kiểm chân dữ liệu, xem [HARDWARE.md](HARDWARE.md) |
| Loa rè hoặc nhỏ | Gõ `t` để tách lỗi phần cứng và lỗi dữ liệu |

## Quy ước mã

- Comment tiếng Việt **không dấu**, giải thích *vì sao*. Dấu 🔴 đánh dấu chỗ đã sai một lần.
- Mỗi header mở đầu bằng khối nói rõ module **lo gì và không lo gì**.
- Module mới nằm trong `src/`, đuôi `.cpp` (Arduino chỉ biên dịch đệ quy thư mục này).
