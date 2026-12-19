#ifndef CAMERA_LIVE_H
#define CAMERA_LIVE_H

// ============================================================================
// Live: chup lien tuc / chup mot anh theo lenh cua server
// ============================================================================
// Server dieu khien hoan toan (FIRMWARE_ENDPOINTS muc 6) — kinh chi lam DUNG
// lenh vua nhan:
//   `cam`     {"size":"vga","fps":5,"quality":12}  -> chup lien tuc, gui 0x04
//   `capture` {"size":"uxga"}                      -> chup MOT anh, gui 0x04
//   `end`                                          -> dung, tra camera
//
// Khoi nay chi lo CHUP va giu nhip fps. Byte di dau thi no khong biet: nguoi
// goi dua ham `send` vao (audio_service noi no voi device_session). Nho vay
// camera khong phai biet gi ve WebSocket.
//
// Hai task: "live" (core 1) chup + nen theo fps; "livetx" (core 0) gui khung
// MOI NHAT, khung chua kip gui bi khung moi hon de — chup khong bao gio doi
// mang. Task "live" cung chay ho "viec chen ngang" (liveJobStart) — anh cua
// luot hoi — de task audio duoc doc mic ngay. Nav dang chay thi bat phoi sang
// nhanh cua camera_device (khung khong nhoe khi di), dung thi tra AEC.
// ============================================================================
#include <Arduino.h>
#include "esp_camera.h"

// Gui mot anh JPEG. Chan cho toi khi gui xong hoac bo; `waitMs` la thoi gian
// toi da khung duoc nam cho duong len. Chi task livetx (va anh `capture`, khi
// livetx da dung tay) goi — moi luc mot nguoi. Tra ve false = khung bi bo (duong len
// dang ban) — live chup khung moi o nhip sau, khong thu lai.
typedef bool (*LiveSendFn)(const uint8_t *jpg, size_t len, unsigned long waitMs);

enum LiveKind : uint8_t { LIVE_NONE, LIVE_OCR, LIVE_NAV };

// Dung task. Goi mot lan, sau cameraStart().
bool liveBegin(LiveSendFn send);

// Lenh `cam`. `kind` chi de log va de liveOnPress() biet co nen dung khong.
void liveCam(LiveKind kind, framesize_t fs, int fps, int quality);

// Lenh `capture`: chup mot anh o `fs` roi quay lai nhu cu.
void liveCapture(framesize_t fs);

// Lenh `end`, hoac socket rot: dung gui, tra camera ve HD.
// restoreCamera = false: khong doi che do camera (de khoi chan nguoi goi).
void liveStop(bool restoreCamera = true);

// Chay mot viec tren task live (truoc moi khung live). Moi luc mot viec; goi
// khi viec truoc da xong. Khong co task thi chay ngay tren task goi.
typedef bool (*LiveJobFn)();
enum LiveJobState : uint8_t { LIVE_JOB_IDLE, LIVE_JOB_BUSY, LIVE_JOB_OK, LIVE_JOB_FAIL };
void         liveJobStart(LiveJobFn job);
LiveJobState liveJobState();

// Nguoi dung vua bam nut. OCR live bi luot moi huy (dung gui 0x04 ngay);
// nav live thi SONG qua luot moi — canh bao vat can van phai den.
void liveOnPress();

// Tam dung / chay lai ma KHONG quen lenh `cam` dang co. Dung trong cuoc goi
// (muc 16.2): server tam dung nav va tu bat lai khi cup, khong gui lai `cam`
// — dung han bang liveStop() la mat canh bao vat can sau cuoc goi.
void livePause(bool paused);

LiveKind liveKind();

// In che do live + so khung da gui. Chi phuc vu lenh chan doan.
void livePrintStatus();

#endif  // CAMERA_LIVE_H
