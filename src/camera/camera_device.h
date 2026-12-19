#ifndef CAMERA_DEVICE_H
#define CAMERA_DEVICE_H

// ============================================================================
// Vong doi phan cung camera
// ============================================================================
// Chi lo mot viec: dung camera_config_t, bat camera len, tat di, bat lai.
// Profile cam bien nam o camera_tuning.*, chup anh nam o camera_capture.*.
// ============================================================================
#include <Arduino.h>
#include "esp_camera.h"

// Bat camera va dua no vao trang thai san sang: dung config, esp_camera_init(),
// nap profile cam bien, bo vai khung dau cho AEC/AWB hoi tu, in thong tin.
// Tra ve false neu khong khoi tao duoc — luc do khong nen dung web server len.
bool cameraStart();

// Khoi tao lai sau esp_camera_deinit(). Phep thu chan doan nhieu can tat camera
// roi bat lai; nho co ham nay ma cau hinh khong phai chep ra lam hai ban.
bool cameraReinit();

// esp_camera_init() thanh cong hay chua. loop() dua vao co nay de khong dung
// web server len khi khong co camera.
bool cameraIsReady();

// Do phan giai va muc nen DANG dung. Day la NGUON DUY NHAT cua hai con so do:
// camera_config_t, profile cam bien va cac dong log deu doc tu day, nen khong
// con canh config mot dang, sensor mot neo.
framesize_t cameraFrameSize();
int         cameraJpegQuality();

// Ten hien thi cua do phan giai, chi dung cho log.
const char *cameraFrameSizeName(framesize_t size);

// ============================================================================
// Doi che do chup luc dang chay — cho live (OCR / chi duong) cua server
// ============================================================================
// Server ra lenh `cam` (vga 5 fps, qvga 8 fps...) va `capture` (uxga), trong
// khi anh cua mot luot hoi van can HD. Mot camera, hai nguoi dung, nen:
//   - ai chup cung phai cameraLock() truoc, cameraUnlock() sau;
//   - ai can do phan giai nao thi tu cameraSetMode() ngay sau khi khoa.
// Doi giua chung khong lam hong ai: nguoi kia khoa lai se tu dat lai che do.

// Khoa de quy: cung mot task khoa long nhau duoc.
void cameraLock();
void cameraUnlock();

// Dat do phan giai + muc nen. Lon hon co da cap phat luc init thi bi kep lai
// (frame buffer khong chua noi) va in mot dong. Tra ve do phan giai THAT da dat.
framesize_t cameraSetMode(framesize_t fs, int quality);

// Cho phoi sang (AEC) hoi tu sau lan doi do phan giai gan nhat: bo khung cho
// toi khi du CAM_SETTLE_MS. Goi khi DANG giu khoa, truoc khi chup anh tinh.
// Khong doi gi gan day thi tra ve ngay.
void cameraSettle();

// Lay mot khung DA LA JPEG. Tra bang cameraRelease(), KHONG phai
// esp_camera_fb_return(). CAM_SOFT_JPEG = 0 thi chi la esp_camera_fb_get().
// CAM_SOFT_JPEG = 1 thi nen anh tho bang jpeg_yuv (co <= 400 ngang thi thu nho
// 2x2), khung tra ve nam o PSRAM. Goi khi dang giu khoa.
// Khung chi de BO (cho AEC, bo khung sai co) thi cu esp_camera_fb_get() — khoi nen.
camera_fb_t *cameraGrab();
void         cameraRelease(camera_fb_t *fb);

// Khung live: chup o co `want`, nen vao bo dem `out` CUA NGUOI GOI (khong cap
// phat moi khung). Khoa camera CHI luc lay khung tho; nen o ngoai khoa, nen
// anh luot hoi khong phai doi. KHONG dung che do cua cameraSetMode() (CAM_SOFT
// _JPEG) — task live va anh luot khong dam len nhau. Tu khoa, dung goi khi
// dang giu khoa. Tra so byte JPEG; 0 = hong (khong co khung / tran `cap`).
struct CamLiveStat {
  unsigned long tCap;     // millis() luc lay duoc khung tho — tinh tuoi khung
  uint16_t      waitMs;   // cho khung tu driver
  uint16_t      encMs;    // nen (0 neu cam bien tu nen)
  uint8_t       meanY;    // do sang trung binh (chi CAM_SOFT_JPEG)
};
size_t cameraGrabLive(framesize_t want, int quality, uint8_t *out, size_t cap, CamLiveStat *st);

// Phoi sang nhanh cho nav (CAM_SOFT_JPEG): kinh tu chinh phoi sang theo do
// sang cua chinh khung live, KHONG cho thoi gian phoi vuot tran — thieu sang
// thi tang gain. Doi nhieu hat lay khung khong nhoe khi dang di. false = tra
// AEC/AGC cho cam bien. Chi task live goi.
void cameraFastShutter(bool on);
bool cameraFastShutterOn();
// In trang thai phoi sang tu chinh (lenh 'v').
void cameraPrintExposure();
// Chan doan (lenh 'x'): ha so chia xung cam bien o che do anh tho tung nac
// 8 -> 7 -> 6 -> 5 roi lai 8, in gia tri moi. Do fps bang 'v' sau moi lan doi.
void cameraRawClockStep();

// Quay ve che do cua anh luot hoi (cameraFrameSize / cameraJpegQuality).
void cameraUseDefault();

// Doc rong x cao THAT tu marker SOF cua mot file JPEG. false neu khong doc
// duoc. Khac fb->width: cai do la kich thuoc DA CAU HINH, khong phai du lieu.
bool jpegSize(const uint8_t *p, size_t len, uint16_t *w, uint16_t *h);

// "qvga", "vga", "svga", "hd", "sxga", "uxga"... -> framesize_t.
// Khong nhan ra thi tra `fallback`.
framesize_t cameraParseSize(const char *name, framesize_t fallback);

// Nang luc khai voi server trong `hello.camera` (spec 17/12 muc 1): ten cam
// bien theo PID, va co LON NHAT chup duoc khong phai init lai camera — dung
// ten cua cameraParseSize ("svga", "uxga"...). CAM_SOFT_JPEG chi cap frame
// buffer toi SVGA nen khai "svga": server khong xin `capture uxga` roi cho 12 s.
const char *cameraSensorName();
const char *cameraMaxSizeName();

#endif  // CAMERA_DEVICE_H
