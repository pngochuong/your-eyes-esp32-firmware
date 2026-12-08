# VisionCare — Project Context

⚠️ **Board hiện tại: Seeed XIAO ESP32S3 Sense (đổi 2026-11-23, trước là GOOUUU N16R8 CAM).** Mic là PDM on-board, loa chạy I2S1 riêng, camera chân khác — xem §2. Mô tả bên dưới về GOOUUU/INMP441 là lịch sử, bảng chân mới ở mục "Pin map".

Thiết bị hỗ trợ người khiếm thị chạy trên ESP32-S3: **cắm điện là tự nối Wi-Fi + mở phiên WebSocket `wss://api.visioncare-host.uk/v2/session`, giữ suốt → giữ nút → chụp ảnh + thu giọng nói, đẩy dần lên socket → phát câu trả lời, cue, cảnh báo vật cản ra loa; live OCR/chỉ đường theo lệnh server**. Kèm một web server phụ để xem hình trực tiếp và chỉnh cảm biến.

Hợp đồng với server: [FIRMWARE_ENDPOINTS.md](FIRMWARE_ENDPOINTS.md) (nguồn sự thật). Đường `POST /process` cũ **đã gỡ khỏi firmware** (2026-10-20).

Firmware Arduino (sketch `.ino` + thư mục `src/`). Không phải project PlatformIO, không có CMake, không có test tự động — kiểm chứng bằng biên dịch trong Arduino IDE và các lệnh chẩn đoán qua Serial.

---

## 1. Luồng chạy chính

```
setup()                      your-eyes-esp32-firmware.ino
  cameraStart()              không có camera → dừng hẳn, không dựng web server
  webLedBegin()
  wifiConnect(30s)           mất Wi-Fi vẫn đi tiếp (nút/mic/loa phải sống)
  startSession()             mở WS + hello NGAY — TRƯỚC httpd/audio (TLS cần ~45 KB RAM nội liền)
  startCameraServer()        chỉ khi có IP
  startAudio()               bộ đệm, I2S, task "audio" + task "live"
loop()                       chỉ trông chừng Wi-Fi, cứ 10 s một lần

task "wssess" (core 0)       device_session.cpp — MỌI I/O socket
  hello → hello_ok, ping 25 s, backoff 0.5→8 s, 4000/4401 không tự mở lại
  gửi theo hàng: turn_start → 0x01 ảnh → 0x03 tiếng (theo luồng) → turn_end; 0x04 live xen giữa
  nhận: reply/0x02/reply_end/hazard/cue/cam/capture/end → handler của audio_service

task "audio" (core 1)        audio_service.cpp — nơi DUY NHẤT biết trình tự
  consolePoll()
  bấm BTN  → pqFlush (ngắt phát) → turn_start → photoCapture() → 0x01
           → recordWhileHeld() nén ADPCM + đẩy 0x03 từng 1 KB → nhả → turn_end
  rảnh     → playerPump(): clip khẩn (hazard) > mốc (cue, played) > tiếng 0x02

task "live" (core 0)         camera_live.cpp — chụp theo `cam`/`capture`, gửi 0x04
core 0                       Wi-Fi/TCP + esp_http_server (stream MJPEG)
```

Các khối con (`camera_capture`, `camera_live`, `audio_recorder`, `audio_dsp`, `device_session`, `play_queue`, `audio_player`) **không biết gì về nhau**. Muốn đổi trình tự → sửa `audio_service.cpp`, đừng sửa các khối.

---

## 2. Phần cứng đang dùng (BOM)

| # | Linh kiện | Vai trò | Nguồn | GPIO / kết nối | Trạng thái |
|---|---|---|---|---|---|
| 1 | **Seeed XIAO ESP32S3 Sense** (ESP32-S3R8, 8 MB flash, 8 MB OPI PSRAM) | MCU, Wi-Fi, camera, mic | 5 V qua USB-C | xem pin map bên dưới | ✅ trong firmware (từ 2026-11-23) |
| 2 | **MAX98357A** I2S Class-D amp | Phát câu trả lời ra loa | VIN 5 V (khuyến nghị) | BCLK=D3/GPIO4, LRC=D4/GPIO5, DIN=D5/GPIO6 (I2S1); SD/MODE thả nổi | ⏳ chưa cắm (code đã sẵn) |
| 3 | **Mic PDM on-board** (MSM261D3526H1CPM, trên expansion Sense) | Thu giọng nói | từ board | CLK=GPIO42, DATA=GPIO41, I2S0 PDM RX — **không đấu dây** | ✅ đo 2026-11-23: có tín hiệu |
| 4 | **Loa mini 3 W 8 Ω** | Ngõ ra tiếng | từ SPK± của MAX98357A | không nối GPIO | ✅ |
| 5 | **Camera trên XIAO Sense: OV2640** (boot in `PID 0x0026`, xác nhận 2026-12-08; lần đo 2026-11-23 ra PID 0x3660 = OV3660 là module khác đã thay) | Ảnh cho OCR + mô tả cảnh + stream web | qua đầu nối B2B | `CAMERA_MODEL_XIAO_ESP32S3` trong `camera_pins.h`; XCLK 20 MHz | ✅ chụp 800x600 OK |
| 6 | **MKE-M02 Button Module** | Nút giữ-để-nói | 3V3 | SIG=D0/GPIO1, `INPUT_PULLUP`, active LOW. Tạm dùng nút BOOT (GPIO0, `BTN_ALT`) khi chưa cắm | ⏳ chưa cắm |
| 7 | Breadboard 400 point | Prototype | — | — | chưa test |
| 8 | Jumper wire | Đấu nối | — | — | chưa test |

Nguồn: [BangTomTat.csv](BangTomTat.csv) (bảng đầy đủ: dòng tiêu thụ, kích thước, độ tin cậy từng số liệu).

### Pin map (chốt trong [app_config.h](app_config.h)) — XIAO ESP32S3 Sense

Nhãn XIAO → GPIO: D0=1 · D1=2 · D2=3 · D3=4 · D4=5 · D5=6 · D6=43 · D7=44 · D8=7 · D9=8 · D10=9.

