# Sketch kiểm phần cứng

Mỗi thư mục là một sketch độc lập, nạp riêng để kiểm một phần cứng trước khi ghép vào firmware chính. Arduino không biên dịch thư mục này cùng sketch chính.

| Sketch | Board | Kiểm |
|---|---|---|
| [Test_XIAO_Pins](Test_XIAO_Pins/Test_XIAO_Pins.ino) | XIAO ESP32S3 Sense | Chân D0–D10, chập chân, xung I2S ra amp, mic on-board |
| [Test_MKE_M21](Test_MKE_M21/Test_MKE_M21.ino) | ESP32-S3 Dev Module | Module 4G SIM7680C: mạng, SMS, cuộc gọi |
| [Test_MKE_M21_PPP](Test_MKE_M21_PPP/Test_MKE_M21_PPP.ino) | ESP32-S3 Dev Module | ESP32 có IP qua PPP trên module 4G |

Hai sketch 4G là nhánh thử nghiệm, chưa nằm trong firmware chính.
