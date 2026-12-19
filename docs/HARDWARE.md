# Phần cứng

## Linh kiện

| # | Linh kiện | Vai trò | Ghi chú |
|---|---|---|---|
| 1 | Seeed XIAO ESP32S3 Sense (ESP32-S3R8, 8 MB flash, 8 MB PSRAM OPI) | MCU, Wi-Fi, camera, mic | Cấp 5 V qua USB-C |
| 2 | MAX98357A (amp I2S class-D) | Khuếch đại cho loa | VIN nên 5 V; SD/MODE để hở = trộn (L+R)/2 |
| 3 | Loa mini 3 W 8 Ω | Ngõ ra tiếng | Ngõ ra BTL: không nối đầu loa nào xuống GND |
| 4 | Mic PDM MSM261D3526H1CPM | Thu giọng nói | Có sẵn trên board mở rộng Sense |
| 5 | Camera OV2640 | Ảnh | Đầu nối B2B trên board |
| 6 | Module nút MKE-M02 | Giữ để nói | Kéo lên trong chip, tích cực mức thấp |

## Nối dây

Nhãn XIAO → GPIO: D0=1 · D1=2 · D2=3 · D3=4 · D4=5 · D5=6 · D6=43 · D7=44 · D8=7 · D9=8 · D10=9.

| Chức năng | GPIO (nhãn) |
|---|---|
| Amp BCLK / LRC / DIN (I2S1) | 4 (D3) / 5 (D4) / 6 (D5) |
| Nút nhấn | 1 (D0). Nút BOOT (GPIO0) dùng thay được khi thử |
| Mic PDM CLK / DATA (I2S0) | 42 / 41 — nối sẵn |
| Camera XCLK / SIOD / SIOC / PCLK / VSYNC / HREF | 10 / 40 / 39 / 13 / 38 / 47 — nối sẵn |
| Camera D0–D7 | 15, 17, 18, 16, 14, 12, 11, 48 — nối sẵn |
| Đèn chiếu sáng (`FLASH_LED_PIN`) | chưa lắp (`-1`) |

Còn trống: D1, D6, D7, D8–D10 (ba chân cuối chung với thẻ SD). Tránh D2 (chân strap).

Mic PDM chỉ chạy trên I2S0 của ESP32-S3 nên loa đặt ở I2S1; hai cổng độc lập xung nhịp.

Mọi chân khai ở [app_config.h](../app_config.h) và [camera_pins.h](../camera_pins.h).

## Camera có chân dữ liệu hỏng

Board đang dùng có đường Y4 (GPIO18) bị hở. Ở chế độ JPEG mất một bit là hỏng cả file, nên firmware chạy `CAM_SOFT_JPEG=1`: cảm biến xuất YUV422 thô và ESP32 tự nén. Ảnh chỉ lệch tối đa 4/255 mỗi byte.

**Nếu module camera của bạn lành**, đặt `CAM_SOFT_JPEG` thành `0` trong [app_config.h](../app_config.h) để cảm biến tự nén.

Kiểm chân bằng sketch [Test_XIAO_Pins](../test/Test_XIAO_Pins/Test_XIAO_Pins.ino).
