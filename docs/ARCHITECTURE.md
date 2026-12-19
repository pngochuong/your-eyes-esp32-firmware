# Kiến trúc firmware

Tài liệu cho người đọc hoặc sửa mã. Hợp đồng từng khung dữ liệu với server: [FIRMWARE_ENDPOINTS.md](FIRMWARE_ENDPOINTS.md).

## Khởi động

```
setup()
  cameraStart()         camera hỏng vẫn chạy tiếp (lượt hỏi chỉ gửi tiếng)
  wifiConnect(30 s)     chọn AP mạnh nhất; mất mạng vẫn chạy tiếp
  startSession()        mở WebSocket + gửi hello — làm SỚM, khi RAM còn liền
  startCameraServer()   chỉ khi có mạng và camera
  startAudio()          cấp bộ đệm, mở I2S, tạo task audio và live
loop()                  10 s một lần: trông chừng Wi-Fi
```

## Task

| Task | Core | Việc | Vì sao tách |
|---|---|---|---|
| `audio` | 1 | Nút, thu mic, phát loa, điều phối | Nơi duy nhất biết trình tự |
| `wssess` | 0 | Mọi đọc/ghi socket, ping, backoff | mbedTLS không cho hai task dùng chung một phiên |
| `live` | 1 | Chụp và nén theo lệnh server, ảnh của lượt hỏi | Chụp không được chặn việc đọc mic |
| `livetx` | 0 | Gửi khung live mới nhất | Đường lên chậm không làm chậm nhịp chụp |
| `httpd` | — | Web server, stream MJPEG | Của ESP-IDF |

## Các khối

| Khối | File | Lo | Không lo |
|---|---|---|---|
| Điều phối | `audio/audio_service` | Trình tự một lượt, nối live ↔ camera | — |
| Phiên | `net/device_session` | `hello`, hàng gửi có thứ tự, mã đóng, parse JSON | Tiếng, ảnh, nút |
| WebSocket | `net/ws_client` | RFC 6455: bắt tay, khung, ping/close | JSON, giao thức |
| Hàng phát | `audio/play_queue` | Một luồng ADPCM và mốc gắn vào vị trí; hàng khẩn | Giải mã, I2S |
| Loa | `audio/audio_player` | Phát theo hàng, preroll, cắt ngang | Mạng, nút |
| Thu âm | `audio/audio_recorder`, `audio_dsp` | Đọc mic, lọc, khuếch đại | Gửi đi đâu |
| Codec | `audio/adpcm_codec` | IMA ADPCM 4:1, hai chiều | I/O |
| Camera | `camera/camera_device`, `camera_tuning`, `camera_capture`, `camera_live` | Cảm biến, phơi sáng, chụp | WebSocket (nhận hàm `send` từ ngoài) |
| Nén ảnh | `camera/jpeg_yuv` | YUV422 → JPEG, không cấp phát | Camera |

Thêm tính năng cần phối hợp hai khối thì nối ở `audio_service`, không cho hai khối gọi nhau.

## Một lượt hỏi

```mermaid
sequenceDiagram
  participant U as Người dùng
  participant K as Kính
  participant S as Server
  U->>K: giữ nút
  K->>S: turn_start
  par
    K->>S: 0x01 ảnh JPEG
  and
    K->>S: 0x03 tiếng ADPCM, từng khối ~1 KB
  end
  U->>K: nhả nút
  K->>S: turn_end
  S->>K: reply (mã cue, có tiếng hay không)
  K-->>U: phát cue từ flash
  S->>K: 0x02 tiếng ADPCM
  K-->>U: phát ra loa
  S->>K: reply_end
  K->>S: played (mốc thời gian phát)
```

- **Bấm khi đang phát** sẽ cắt ngang. Câu trả lời của lượt cũ còn trên đường bị bỏ nhờ so mã lượt.
- **Bấm mà không nói** vẫn gửi `turn_end`: server hiểu là lệnh "dừng".
- **Không có `reply` sau 15 s**, hoặc đường lên kẹt quá 6 s, thì kêu bíp báo lỗi.

## Đường phát

`play_queue` giữ ba loại dữ liệu, theo thứ tự ưu tiên:

1. **Clip cảnh báo khẩn** (`0x05`): cắt câu đang đọc; clip mới đè clip cũ; bấm nút không xoá nó.
2. **Cue khẩn từ flash** (hướng dẫn khi live).
3. **Luồng `0x02`**, kèm mốc `reply` / cue / `reply_end` gắn vào đúng vị trí byte.

Task mạng chỉ ghi, task audio chỉ đọc và là nơi duy nhất được xoá.

## Live

Server quyết định hoàn toàn: `cam` (chụp liên tục), `capture` (một ảnh), `end`. Cảnh báo vật cản (`nav`) vẫn chạy khi người dùng bấm hỏi; đọc chữ (`ocr`) thì bị lượt mới huỷ, và tự dừng nếu server im quá 45 s.

Khi đường lên đang bận với một lượt hỏi, khung live chỉ được chen theo giới hạn byte để tiếng của người dùng đi trước. Khung chờ quá 250 ms bị bỏ vì server không dùng khung cũ.

Với `nav`, kính tự chỉnh phơi sáng (vòng kín theo độ sáng khung, trần ~27 ms) để hình không nhoè khi đi.

## Bộ nhớ

| Bộ đệm | Cỡ | Nơi |
|---|---|---|
| Bản thu PCM | 10 s × 16 kHz ≈ 320 KB | PSRAM |
| ADPCM gửi đi | ¼ bản thu | PSRAM |
| Hàng phát | 512 KB (~64 s tiếng) | PSRAM |
| Phiên TLS | ~45 KB liền | RAM nội |

Bộ đệm lớn xin một lần lúc khởi động để tránh phân mảnh. Nếu mở lại TLS hỏng nhiều lần **và** khối RAM nội liền dưới 44 KB, kính tự khởi động lại.

## Phần còn lại từ giao thức cũ

Firmware vẫn xử lý khung JSON `hazard` và cuộc gọi song công (`call_state`, mục 16 của hợp đồng). Server hiện tại không gửi hai loại này; giữ lại để tương thích.
