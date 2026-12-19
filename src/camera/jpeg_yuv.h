#ifndef JPEG_YUV_H
#define JPEG_YUV_H

// ============================================================================
// Nen anh YUV422 tho (YUYV) thang ra JPEG baseline — thay frame2jpg()
// ============================================================================
// Khoi nay chi bien doi so: byte YUYV vao -> byte JPEG ra. KHONG dung camera,
// KHONG cap phat, KHONG khoa, KHONG biet gi ve live hay WebSocket. Bo dem ra do
// nguoi goi lo; tran bo dem thi tra 0 chu khong ghi lo ra ngoai.
//
// Vi sao khong dung frame2jpg() cua esp32-camera (do 2026-12-16):
//   - Voi YUV422 no DOI SANG RGB roi bo nen jpge lai doi NGUOC ve YCbCr —
//     hai lan bien doi mau thua tren moi diem anh, kem lam tron hai lan.
//     Anh YUYV von da dung khong gian mau JPEG can, chi viec chuyen thang.
//   - Thu vien cua core bien dich -Os (sdkconfig CONFIG_COMPILER_OPTIMIZATION
//     _SIZE). File nay ep -O2.
//   - Thu nho 2x2 (live nav xin <= 400 ngang) lam NGAY luc doc diem anh, khong
//     phai ghi ra mot bo dem 240 KB PSRAM roi doc lai.
// Cung bang luong tu chuan IJG va cung cong thuc doi `quality` nhu jpge, nen
// cung `quality` thi co file tuong duong — chat luong giu nguyen hoac hon (bot
// hai lan doi mau).
//
// Dau ra: JFIF baseline, 4:2:0 (H2V2, nhu frame2jpg), bang Huffman chuan cua
// phu luc K — moi bo giai ma (PIL, OpenCV, trinh duyet) deu doc duoc.
//
// Reentrant: moi trang thai nam tren stack nguoi goi (~3.5 KB) — task live va
// task chup anh luot goi cung luc duoc.
// ============================================================================
#include <Arduino.h>

// Thu tu byte YUYV: Y0 U Y1 V cho moi cap diem anh (giong frame2jpg doc).
//   yuyv    : dau anh, PHAI can le 4 byte (bo dem DMA cua camera luon can)
//   w, h    : kich thuoc anh vao; w chan
//   scale   : 1 = giu nguyen, 2 = trung binh 2x2 (ra w/2 x h/2)
//   quality : 1..100 (thang IJG, lon = net)
//   meanY   : (tuy chon) do sang trung binh 0..255 cua anh RA — de tu chinh
//             phoi sang ma khong phai quet anh them lan nua
// Tra ve so byte JPEG da ghi; 0 = hong (tham so sai, khong can le, tran bo dem).
size_t jpegFromYuyv(const uint8_t *yuyv, int w, int h, int scale, int quality,
                    uint8_t *out, size_t cap, uint8_t *meanY = nullptr);

#endif  // JPEG_YUV_H