| Chức năng | GPIO (nhãn) |
|---|---|
| Mic PDM on-board: CLK / DATA | 42 / 41 (không đấu dây, I2S0) |
| Amp MAX98357A: BCLK / LRC / DIN | **4 (D3) / 5 (D4) / 6 (D5)** (I2S1, TX) |
| Nút giữ-để-nói (SIG) | 1 (D0), active LOW. `BTN_ALT` = BOOT GPIO0 dùng tạm |
| Camera XCLK / SIOD / SIOC / PCLK / VSYNC / HREF | 10 / 40 / 39 / 13 / 38 / 47 |
| Camera D0–D7 (Y2..Y9) | 15, 17, 18, 16, 14, 12, 11, 48 |
| LED vàng user trên board | 21 (bật khi LOW) — chưa dùng |
| Đèn chiếu sáng (FLASH_LED_PIN) | **-1 = chưa lắp** |

Chân **còn trống**: D1=2, D2=3 (strap, tránh), D6=43/D7=44 (UART0, console đã ở USB nên dùng được), D8–D10=7/8/9 (chung thẻ SD). 🔴 Mic PDM chỉ có trên I2S0 của S3 nên loa phải ở I2S1 → hai cổng độc lập, hết ràng buộc "TX/RX chung khối clock" của board cũ (các mục §5 nói về điều đó chỉ còn là lịch sử).

### Cài đặt Arduino IDE (bắt buộc)

Board `XIAO_ESP32S3` · PSRAM `OPI PSRAM` · Partition `Default with spiffs (3MB APP/1.5MB SPIFFS)` · Flash 8MB (cố định) · USB CDC On Boot mặc định đã bật · arduino-esp32 core 3.3.x.
Không chọn PSRAM OPI thì không đủ RAM cho buffer audio/camera.

Thư viện: `esp32-camera`, `driver/i2s_std.h` (ESP-IDF, không dùng `ESP_I2S`), `WiFi`/`WiFiClientSecure`, `esp_http_server`, `Preferences` (NVS), `mbedtls` (SHA1/base64 cho bắt tay WS). WebSocket tự viết ở `src/net/ws_client` — core không kèm `esp_websocket_client`.

### Máy build — trạng thái thực tế

⚠️ Phần này trước đây mô tả một máy khác (user `PCPV`, sketch ở `e:\VisionCare`, board ở COM11). Đã đo lại trên máy hiện tại:

| Mục | Giá trị |
|---|---|
| Thư mục project | `d:\Study\innostar\your-eyes-esp32-firmware` |
| Thư mục data (core + tool) | `C:\Users\Ho Hoang Luan\AppData\Local\Arduino15` — **có đủ** |
| Core đã cài | `esp32:esp32` **3.3.10** |
| Toolchain | `esp-x32` 2601 (dùng cho core 3.x) + `s3-gcc` 2021r2-p5 (thừa từ core 2.x) |
| esptool | 4.5.1 và 5.3.0 |
| **Arduino IDE** | `D:\AppDownload\Arduino IDE\` — bản **2.3.10**. 🔴 Cài trên **ổ D**, không phải `C:\Program Files` hay `LOCALAPPDATA\Programs` — quét mấy chỗ đó là trượt. Lối tra chắc ăn: registry `Uninstall`, hoặc shortcut `%APPDATA%\...\Start Menu\Programs\Arduino IDE.lnk` |
| **arduino-cli** | `D:\AppDownload\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe` — **1.5.1**, đi kèm IDE. **KHÔNG có trong PATH**, phải gọi bằng đường dẫn đầy đủ |
| Thư viện cài riêng | không có — mọi thứ project dùng đều đi kèm core hoặc nằm trong `src/` |

CLI kèm IDE dùng chung `Arduino15` ở trên, `core list` cho thấy đúng `esp32:esp32 3.3.10` — không cần cài thêm gì.

### Tên thư mục phải khớp tên sketch

Arduino bắt buộc thư mục sketch cùng tên với file `.ino` trong nó, nếu không `compile` báo *"main file missing from sketch"*.

Đã xử: sketch chính tên **`your-eyes-esp32-firmware.ino`** (trước là `VisionCare.ino`, đổi bằng `git mv` nên history còn nguyên). Đổi tên thư mục repo thì phải đổi tên file `.ino` theo.

### Cổng COM

| Cổng | Là gì |
|---|---|
| **COM8** | ✅ **board XIAO** (đo 2026-11-23; COM10 là của board GOOUUU cũ) — hiện là "USB Serial Device", trạng thái `OK`. 🔴 Số COM **đổi theo lần cắm** (trước là COM8): tra lại bằng `Get-CimInstance Win32_PnPEntity \| ? Name -match 'COM\d'` rồi thay `-p COMx` bên dưới |
| COM7 | `USB-SERIAL CH340` — **thiết bị khác**, không phải board này |
| COM3, COM4, COM5, COM6 | Bluetooth ảo |

### Biên dịch + nạp

FQBN đã gộp sẵn các tuỳ chọn bắt buộc — thiếu một cái là không nạp nổi hoặc mất console:

```powershell
$cli = "D:\AppDownload\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"

# chi bien dich (da chay thanh cong)
& $cli compile -b "esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB" "d:\Study\innostar\your-eyes-esp32-firmware"

# bien dich + nap
& $cli compile --upload -p COM8 -b "esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB" "d:\Study\innostar\your-eyes-esp32-firmware"

