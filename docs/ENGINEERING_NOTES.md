# Ghi chép kỹ thuật

Những ràng buộc đã trả giá mới biết, theo dạng triệu chứng → nguyên nhân → cách xử. Đọc trước khi sửa phần liên quan. Số đo lấy trên phần cứng thật.

## Mạng và TLS

### Đẩy dữ liệu khựng vài giây rồi socket chết
- **Triệu chứng:** ảnh 24 KB lúc đi 381 ms, lúc 13,4 s; phiên rớt sau 6–13 s.
- **Nguyên nhân 1:** core 3.3.x chép `setConnectionTimeout()` thành hạn ghi của TLS. Hạ hạn kết nối xuống 6 s là hạ luôn hạn ghi.
- **Nguyên nhân 2:** sdkconfig dựng sẵn để bộ đệm gửi TCP 5744 B (4 gói). Mất một gói thì hiếm khi đủ ACK trùng để gửi lại nhanh, phải chờ RTO 3 → 6 → 12 s.
- **Xử:** trả hạn ghi về 20 s sau khi kết nối; nới `snd_buf` của đúng socket đó lên 16 KB ([ws_client.cpp](../src/net/ws_client.cpp)). Sau sửa ảnh đi 88–487 ms.
- **Khi nâng core:** kiểm lại tên trường `snd_buf` và hai giá trị sdkconfig.

### Phiên TLS cần ~45 KB RAM liền
Sau khi web server và audio cấp phát, khối liền lớn nhất chỉ còn 31–35 KB. Vì vậy: mở phiên ngay sau Wi-Fi, giữ một socket suốt đời máy, và tự khởi động lại chỉ khi vừa hỏng nhiều lần vừa thiếu RAM liền.

### "TLS hỏng sau 16–22 s" không phải hết RAM
Hết RAM thì `connect()` lỗi ngay. Chậm rồi mới lỗi là kẹt mạng hoặc server. Đo song song từ máy tính trên cùng mạng trước khi sửa firmware.

### Bắt tay TCP xong chưa chứng minh được đường dùng được
Trên một mạng 4G, TCP 443 thành công sau 1,3 s nhưng TLS trên đúng socket đó chết sau 124 s. Phép thử dùng để quyết định đường đi phải bắt tay TLS trọn vẹn, và phải đặt `setHandshakeTimeout()` (đơn vị giây).

### Bật IPv6 là mất quyền chọn đường
`hostByName()` của core hỏi AAAA trước khi giao diện có IPv6 toàn cục và không thử IPv4 nữa; tắt cờ không thu hồi địa chỉ đã cấp. Trên mạng quảng bá IPv6 nhưng không định tuyến, mọi kết nối chết. Firmware không bật IPv6.

### Nhiều AP trùng tên
Mặc định core bám AP đầu tiên tìm thấy (đo được −84 dBm trong khi có AP −66 dBm). Đặt quét mọi kênh và chọn theo độ mạnh sóng.

## Âm thanh

### Bật I2S TX mà không ghi gì thì loa rè
Đệm DMA sâu 240 ms và rỗng lúc mới bật. Phải **mồi đầy** bằng im lặng rồi mới duy trì; chỉ ghi bù đúng tốc độ tiêu thụ thì đệm mãi ở mức cạn.

### `pgm_read_word()` phá PCM
Nó trả `uint16_t`, mẫu âm bị lật thành số dương lớn. Trên ESP32 đọc mảng flash như RAM thường.

### Tách lỗi phần cứng khỏi lỗi dữ liệu
Phát sin 1 kHz sinh thẳng ra `int16_t`. Nghe to và trong thì amp, loa, nguồn đều tốt.

### "Đã nhả nút" phải là mức cao liên tục
Tiếp xúc lỏng làm tín hiệu đứt thoáng qua: bản thu 35–150 ms dù người dùng giữ hơn 1 s. Chỉ dừng thu khi mức cao kéo dài 100 ms.

### Bản thu lặng không được khuếch đại
Mic PDM lúc lặng có xung nhọn; nhân ×64 thì bộ nhận dạng giọng nói bịa ra chữ. Giữ hệ số 1 tới khi gặp đoạn đủ năng lượng.

### Mở mic trước, chụp song song
Chụp xong mới đọc mic thì mất 220–480 ms đầu câu vì DMA chỉ giữ ~90 ms.

### Định dạng ADPCM
IMA/DVI (WAV fmt `0x0011`), khối 256 byte. `audioop` của Python là biến thể khác, không tương thích.

## Camera

### Đọc được mã cảm biến nhưng không ra khung nào
Một đường dữ liệu bị hở. Đếm cạnh trên từng chân mới thấy. Xử bằng ảnh thô và [bộ nén riêng](../src/camera/jpeg_yuv.cpp):
- `frame2jpg()` đổi YUV → RGB rồi nén lại về YCbCr, và thư viện build `-Os`.
- Bản mới nhận YUYV thẳng, thu nhỏ 2×2 lúc đọc, cùng bảng lượng tử IJG: PSNR lệch ≤ 0,05 dB so với libjpeg.

### Trần fps với ảnh thô là cảm biến
Driver chia xung cảm biến cho 8 ở chế độ thô (~5,7 khung/s ở SVGA). Chia 4 mất khung, chia 5 không ổn định khi khởi động. Giữ chia 8.

### Chụp và gửi phải song song
Một task làm tuần tự thì fps = 1/(chụp + nén + ghi TLS). Tách thành hai task; khung chưa kịp gửi bị khung mới đè.

### Nhoè khi đi bộ
AEC của OV2640 kéo dài phơi sáng trước rồi mới tăng gain, nên hạ trần gain không có tác dụng. Khi `nav` chạy, kính tắt AEC và tự điều khiển với trần thời gian phơi.

### Đổi độ phân giải xong phải chờ AEC
Chụp ngay thì ảnh rất tối. Chờ ~300 ms trước ảnh tĩnh.

### Ảnh mờ trong phòng tối
Thiếu ánh sáng là giới hạn vật lý; chỉnh phần mềm chỉ đổi nhoè lấy nhiễu. Cần đèn.

## Đồng thời

- **`pqFlush()` chỉ task audio được gọi.** Task mạng xoá giữa lúc đang đọc sẽ làm đoạn cũ phát lại.
- **Chặn câu trả lời của lượt cũ.** Server huỷ lượt khi nhận `turn_start`, nhưng dữ liệu đã gửi vẫn tới sau đó.
- **Cờ "đang chờ trả lời" bật trước khi gửi `turn_end`.** Server có thể đáp trong 200 ms.
- **Không có vòng lặp vô hạn trong task audio.** Nút mất tác dụng, nhìn như máy hỏng.
- **Bấm nút không được tắt cảnh báo vật cản.** Chỉ live OCR bị lượt mới huỷ.

## Arduino và công cụ

- **Mọi file trong `src/` là `.cpp`.** Arduino tự sinh prototype chèn trước `#include` trong file `.ino`, gây lỗi `redeclared as different kind of entity`.
- **`Serial` không được chờ người đọc.** Cắm USB mà không mở monitor thì mỗi lần in treo tới 2 s ngay trên task đọc nút. Đặt `Serial.setTxTimeoutMs(0)`. Mở monitor lên là hết triệu chứng, nên lỗi này rất khó thấy.
