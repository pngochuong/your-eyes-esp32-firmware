# Your Eyes — firmware kính hỗ trợ người khiếm thị

Firmware C++ cho kính đeo dùng **ESP32-S3**: người dùng giữ một nút và hỏi bằng giọng nói, kính chụp ảnh, gửi lên server AI và đọc câu trả lời ra loa. Khi đang đi đường, kính gửi hình liên tục để server phát cảnh báo vật cản.

> **In English:** Embedded C++/FreeRTOS firmware for AI-assisted glasses for visually impaired users (Seeed XIAO ESP32S3 Sense). Push-to-talk photo + voice streaming over a persistent TLS WebSocket, live obstacle-warning video, on-device ADPCM audio and a custom YUV→JPEG encoder.

## Kính làm được gì

| Tính năng | Cách hoạt động |
|---|---|
| **Hỏi bằng giọng nói** ("trước mặt tôi có gì?") | Giữ nút: mic mở ngay, ảnh chụp song song, tiếng được nén ADPCM và đẩy lên **trong lúc còn đang nói** |
| **Cảnh báo vật cản** | Gửi khung JPEG liên tục; clip cảnh báo từ server cắt ngang câu đang đọc |
| **Đọc chữ** | Server ra lệnh chụp ảnh nét hơn hoặc chụp loạt, kính làm theo |
| **Phản hồi tức thì** | 31 clip âm thanh ngắn nằm sẵn trong flash, phát không cần chờ mạng |
| **Tự phục hồi** | Mất Wi-Fi hoặc rớt phiên thì tự nối lại, lùi dần 0,5 → 8 s |

Phần AI (nhận dạng giọng nói, OCR, mô tả cảnh, tổng hợp giọng nói) chạy ở server: [visioncare-host-demo](https://github.com/hohoangluan/visioncare-host-demo).

## Kiến trúc

```mermaid
flowchart LR
  subgraph K["Kính — XIAO ESP32S3 Sense"]
    BTN([Nút giữ-để-nói]) --> A["task audio<br/>điều phối"]
    MIC([Mic PDM]) --> A
    CAM([Camera OV2640]) --> L["task live<br/>chụp + nén JPEG"]
    L <--> A
    A <--> S["task wssess<br/>mọi I/O socket"]
    L --> T["task livetx<br/>gửi khung mới nhất"]
    T --> S
    A --> SPK([MAX98357A + loa])
  end
  S <-->|"WebSocket/TLS<br/>JPEG + ADPCM"| SRV[Server AI]
```

Nguyên tắc thiết kế: các khối (camera, thu âm, giao thức, hàng phát, loa) **không gọi lẫn nhau**. Chỉ [audio_service.cpp](src/audio/audio_service.cpp) biết trình tự và nối chúng lại. Chi tiết: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Những bài toán đã giải

Mỗi mục đều tìm ra bằng đo trên phần cứng thật; câu chuyện đầy đủ ở [docs/ENGINEERING_NOTES.md](docs/ENGINEERING_NOTES.md).

- **Đẩy dữ liệu khựng 6–13 s rồi rớt socket.** Nguyên nhân nằm trong core Arduino: hạn kết nối TLS bị dùng luôn làm hạn ghi, và bộ đệm gửi TCP chỉ 5,7 KB. Sửa ngay tại socket của firmware, thời gian đẩy ảnh còn 88–487 ms.
- **Camera hỏng một chân dữ liệu (không ra khung nào).** Chuyển cảm biến sang xuất ảnh thô và viết bộ nén [YUV422 → JPEG](src/camera/jpeg_yuv.cpp) riêng, có thu nhỏ 2×2 ngay lúc đọc; khung 400×300 nén trong ~90 ms.
- **RAM không đủ cho TLS.** Một phiên mbedTLS cần ~45 KB RAM liền: mở phiên trước khi cấp bộ đệm khác, giữ một socket suốt đời máy, cấp phát lớn một lần lúc khởi động.
- **Mất chữ đầu câu.** Chụp xong mới thu thì mất 220–480 ms đầu. Đưa việc chụp sang task riêng để mic mở ngay khi bấm.
- **Tranh chấp giữa các task.** Hàng phát chỉ một task được xoá; câu trả lời của lượt cũ đến muộn bị chặn theo mã lượt.

### Số đo trên phần cứng thật

| Chỉ số | Kết quả |
|---|---|
| Nhả nút → nhận câu trả lời | 159–505 ms |
| Ảnh sẵn sàng sau khi bấm | ~300 ms |
| Hình cảnh báo vật cản | ~5 khung/s, tuổi khung ~200 ms |

Đo qua Wi-Fi với server thật; mạng yếu thì chậm hơn.

## Phần cứng

| Linh kiện | Vai trò |
|---|---|
| Seeed XIAO ESP32S3 Sense (8 MB flash, 8 MB PSRAM) | MCU, Wi-Fi, camera, mic |
| Camera OV2640 | Ảnh cho OCR và mô tả cảnh |
| Mic PDM trên board | Thu giọng nói |
| MAX98357A + loa 3 W 8 Ω | Phát câu trả lời |
| Nút nhấn | Giữ để nói (nút BOOT dùng thay được khi thử) |

Sơ đồ nối chân: [docs/HARDWARE.md](docs/HARDWARE.md).

## Chạy thử

Cần [arduino-cli](https://arduino.github.io/arduino-cli/) (hoặc Arduino IDE) và core `esp32:esp32` 3.3.x. Không cần thư viện ngoài.

```bash
git clone https://github.com/pngochuong/your-eyes-esp32-firmware.git
cd your-eyes-esp32-firmware

cp secrets.example.h secrets.h      # điền Wi-Fi 2.4 GHz

arduino-cli compile --upload -p <CỔNG> \
  -b "esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB" .
```

Mở Serial Monitor ở 115200 baud. Thấy `Audio san sang` là firmware đã chạy; gõ `v` để xem trạng thái phiên.

Để hỏi đáp được, kính cần server và token riêng (nạp vào NVS, không nằm trong mã nguồn). Xem [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Cấu trúc repo

```
your-eyes-esp32-firmware.ino   setup() + loop()
app_config.h  board_config.h   server, chân GPIO, model camera
secrets.example.h              mẫu cấu hình Wi-Fi
src/
  audio/    điều phối, thu, ADPCM, hàng phát, loa
  camera/   điều khiển cảm biến, chụp, live, nén JPEG
  net/      Wi-Fi, WebSocket tự viết, giao thức phiên, token
  web/      web server xem hình trực tiếp
  diag/     lệnh chẩn đoán qua Serial
  util/     cấp phát bộ nhớ, đo thời gian
assets/cues/   clip âm thanh gốc
tools/         sinh clip vào flash, nạp token, test đầu-cuối
test/          sketch kiểm phần cứng độc lập
docs/          kiến trúc, phần cứng, phát triển, giao thức
```

## Giới hạn hiện tại

- TLS chưa xác thực chứng chỉ server (`setInsecure()`).
- Web server xem hình không có mật khẩu — chỉ dùng trong mạng tin cậy.
- Chưa có test tự động; kiểm chứng bằng biên dịch, lệnh chẩn đoán Serial và [kịch bản đầu-cuối](tools/demo_e2e.py).
- Chưa khử tiếng vọng (AEC).

## Ghi nhận

- Web server và trang điều khiển camera dựa trên ví dụ `CameraWebServer` của Espressif (Apache 2.0).
- Đóng góp của từng thành viên: xem lịch sử commit.