& $cli monitor -p COM8 -c baudrate=115200
```

🔴 **Với board GOOUUU cũ (FQBN `esp32s3`) `CDCOnBoot=cdc` là bắt buộc; với `XIAO_ESP32S3` thì mặc định đã bật (đã thử, Serial lên).** Board nối PC qua **USB gốc của ESP32-S3** (`VID_303A&PID_1001`, USB-Serial/JTAG) — không có cầu UART trên board, nên **không có COM thứ hai**. Mặc định `CDCOnBoot=default` đẩy `Serial.print` ra UART0 (GPIO 43/44) → nạp xong máy chạy bình thường nhưng Serial **câm hoàn toàn**, rất dễ tưởng là firmware chết.

Mốc so sánh kích thước — lệch nhiều so với nó thì có gì đó vừa đổi:

| Bản dựng | Program storage | RAM tĩnh |
|---|---|---|
| không `CDCOnBoot` | 1228818 byte (39%) | 70268 byte (21%) |
| có `CDCOnBoot=cdc` + chẩn đoán Wi-Fi | 1246867 byte (39%) | 70656 byte (21%) |
| **+ `perf_probe`** (đo tại chỗ, 2026-08-15) | 1249727 byte (39%) | 70792 byte (21%) |
| **+ ADPCM hai chiều** (2026-08-15) | **1252187 byte (39%)** | **70800 byte (21%)** |
| **+ chọn đường phát theo byte thật** (2026-08-16) | **1252939 byte (39%)** | **70800 byte (21%)** |
| **+ pipeline 4 bước, đẩy ảnh sớm, cue** (2026-08-18) | 1291647 byte (41%) | 77192 byte (23%) |
| **+ ADPCM theo luồng, bỏ IPv6, gom miếng 4 KB** (2026-08-19) | 1290595 byte (41%) | 77328 byte (23%) |
| **WS `/v2/session`, 31 cue clip trong flash, live, bỏ HTTP/MP3** (2026-10-20) | 1488535 byte (47%) | 84880 byte (25%) |
| **+ DEVICE_ID, đo trễ tiếng, TCP connect 6 s, gọn log boot** (2026-10-21) | 1492023 byte (47%) | 85008 byte (25%) |
| **XIAO ESP32S3 Sense: mic PDM, I2S1 cho loa, lệnh `l`** (2026-11-23, partition 3 MB nên % khác) | **1478304 byte (44%)** | **84836 byte (25%)** |

Tra tên tuỳ chọn khác của board: `arduino-cli board details -b esp32:esp32:esp32s3`.

---

## 3. Cấu trúc mã

**Gốc thư mục = những gì người dùng sửa. `src/` = mã.**

| File gốc | Nội dung |
|---|---|
| [your-eyes-esp32-firmware.ino](your-eyes-esp32-firmware.ino) | **SSID + mật khẩu Wi-Fi** (dòng 37–38), rồi `setup()` + `loop()` |
| [app_config.h](app_config.h) | endpoint API, timeout mạng, chân GPIO, XCLK, thông số thu âm |
| [board_config.h](board_config.h) | chọn model camera (`CAMERA_MODEL_ESP32S3_EYE`) |
| [camera_pins.h](camera_pins.h) | sơ đồ chân camera theo model |
| [HUONG_DAN_LAP_TUNG_BUOC.md](HUONG_DAN_LAP_TUNG_BUOC.md) | nhật ký bring-up 8 giai đoạn + số liệu đo thực tế |
| [GHI_CHU_PHIEN_2026-08-19.md](GHI_CHU_PHIEN_2026-08-19.md) | ADPCM theo luồng, gỡ IPv6, các con số đo được và việc còn lại |
| [HUONG_DAN_SERVER.md](HUONG_DAN_SERVER.md) | **hợp đồng board ↔ server**: byte gửi lên, 4 định dạng nhận về, ngưỡng tốc độ nhả, các mốc timeout, lệnh ffmpeg/curl |
| [BangTomTat.csv](BangTomTat.csv) | bảng linh kiện đầy đủ |
| [README.md](README.md) | giới thiệu project |
| [HUONG_DAN_MKE_M21_4G.md](HUONG_DAN_MKE_M21_4G.md) | hướng dẫn module 4G MKE-M21 — **nhánh riêng, chưa nằm trong luồng chính** |
| [test/](test/) | sketch thử độc lập: `Test_MKE_M21`, `Test_MKE_M21_PPP`. Arduino **không** biên dịch thư mục này cùng sketch chính (chỉ `src/` mới được biên dịch đệ quy) |
| [FIRMWARE_ENDPOINTS.md](FIRMWARE_ENDPOINTS.md) | **hợp đồng WS với server** (nguồn sự thật) |
| `cues/` | bản sao bộ cue clip của server + `manifest.json` |
| [tools/](tools/) | `gen_cue_clips.py` (cues/ → `src/audio/cue_clips_data.h`), `nap_token.ps1` (.env → NVS qua Serial) |
| `.env` | token kính — **không commit** (đã có trong `.gitignore`) |

### `src/camera/`
| File | Việc |
|---|---|
| [camera_device](src/camera/camera_device.h) | dựng `camera_config_t`, `cameraStart()/cameraReinit()/cameraIsReady()`. **Nguồn duy nhất** của frame size + JPEG quality |
| [camera_tuning](src/camera/camera_tuning.h) | profile cảm biến cho OCR, `cameraWarmUp()`, in setting. Mọi lý do "vì sao đặt số này" nằm trong `.cpp` |
| [camera_capture](src/camera/camera_capture.h) | `photoCapture()` chụp một LOẠT rồi giữ khung nét nhất vào PSRAM (khoá camera, ép về SVGA, bỏ khung sót của live); đèn chiếu sáng; `photoMeasureSharpness()` |
| [camera_live](src/camera/camera_live.h) | task "live": `liveCam()` chụp liên tục theo fps, `liveCapture()` một ảnh, `liveStop()`, `liveOnPress()` (chỉ dừng OCR, nav sống qua lượt mới). Gửi qua hàm `send` được truyền vào — không biết WS |

`camera_device` còn có `cameraLock()/cameraSetMode()/cameraUseDefault()`: camera init ở **UXGA** để cấp frame buffer đủ lớn cho `capture uxga`, rồi hạ về SVGA ngay.

### `src/net/`
| File | Việc |
|---|---|
| [wifi_manager](src/net/wifi_manager.h) | `wifiConnect()`, `wifiSelfTest()` (Wi-Fi → DNS → TCP/TLS; bỏ qua chặng TLS nếu RAM nội liền < 50 KB) |
| [ws_client](src/net/ws_client.h) | WebSocket RFC 6455 tối giản trên `WiFiClientSecure`: upgrade + kiểm `Sec-WebSocket-Accept`, khung gửi có byte loại, cắt khung nhận thành miếng, tự trả ping/close. Không thread-safe — chỉ task "wssess" gọi |
| [device_session](src/net/device_session.h) | giao thức server: hello/hello_ok, ping, backoff, mã đóng, parse JSON phẳng, hàng gửi có thứ tự, ô khung live |
| [device_token](src/net/device_token.h) | token trong NVS (`Preferences`, namespace `visioncare`). Không bao giờ in ra |

### `src/audio/`
| File | Việc |
|---|---|
| [audio_i2s](src/audio/audio_i2s.h) | mở kênh I2S full-duplex, `i2sSetSampleRate()`, `i2sWriteSilence()` |
| [audio_buffers](src/audio/audio_buffers.h) | `recBuf[]` (thu) + `sendBuf[]` (ADPCM thô gửi 0x03) + `stageBuf[]` (512 KB cho play_queue) — xin MỘT lần lúc khởi động, giữ đến khi tắt máy |
| [audio_recorder](src/audio/audio_recorder.h) | `recordWhileHeld()`, `measureNoiseOnly()` — chỉ đọc mic |
| [audio_dsp](src/audio/audio_dsp.h) | làm việc TẠI CHỖ trên `recBuf[]`: `quietestRms()`, `highBandRms()`, `noiseGate()`, `normalizeRecording()` |
| [adpcm_codec](src/audio/adpcm_codec.h) | IMA/DVI ADPCM 4-bit nén 4:1, dùng cho CẢ hai chiều. Thuần số nguyên, không cấp phát, không biết gì về HTTP/I2S |
| [audio_cues](src/audio/audio_cues.h) | `cueFind(id)` tra clip trong flash, `cueVersion()`, `cueError()` (bíp 400 Hz, không cần mạng) |
| `cue_clips_data.h` | 31 clip của server dạng mảng C — **sinh bằng `python tools/gen_cue_clips.py`** từ `cues/` (kiểm sha256 theo manifest). Đừng sửa tay |
| [play_queue](src/audio/play_queue.h) | một luồng ADPCM + mốc gắn vào vị trí (REPLY / CUE / REPLY_END) + hàng clip khẩn. Task mạng ghi, task audio đọc. `pqFlush()` CHỈ task audio gọi |
| [audio_player](src/audio/audio_player.h) | `playerPump()` phát theo hàng: clip khẩn cắt ngang, cue đúng chỗ, preroll, giữ lại một khối để vuốt nhỏ cuối câu, báo `played`; `playTone()` để chẩn đoán |
| [audio_service](src/audio/audio_service.h) | **điều phối** — file duy nhất biết trình tự nút → ảnh → tiếng → phiên WS → loa, và nối live ↔ camera |

### `src/web/`, `src/diag/`, `src/util/`
| File | Việc |
|---|---|
| [web_server](src/web/web_server.h) | cổng 80: `/`, `/capture`, `/status`, `/control`, `/bmp`, `/xclk`, `/reg`, `/greg`, `/pll`, `/resolution` · cổng 81: `/stream` (MJPEG) |
| [web_index_html.h](src/web/web_index_html.h) | trang HTML nhúng (949 dòng, gzip trong mảng byte) |
| [web_led](src/web/web_led.h) | LED onboard `LED_GPIO_NUM` chạy PWM, chỉnh qua `/control?var=led_intensity`. **Khác** đèn chiếu sáng của `camera_capture` |
| [serial_console](src/diag/serial_console.h) | phân phối lệnh `=`/`v/p/b/c/m/t/w/s/n/r` |
| [audio_diag](src/diag/audio_diag.h) | `diagSlotCompare()`, `diagSpeakerTone()`, `diagNoiseVsCamera()` |
| [camera_diag](src/diag/camera_diag.h) | `diagCaptureTest()` chụp thử + đo độ nét |
| [mem_alloc](src/util/mem_alloc.h) | `bigAlloc()` — **cửa duy nhất** cấp phát vài trăm KB, ưu tiên PSRAM rồi lui về RAM trong |
| [perf_probe](src/util/perf_probe.h) | `perfBegin/perfMark/perfReport` đo từng chặng một lần bấm nút; `memReport()` tách **RAM nội** khỏi PSRAM (còn trống / khối liền lớn nhất / thấp nhất từng chạm). Chỉ ghi và in — gỡ hết lời gọi thì chương trình chạy y hệt |

---

## 4. Sửa gì thì vào đâu

| Muốn đổi | File |
|---|---|
| Wi-Fi SSID / mật khẩu | **Không cần sửa code**: không nối được thì kính phát AP `VisionCare-Setup` (mật khẩu `visioncare`), vào `192.168.4.1`, chọn mạng + nhập mật khẩu → NVS (`src/net/wifi_portal.cpp`), tự khởi động lại. Mạng đã lưu ưu tiên hơn hằng số mặc định ở [your-eyes-esp32-firmware.ino:37](your-eyes-esp32-firmware.ino#L37). Cổng chỉ chạy khi nối hỏng, 180 s, lưu xong `esp_restart()` để heap sạch cho TLS (+13 KB flash, RAM bình thường +0) |
| Endpoint WS, công tắc TLS/LAN | [app_config.h:22-57](app_config.h#L22-L57) |
| Token kính | NVS — `tools/nap_token.ps1` hoặc lệnh `=` |
| Bộ cue clip | `cues/` rồi `python tools/gen_cue_clips.py` |
| Chân GPIO I2S / nút / đèn | [app_config.h:83-108](app_config.h#L83-L108) |
| Tần số thu, trần thời gian thu | [app_config.h:121-124](app_config.h#L121-L124) |
| XCLK camera | [app_config.h:81](app_config.h#L81) |
| Model camera | [board_config.h:16](board_config.h#L16) |
| Độ phân giải / chất lượng JPEG / profile cảm biến | `src/camera/camera_device.cpp` + `camera_tuning.cpp` |
| Ngưỡng lọc ồn, độ khuếch đại bản thu | `src/audio/audio_dsp.cpp` |
| Kích thước khối ADPCM (đánh đổi chống lỗi ↔ phí 4 byte/khối) | `src/audio/adpcm_codec.h` — `ADPCM_BLOCK_BYTES` |
| Preroll, chờ khối trễ, âm lượng phát | `src/audio/audio_player.cpp` |
| Ping, backoff, timeout hello, cỡ miếng tiếng gửi | `src/net/device_session.cpp` |
| Hạn chờ reply, tự khởi động lại khi hết RAM TLS | `src/audio/audio_service.cpp` |
| Trình tự một lượt, nối live ↔ camera | `src/audio/audio_service.cpp` |

**Quy ước:** `app_config.h` chỉ chứa thứ dùng chung nhiều khối. Các nút vặn riêng của một khối nằm ngay trong `.cpp` của khối đó, cạnh dòng mã dùng tới nó — đừng kéo lên `app_config.h`.

---

## 5. Ràng buộc đã trả giá để biết — đừng phá

- **Mọi file trong `src/` phải là `.cpp`, không `.ino`.** Arduino tự sinh prototype chèn lên đầu file gộp, trước `#include <WiFiClientSecure.h>` → `redeclared as different kind of entity`. Đổi lại: mỗi `.cpp` phải tự `#include <Arduino.h>`.
- **Arduino chỉ biên dịch đệ quy trong `src/`**, không vào thư mục con khác ở gốc. Module mới bắt buộc nằm trong `src/`.
- **I2S TX và RX dùng CHUNG một khối clock.** Không thể "tắt loa khi thu" bằng cách disable TX. `i2sSetSampleRate()` phải tắt cả hai chiều. Đã thử bật riêng RX trong một cặp full-duplex để né TX: `i2s_channel_read()` **chặn vĩnh viễn**, task đọc mic đứng im, nhìn ngoài giống hệt mic hỏng.
- **Bật I2S TX mà không ghi gì vào = loa RÈ TO liên tục.** Đệm DMA TX sâu `dma_desc_num × dma_frame_num` = 8 × 480 = **240 ms**, và lúc vừa `i2s_channel_enable()` thì nó rỗng; `auto_clear = true` không cứu được. Phải **mồi đầy** ~400 ms im lặng ngay sau khi enable, rồi mới duy trì đều. 🔴 Chỉ làm vế duy trì mà bỏ vế mồi thì **vẫn rè** — ghi bù 32 ms mỗi 32 ms đúng bằng tốc độ DMA tiêu thụ, nên bộ đệm không bao giờ đầy lên, cứ lơ lửng ở mức cạn và liên tục chạm đáy.
- **🔴 `pgm_read_word()` phá nát mọi PCM nhúng trong flash.** Nó trả `uint16_t`, nên mẫu `-1` (`0xFFFF`) thành `65535` — nửa âm của dạng sóng bị lật thành số dương khổng lồ. Triệu chứng: tiếng vừa **rè** vừa **gần như không ra tiếng nói**, dù biên độ trong file hoàn toàn bình thường. Trên ESP32 `PROGMEM` vốn vô nghĩa (flash ánh xạ thẳng vào không gian địa chỉ) — đọc mảng như RAM là đúng: `int32_t v = ARR[i];`. Chỉ chép nguyên mẫu code AVR sang mới dính.
- **Tách lỗi phần cứng khỏi lỗi dữ liệu ở đường loa bằng một sin 1 kHz sinh thẳng ra `int16_t`, biên độ ~28000.** Nghe to và trong thì amp/loa/nguồn đều tốt, lỗi nằm ở dữ liệu hoặc mức; nghe nhỏ hoặc rè thì mới đi soi `SD_MODE`, nguồn amp, dây loa. Không có phép thử này thì "nhỏ" và "hỏng" nhìn giống hệt nhau.
- **Đường HTTP `POST /process` cũ đã gỡ (2026-10-20).** Các bài học riêng của nó (đổi sample rate 48↔16 kHz mỗi lượt, chọn đường phát theo 4 byte `RIFF`, `BODY_GAP_MS`, đọc hết thân chunked trước khi giữ phiên keep-alive, `Expect: 100-continue`) nằm trong git history và [HUONG_DAN_SERVER.md](HUONG_DAN_SERVER.md). Trên WS chỉ có ADPCM 16 kHz khối 256 thô — không còn header nào để đọc nhầm.
- **🔴 `pqFlush()` CHỈ task audio được gọi.** Task mạng xoá hàng giữa lúc task audio đang `pqRead()` thì vị trí đọc bị ghi lùi và đoạn cũ phát lại. Socket rớt → task mạng chỉ đặt cờ `s_dropAll`, task audio tự xoá.
- **🔴 Reply của lượt CŨ phải bị chặn sau khi bấm lượt mới.** Server huỷ lượt cũ khi nhận `turn_start`, nhưng những gì nó đã gửi trước đó vẫn tới SAU `pqFlush()`. Chỉ chặn reply có id kính tự sinh (`t...`) mà không phải lượt hiện tại; `result-*` và câu nói của live phải đi qua.
- **🔴 Nav live SỐNG qua lượt mới, OCR live thì không.** `liveOnPress()` chỉ dừng OCR. Dừng nhầm nav là tắt cảnh báo vật cản cho tới khi server gửi lại `cam` — tức không bao giờ, vì server tưởng nav vẫn chạy.
- **🔴 "Đã nhả nút" phải là mức cao LIÊN TỤC, không phải một lần đọc.** Đo 2026-10-21: tín hiệu GPIO1 đứt thoáng qua lúc đang giữ (tiếp xúc lỏng) — `recordWhileHeld()` từng dừng ngay lần đọc cao đầu tiên, bản thu chỉ còn 35–150 ms trong khi người dùng giữ hơn 1 s, server nghe được vài chữ ("Tp") hoặc 0 byte (`no_speech`). Giờ thu dừng sau 100 ms cao liên tục (`RELEASE_STABLE_MS` trong `audio_recorder.cpp`), `waitRelease()` 60 ms, và chỗ quyết định có thu hay không dùng `btnHeld()` (cửa sổ 60 ms). Log in "dung vi: ..." để thấy lý do dừng.
- **🔴 TLS "HỎNG sau 16–22 s" là KẸT MẠNG, không phải hết RAM (đo 2026-10-21).** Hết RAM thì `connect()` lỗi ngay lập tức. PC cùng lúc đo `curl` tới `api.visioncare-host.uk`: thỉnh thoảng SYN mất hẳn (timeout 25 s), thỉnh thoảng 502 từ Cloudflare — tức server/tunnel phía chủ chập chờn (cùng lúc server đóng WS mã **1011**). Thử bắt tay WS từ PC 5 lần: 101 / 502 / 502 / timeout / timeout. Nên trước khi sửa firmware: chạy `curl` song song và hỏi người giữ server. Firmware chỉ làm được: không chờ lâu vô ích — `WS_CONNECT_MS` = 6 s riêng cho chặng TCP (`ws_client.cpp`), TLS vẫn `NET_HANDSHAKE_S` = 15 s.
- **🔴 Đẩy ảnh chậm 3–13 s (đo 2026-10-21, ảnh HD q18 chỉ 36–40 KB).** Server xử lý nhanh (STT 125 ms, hiểu ý 132 ms, reply 257 ms sau nhả) — chậm ở chặng kính → server. Tiếng xếp SAU ảnh trên cùng socket nên cũng chờ theo. Số đo song song trên cùng IP Cloudflare 172.67.176.233: PC đẩy 36 KB trong 0.4–0.95 s (38–85 KB/s); kính 2.4–13 s, vài lượt kẹt `WS: ghi dung o 0/37795 byte sau 6–13 s` rồi socket chết (1006) và mở lại mất 1.2–11 s TLS. `ping` PC→kính lúc rảnh VÀ lúc đang đẩy ảnh: 0% mất gói, TB 26–30 ms → **chặng Wi-Fi LAN khoẻ**; nghẽn nằm ở TCP kính ↔ Cloudflare/server. **Đã loại:** `esp_wifi_set_bandwidth(HT20)` (không đổi gì), RSSI (-40..-46 dBm), sleep Wi-Fi (đã `setSleep(false)`), RAM TLS (lỗi ghi ≠ lỗi connect). **Còn nghi:** (a) server/tunnel đọc chậm → Cloudflare ép cửa sổ TCP đóng (cùng nguồn gốc với 502/1011); (b) khác biệt lwip của kính (RTO, cửa sổ nhỏ). Phép thử quyết định chưa làm: client WS trên PC gửi đúng chuỗi turn_start → 0x01 40 KB → 0x03 → turn_end bằng token thật, đo thời gian từng khung (lưu ý: sẽ đá phiên kính bằng mã 4000).
- **🔴 "Kẹt ghi rồi 1006 sau 6–13 s" là do CHÍNH firmware (tìm ra 2026-10-21).** Core 3.3.x chép `setConnectionTimeout()` vào `sslclient->socket_timeout`, và `send_ssl_data()` bỏ cuộc khi quá số đó mà không đẩy được bản ghi TLS nào. Hạ connect xuống 6 s (`WS_CONNECT_MS`) là hạ luôn hạn ghi xuống 6 s, nên đường lên chậm khựng vài giây thì core tự đóng socket. `setTimeout()` là biến của `Stream`, core TLS **không đọc**. Đã sửa: lớp `WsTlsClient` trả `socket_timeout` về `WS_IO_MS` (20 s) ngay sau connect. `writeAll()` giờ đưa cho core từng miếng 4 KB: `write()` của TLS chỉ trả về khi đã đẩy HẾT buffer, nên log "0/37795" cũ không có nghĩa là chưa đi byte nào. Đường lên chậm thì vẫn chậm, đo cùng ngày qua mạng `A0912b`: ảnh 41 KB mất 8.8 s, 30 KB mất 9.4 s (3–5 KB/s). Server đo được từ 20:45 đường lên của mạng này chậm 3–6×; đó là lỗi mạng, không phải firmware.
- **🔴 Bộ đệm gửi TCP của core quá nhỏ cho đường lên hay mất gói (sửa 2026-10-22).** sdkconfig dựng sẵn của core 3.3.10: `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` 5744 B (4 gói), `CONFIG_LWIP_TCP_RTO_TIME` 3000 ms. Chỉ 4 gói trên đường thì mất một gói hiếm khi đủ 3 dup-ACK → chờ RTO 3 s, 6 s, 12 s. Đo: cùng ảnh 24 KB lúc 381 ms, lúc 2.5 s, lúc 13.4 s. Không build lại được lib, nên `growSendBuffer()` (`ws_client.cpp`) nới `pcb->snd_buf` của đúng socket WS lên 16384 ngay sau connect. Trần thật là `TCP_SND_QUEUELEN` 16 pbuf, nên số lớn hơn vô ích. Boot phải in `TCP: bo dem gui 5744 -> 16384 B`. Sau sửa: ảnh 88–487 ms (8/8), tiếng gửi xong 3–5 ms sau nhả, nhả → reply 159–505 ms; người dùng xác nhận nhanh hơn hẳn. Lên core mới thì kiểm lại tên trường `snd_buf` và hai số sdkconfig.
- **🔴 Mạng nhiều AP cùng tên: phải chọn AP mạnh nhất (sửa 2026-12-08).** Mặc định core `FAST_SCAN` bám AP đầu tiên trùng tên. Trên `UIT Public` kính bám AP -84 dBm, TCP 443 hỏng 8 lần rồi tự khởi động lại; nối lại vào AP gần thì -66 dBm, mở phiên trong 2 s. `wifiConnect()` giờ đặt `WIFI_ALL_CHANNEL_SCAN` + `WIFI_CONNECT_AP_BY_SIGNAL`.
- **🔴 Live không được ăn hết đường lên khi đang có lượt (sửa 2026-12-08).** Vòng gửi từng xen một khung JPEG nguyên (~6 KB, nav 8 fps) sau mỗi miếng tiếng ~1 KB: tiếng của lượt kẹt 25 KB suốt 21 s, reply tới muộn bị chặn là "lượt cũ" (bấm-không-nói để dừng nav mất tác dụng), lượt sau chờ 2.5 s mới được thu nên mất cả câu. Giờ lượt đang bận thì tối đa 1 khung live / `LIVE_TURN_GAP_MS` (2 s), `device_session.cpp`.
- **🔴 Bản thu lặng không được khuếch đại (sửa 2026-12-08).** Mic PDM XIAO lúc lặng: đỉnh 80–97 nhưng RMS ~2 (xung nhọn). Nhân ×64 thành ~-16 dBFS, STT bịa ra chữ ("Đây"). `dspStreamPrep()` giữ hệ số 1 tới khi gặp miếng RMS ≥ `DSP_VOICE_RMS` (16). Phòng ồn/đặt sát loa PC thì vẫn qua ngưỡng — server phải tự lọc thêm.
- **Debug server (spec §7.2):** kính in `server nghe: "<stt>" -> <intent>`, `cue N : <id>` (từ `reply`) và `server noi : "<text>"` (từ `reply_end`). `hello` khai thêm `uptime_ms`, `reset_reason`, `rssi`.
- **Log `WS: server tra 'HTTP/1.1 502 Bad Gateway' thay vi 101`** = TLS xong, Cloudflare nhận, nhưng origin (server) không trả lời. Không phải lỗi kính; kính cứ backoff mở lại.
- **`TLS_MIN_BLOCK` = 44 KB** (`audio_service.cpp`), không còn 48 KB: đã đo khối liền 47–49 KB mà TLS vẫn hỏng vì mạng, ngưỡng 48 KB sát 49140 B nên suýt khởi động lại oan. Quan sát cùng ngày: sau ~7 lần mở hỏng liên tiếp khối liền RAM nội tụt 86004 → 38900 B (phân mảnh do chính các lần thử), nên khởi động lại vẫn chạy đúng thiết kế khi server chết lâu — nhưng nghĩa là **server sập vài phút là kính tự reboot**. Chưa xử: nếu phiền thì tăng `RESTART_FAILS` hoặc giãn backoff sau N lần hỏng.
- **Log boot đã gọn (2026-10-21):** `Serial.setDebugOutput(false)`, bỏ khối "CAMERA INFO"/"SETTING HIEN TAI" (`cameraPrintSettings()` còn định nghĩa nhưng không ai gọi), warm-up chỉ in khung đáng ngờ. Mất log core thì muốn xem lại phải bật `Serial.setDebugOutput(true)` trong `setup()`. `hello.device` = `DEVICE_ID` (`app_config.h`, "glasses-123"); để rỗng thì tự sinh theo MAC.
- **Bấm không nói vẫn phải `turn_end`.** Với server này, bấm-nhả không lời khi đang phát nhạc/chỉ đường = "dừng" (spec mục 5.5). Đã bỏ ngưỡng `MIN_MS` cũ.
- **Mask key WS = 0x00000000 là cố ý.** Hợp lệ cú pháp RFC, XOR với 0 không đổi nên không phải chép + xor 60 KB ảnh. Yêu cầu "khoá không đoán được" là chống đầu độc cache proxy từ JavaScript trình duyệt — không áp dụng cho kính.
- **Hazard tới lúc đang GIỮ nút thì phát sau khi nhả.** Mic và loa chung một cụm I2S full-duplex; phát lúc đang thu thì mic thu luôn tiếng bíp gửi lên STT.
- **`XCLK = 16 MHz` chứ không 20 MHz** vì cáp FPC 75 mm (dài gấp 3 cáp gốc, 8 đường song song không bọc chống nhiễu). Nhanh quá → vệt sọc ngang, `EV-EOF-OVF`, hoặc `esp_camera_init()` trả 0x105.
- **Không gửi `Expect: 100-continue`.** Server không trả `100 Continue` → treo tới timeout. Board tự dựng header nên không dính; nhưng test bằng `curl` phải thêm `-H "Expect:"`.
- **Không có vòng lặp vô hạn trong task audio.** Từng có chế độ chỉnh nét ống kính chờ ký tự Serial — nó chặn luôn task audio, nút mất tác dụng, nhìn ngoài giống hệt thiết bị hỏng. Đã bỏ.
- **Buffer lớn xin một lần lúc khởi động**, không xin theo lần bấm nút — PSRAM phân mảnh sẽ làm cấp phát thất bại giữa chừng và người dùng chỉ thấy máy im lặng.
- **`startAudio()` gọi SAU `startCameraServer()`** để camera + httpd chiếm RAM trước; phần PSRAM còn lại mới là phần audio thật sự được dùng.
- **Ảnh mờ vì PHÒNG TỐI, không phải cấu hình sai.** Mọi thiết lập phần mềm chỉ dịch cân giữa nhoè-chuyển-động và nhiễu-hạt, không tạo thêm ánh sáng. Lối thoát duy nhất: lắp đèn vào `FLASH_LED_PIN`.
- **🔴 Nhánh IPv6 ĐÃ BỊ BỎ HẲN khỏi `wifiConnect()` (2026-08-19).** Đo từ PC nối vào đúng hotspot đang dùng: IPv4 bắt tay TLS 0.19 s, IPv6 không bao giờ nối nổi TCP (chết ở 21 s). Cả hai mạng thiết bị này chạy trên đều vậy — IPv6 chưa cứu được lần nào mà lần nào cũng phá. Muốn dựng lại thì điều kiện phải là *"phân giải được bản ghi A NHƯNG không bắt tay nổi"*, tuyệt đối không phải *"IPv4 không làm được gì"*: cả hai lần rơi vào nhánh đó đều chỉ vì resolver dở vài chục giây. Ghi chú cũ bên dưới giữ lại vì lý do vẫn đúng:
- **Bật IPv6 lên là mất quyền chọn đường.** `NetworkManager::hostByName()` của core 3.3.x có đoạn workaround: hễ interface mang địa chỉ IPv6 toàn cục thì nó hỏi AAAA trước và dùng luôn, **không bao giờ thử IPv4**. Mà `enableIPv6(false)` chỉ xoá cờ `WANT_IP6`, **không thu hồi địa chỉ đã cấp** — lỡ bật rồi thì phải nối lại mạng mới gỡ được. Đã trả giá cho cả hai chiều: hotspot điện thoại **bắt buộc** phải có IPv6 (IPv4 không ra internet), còn router `Ngoc Phat` quảng bá IPv6 nhưng nhà mạng không định tuyến → bật IPv6 lên là mọi kết nối chết ở đúng 15 s dù IPv4 vẫn tốt. Không chọn cứng bên nào được.
- **Đừng dùng `hostByName()` để kết luận "IPv4 hỏng"** — vì lý do trên, nó chưa từng thử IPv4. Muốn tách hai đường phải ép `ai_family` bằng tay qua `lwip_getaddrinfo()`, đúng như `probeFamily()` trong `wifi_manager.cpp`.
- **Bắt tay TCP xong KHÔNG có nghĩa là đường đó dùng được.** Đo thật trên hotspot 4G: `TCP 443 OK (1340 ms)` nhưng TLS trên đúng socket đó chết sau **124 giây**. Nhà mạng có middlebox/CGNAT tự trả SYN-ACK thay server. Mọi phép thử dùng để *quyết định* đường đi phải bắt tay **TLS trọn vẹn** (`tlsReachable()`), không được dừng ở TCP.
- **`setHandshakeTimeout()` là bắt buộc, đơn vị GIÂY.** Tham số timeout của `connect()` chỉ chặn ở mức socket; bắt tay TLS có đồng hồ riêng và rất dài. Thiếu nó đã đo được **124304 ms cho một lần "timeout 15 giây"** — nhìn ngoài giống hệt treo máy.
- **Gọi `enableIPv6(true)` sau khi đã liên kết thì không có địa chỉ.** SLAAC chỉ chạy lúc mới liên kết; bật cờ sau đó phải ngồi chờ router quảng bá định kỳ. Đã đo: chờ 6 s vẫn `KHONG CO`, còn nối lại mạng thì có địa chỉ trong ~2 s. Nên `wifiConnect()` bật cờ rồi `disconnect()` + `begin()` lại.
- **Phép thử IPv4 chạy HAI lần trước khi bỏ sang IPv6.** Trượt oan một lần là trả giá đắt: bật IPv6 rồi thì không gỡ được trong phiên đó, mà trên mạng chỉ định tuyến IPv4 (router gia đình) thì mọi kết nối sau đều chết ở 15 s.
- **Hotspot điện thoại vừa bật thì chặng TCP/TLS hỏng vài chục giây đầu** dù Wi-Fi và DNS đã xanh — link của nhà mạng chưa ổn định. Đã đo: lần đầu hỏng ở đúng 15002 ms, vài phút sau cùng địa chỉ đó bắt tay xong trong 2585 ms. Đừng đi sửa code vì một lần đo; chạy lại `w` sau 1–2 phút trước đã.
- `setInsecure()` đang được dùng cho TLS (không xác thực chứng chỉ) — đã biết, ghi trong hướng dẫn GĐ 6.

---

## 6. API contract

Nguồn sự thật: [FIRMWARE_ENDPOINTS.md](FIRMWARE_ENDPOINTS.md). Tóm tắt phần firmware dùng:

```
WS wss://api.visioncare-host.uk/v2/session        (443, TLS; API_USE_TLS=0 → ws://<LAN>:8000)
  một socket mỗi kính, GIỮ MỞ suốt; server accept trước rồi mới kiểm hello → luôn đọc MÃ ĐÓNG

kính → server
  text  {"t":"hello","device":"glasses-<mac>","token":"<NVS>","cue_version":2,"fw":"2.0.0","accept":"ima_adpcm"}
  text  {"t":"ping"}                                   mỗi 25 s, kể cả lúc rảnh
  text  {"t":"turn_start","turn":"t<boot>-<n>","t_press_ms":...}
  bin   0x01 + JPEG (SVGA)                             ngay sau chụp, trong lúc đang nói
  bin   0x03 + ADPCM thô (IMA 4-bit, 16 kHz, mono, khối 256, KHÔNG RIFF) từng ~1 KB
  text  {"t":"turn_end","turn":...,"t_release_ms":...} kể cả khi bấm không nói (= "dừng")
  bin   0x04 + JPEG                                    khung live, chỉ khi server bật live
  text  {"t":"played","turn":...,"first_byte_ms":...,"first_audio_ms":...}

server → kính
  hello_ok · reply{turn,cues[],live,audio|null} · 0x02+ADPCM (bội số 256) · reply_end
  hazard{level,dir,kind} · cue{id} · cam{size,fps,quality} · capture{size} · end · pong · error{code}
  reply "result-*" do server chủ động đẩy — phát như mọi reply

mã đóng   4000 phiên mới thay thế → KHÔNG tự mở lại · 4401 token sai → KHÔNG thử lại
          4400/1009 lỗi firmware · 1001 im lặng 90 s · khác → backoff 0.5→1→2→4→8 s ±20%
```

Firmware khai `cue_version` = bản clip trong flash. Bằng server → server chỉ gửi mã cue, kính phát clip từ flash (không chờ mạng). Thấp hơn → server đọc cue thành tiếng.

### Token
- Server đọc `VISIONCARE_DEVICE_CLIENT_TOKEN`. Kính giữ token trong **NVS**, không biên dịch cứng, không in ra log.
- Nạp: `powershell -ExecutionPolicy Bypass -File tools\nap_token.ps1` (đọc `.env`, gửi `=<token>` qua cổng COM của board — xem bảng Cổng COM), hoặc gõ `=<token>` trong Serial Monitor. NVS sống qua mọi lần nạp firmware.
- `.env` nằm trong `.gitignore` — **đừng commit**.

### Cue clip
- `cues/` = bản sao `assets/cues/` của repo server (31 clip, `cue_version` 2). Server đổi clip → chép lại → `python tools/gen_cue_clips.py` → biên dịch lại.

### Phía server phải làm gì

Đọc bản thu: dữ liệu `0x03` ghép lại là ADPCM thô — `adpcm.ensure_wav()` dựng lại header rồi `ffmpeg`/`soundfile`.

Trả tiếng: `ffmpeg -i tts.wav -ar 16000 -ac 1 -c:a adpcm_ima_wav -block_size 256 reply.wav`, bỏ header, gửi khối data.

🔴 **Đừng dùng `audioop.lin2adpcm()` / `adpcm2lin()` của Python.** Nó là biến thể riêng của Python — không có phần đầu khối 4 byte, không tương thích fmt tag 0x0011. Dùng ffmpeg hoặc soundfile.

---

## 7. Lệnh chẩn đoán (gõ qua Serial, 115200)

| Phím | Việc |
|---|---|
| `=<token>` | nạp token vào NVS (chỉ in độ dài), rồi mở lại phiên ngay |
| `v` | trạng thái phiên WS: OFFLINE / CHO hello_ok / SAN SANG / 4000 / 4401 / chưa có token, số lần mở, mã đóng cuối |
| `p` | giả lập một lượt giữ nút 3 giây — đi đúng đường turn_start → ảnh → tiếng → turn_end |
| `b` | nghe thử tiếng báo lỗi |
| `c` | chụp thử + đo độ nét, không gửi đi đâu |
| `m` | nghe so sánh hai kiểu ghi khe I2S (đoán chế độ SD_MODE của amp) |
| `t` | phát sin sạch tăng dần biên độ, đo méo tiếng bằng chính mic |
| `k` | phát sin 440 Hz LIÊN TỤC 30 s (gõ ký tự bất kỳ để dừng) để đo bằng đồng hồ: BCLK/LRC ~1.6 V = ESP32 ra xung đúng; VIN amp ~5 V; SD > 1.4 V hoặc hở. Dùng khi `t` im lặng |
| `w` | kiểm tra đường mạng theo chặng: Wi-Fi → DNS → TCP/TLS (bỏ qua TLS nếu RAM liền < 50 KB), ép thử IPv4/IPv6, rồi in trạng thái phiên |
| `s` | quét mọi AP 2.4 GHz bắt được, đánh dấu cái trùng `WIFI_SSID` |
| `n` | đo nền nhiễu khi camera BẬT và khi camera TẮT |
| `l` | đo mức mic PDM 6 giây (thanh bar, RMS, đỉnh) — kiểm mic không cần loa hay nút |
| `r` | in bộ nhớ còn lại — RAM nội và PSRAM tách riêng, kèm khối liền lớn nhất |

Mỗi lượt bấm nút in bảng thời gian (turn_start → chụp → thu + nén + đẩy → chờ nhả → turn_end) rồi in bộ nhớ. Không có `reply` trong 15 s sau `turn_end` → kêu bíp lỗi.

---

## 8. Quy ước khi viết mã ở project này

- **Comment bằng tiếng Việt KHÔNG dấu** trong mã nguồn (`.ino`, `.h`, `.cpp`) — giữ nguyên phong cách hiện có. File `.md`/`.csv` thì có dấu bình thường.
- Comment giải thích **vì sao**, không phải **cái gì**. Dấu 🔴 đánh dấu chỗ đã sai một lần rồi và lý do không được sửa lại.
- Mỗi header mở đầu bằng một khối `===` nói rõ khối đó **lo gì và KHÔNG lo gì**. Thêm file mới thì giữ đúng khuôn đó.
- Một khối không gọi sang khối ngang hàng — mọi phối hợp đi qua `audio_service`.
