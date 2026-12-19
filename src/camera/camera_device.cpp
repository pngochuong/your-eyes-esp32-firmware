#include "camera_device.h"

#include "camera_tuning.h"
#include "../../app_config.h"
#include "../../board_config.h"
#include "jpeg_yuv.h"

// Day la NGUON DUY NHAT cua do phan giai va muc nen. camera_config_t,
// cameraApplySettings() va cac dong log deu doc tu hai bien nay, nen
// khong con canh config mot dang, sensor mot neo.
//
// Hai bien la runtime chu khong phai constexpr vi nhanh khong co PSRAM
// ben duoi se ha chung xuong truoc khi esp_camera_init() chay.
// 🔴 720p chu khong con UXGA. Ly do la DUONG TRUYEN, khong phai cam bien.
// Do that tren hotspot 4G: duong day len chi 5.9-9 KB/s. Buc UXGA 1600x1200
// o muc nen 10 ra 127 KB — mot minh no mat 14 giay de len toi server. HD
// 1280x720 chi con 0.92 megapixel so voi 1.92, ra khoang 55-65 KB, tuc mot
// nua thoi gian; phan con lai da duoc giau vao luc nguoi dung dang noi (xem
// apiPushImage trong audio_service).
//
// Van du de doc chu: 1280 diem ngang tren khung hinh la 1280 diem, khong doi
// theo do phan giai doc. Chu bi mat la chu von da qua nho o UXGA roi.
//
// OV2640 khong len duoc 1080p — UXGA 1600x1200 la tran cua no, va FRAMESIZE
// _FHD 1920x1080 nam ngoai kha nang cam bien nay.
//
// Doi mot dong duoi day la doi ca canh nang. Byte do THAT o muc nen 10, va
// thoi gian tinh tren hai duong da do:
//
//   framesize      byte anh    @ 9 KB/s (hotspot 4G)   @ FTTH
//   UXGA 1600x1200  ~127 000        14.1 s             ~0.3 s
//   HD   1280x720    ~67 000         7.4 s             ~0.2 s
//   SVGA  800x600    ~30 000         3.3 s             ~0.1 s   <- dang dung
//   VGA   640x480    ~15 000         1.7 s             ~0.1 s
//
// Tren duong nhanh thi con so nao cung khong dang ke — cu de HD cho OCR de
// doc. Chi ha xuong SVGA/VGA khi buoc phai chay tren duong vai KB/s, va biet
// ro la doi lai chu nho se khong doc duoc nua.
//
// 2026-10-21: ha anh luot xuong SVGA de tang toc. Server thu moi anh luot ve
// canh dai 896 cho Gemma (tru doc chu/doc tien), HD chi con 896x504 = 452 nghin
// diem; SVGA 800x600 = 480 nghin diem va la ca khung 4:3. Chu nho thi live OCR
// cua server tu xin `capture uxga` (camAllocSize van UXGA).
static framesize_t camFrameSize  = FRAMESIZE_SVGA;  // 800 x 600
static int         camJpegQuality = 12;

// Co frame buffer cap phat luc init. Lon hon camFrameSize de lenh `capture`
// cua live OCR lay duoc UXGA ma khong phai init lai camera.
//
// 🔴 esp32-camera tinh co frame buffer JPEG tu frame_size LUC INIT
// (rong x cao / 5). set_framesize() len lon hon sau do thi khung bi cat cut
// — anh hong nua duoi, khong bao loi. Nen init o co lon nhat se dung roi ha
// xuong ngay (cameraApplySettings dat camFrameSize) — dung cach vi du
// CameraWebServer cua Espressif lam. Ton them PSRAM (2 x 384 KB thay vi
// 2 x 184 KB), PSRAM con du; RAM noi khong doi vi DMA cua camera co tran rieng.
//
// CAM_SOFT_JPEG: frame buffer chua anh THO rong x cao x 2 — UXGA la 3.8 MB moi
// khung, hai khung an gan het PSRAM. Kep ve SVGA (2 x 960 KB).
#if CAM_SOFT_JPEG
static framesize_t camAllocSize = FRAMESIZE_SVGA;
#else
static framesize_t camAllocSize = FRAMESIZE_UXGA;
#endif

// Che do dang nap vao cam bien, de cameraSetMode() bo qua khi khong doi.
static framesize_t camCurSize    = FRAMESIZE_SVGA;
static int         camCurQuality = 12;

static SemaphoreHandle_t camMutex = nullptr;

#if CAM_SOFT_JPEG
static void cameraRawClockDefault(sensor_t *s);   // dinh nghia o muc xung anh tho
static void rawClockBackoff();
#endif

// esp_camera_init() thanh cong hay chua.
static bool cameraReady = false;

framesize_t cameraFrameSize()   { return camFrameSize; }
int         cameraJpegQuality() { return camJpegQuality; }
bool        cameraIsReady()     { return cameraReady; }

// Ten hien thi cua do phan giai, chi dung cho log.
const char *cameraFrameSizeName(framesize_t size) {
  switch (size) {
    case FRAMESIZE_UXGA: return "UXGA 1600 x 1200";
    case FRAMESIZE_SXGA: return "SXGA 1280 x 1024";
    case FRAMESIZE_HD:   return "HD 1280 x 720";
    case FRAMESIZE_XGA:  return "XGA 1024 x 768";
    case FRAMESIZE_SVGA: return "SVGA 800 x 600";
    case FRAMESIZE_VGA:  return "VGA 640 x 480";
    case FRAMESIZE_HVGA: return "HVGA 480 x 320";
    case FRAMESIZE_CIF:  return "CIF 400 x 296";
    case FRAMESIZE_QVGA: return "QVGA 320 x 240";
    default:             return "khac";
  }
}

// =====================================================
// Dung camera_config_t
// =====================================================
// Tach rieng khoi cameraStart() de con dung lai duoc sau esp_camera_deinit().
// Phep thu chan doan nhieu can tat camera roi bat lai; khong co ham nay thi
// toan bo cau hinh phai chep ra lam hai ban, va hai ban do chac chan se lech
// nhau sau vai lan sua.
static void buildCameraConfig(camera_config_t &config) {
  config = camera_config_t{};   // xoa sach, tranh field moi chua gia tri rac

  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;

  // Bus du lieu camera
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;

  // Clock va dong bo
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;

  // SCCB/I2C dieu khien camera
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;

  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;

  // Clock camera
  config.xclk_freq_hz = CAM_XCLK_HZ;

  // JPEG de stream va gui server. CAM_SOFT_JPEG: anh tho, cameraGrab() tu nen.
#if CAM_SOFT_JPEG
  config.pixel_format = PIXFORMAT_YUV422;
#else
  config.pixel_format = PIXFORMAT_JPEG;
#endif

  // ---------------------------------------------------
  // Kiem tra PSRAM TRUOC khi nap frame_size
  // ---------------------------------------------------
  // Quyet dinh do phan giai o day, roi moi do vao config. Nho vay
  // cameraApplySettings() doc lai dung gia tri nay.
  if (!psramFound()) {
    camFrameSize  = FRAMESIZE_SVGA;
    camJpegQuality = 12;
    camAllocSize  = FRAMESIZE_SVGA;

    config.fb_location = CAMERA_FB_IN_DRAM;
    config.fb_count = 1;
    config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  } else {
    // Mac dinh dung PSRAM.
    config.fb_location = CAMERA_FB_IN_PSRAM;

    // Dung hai buffer de luon co frame moi.
    config.fb_count = 2;

    // Bo frame cu, lay frame gan thoi diem bam nut nhat.
    config.grab_mode = CAMERA_GRAB_LATEST;
  }

  // Cap phat theo co LON nhat se dung; cameraApplySettings() ha ve
  // camFrameSize ngay sau init. Xem ghi chu o camAllocSize.
  config.frame_size = camAllocSize;

  // Gia tri nho hon = JPEG tot hon. Giu khop voi set_quality().
  config.jpeg_quality = camJpegQuality;
}

// =====================================================
// In thong tin camera
// =====================================================
static void printCameraInfo(sensor_t *sensor) {
  // Mot dong du de biet cam bien nao, XCLK bao nhieu, anh co PSRAM khong.
  // Bo nho con lai co lenh 'r' (perf_probe) nen khong in lai o day.
  Serial.printf("Camera: PID 0x%04X, XCLK %d Hz, %s, q%d\n",
                sensor ? sensor->id.PID : 0, sensor ? sensor->xclk_freq_hz : 0,
                cameraFrameSizeName(camFrameSize), camJpegQuality);
}

// =====================================================
// Bat camera len
// =====================================================
bool cameraStart() {
  if (!psramFound()) Serial.println("CANH BAO: Khong phat hien PSRAM - ha xuong SVGA");

  camera_config_t config;
  buildCameraConfig(config);

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif

  // ---------------------------------------------------
  // Khoi tao camera
  // ---------------------------------------------------
  esp_err_t cameraError = esp_camera_init(&config);

  if (cameraError != ESP_OK) {
    Serial.printf(
      "Camera init failed with error 0x%X\n",
      cameraError
    );

    Serial.println("Kiem tra:");
    Serial.println("- Camera model trong board_config.h");
    Serial.println("- Cap camera FPC");
    Serial.println("- PSRAM OPI trong Tools");
    Serial.println("- Nguon USB");

    return false;
  }

  cameraReady = true;
  if (!camMutex) camMutex = xSemaphoreCreateRecursiveMutex();
  camCurSize    = camFrameSize;
  camCurQuality = camJpegQuality;

  // ---------------------------------------------------
  // Lay cam bien va ap dung profile
  // ---------------------------------------------------
  sensor_t *sensor = esp_camera_sensor_get();

  if (sensor == nullptr) {
    Serial.println("Khong lay duoc sensor camera");
    cameraReady = false;
    return false;
  }

  cameraApplySettings(sensor);

  // AEC/AGC/AWB cua OV2640 can khoang 10-15 frame moi hoi tu.
#if CAM_SOFT_JPEG
  cameraRawClockDefault(sensor);
#endif
  cameraWarmUp(10);

  printCameraInfo(sensor);
  return true;
}

// Khoi tao lai camera sau esp_camera_deinit().
bool cameraReinit() {
  camera_config_t config;
  buildCameraConfig(config);

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init lai that bai: 0x%X\n", err);
    return false;
  }

  cameraApplySettings(esp_camera_sensor_get());
#if CAM_SOFT_JPEG
  cameraRawClockDefault(esp_camera_sensor_get());
#endif
  camCurSize    = camFrameSize;
  camCurQuality = camJpegQuality;
  return true;
}

// =====================================================
// Doi che do luc dang chay
// =====================================================
void cameraLock() {
  if (camMutex) xSemaphoreTakeRecursive(camMutex, portMAX_DELAY);
}

void cameraUnlock() {
  if (camMutex) xSemaphoreGiveRecursive(camMutex);
}

bool jpegSize(const uint8_t *p, size_t len, uint16_t *w, uint16_t *h) {
  if (!p || len < 4 || p[0] != 0xFF || p[1] != 0xD8) return false;
  size_t i = 2;
  // Di qua tung segment toi SOF0..SOF3 (0xC0-0xC3). OV2640 dat SOF ngay sau
  // vai segment dau, nen chi phai nhay vai lan — khong quet tron khung.
  while (i + 9 < len) {
    if (p[i] != 0xFF) return false;
    uint8_t m = p[i + 1];
    if (m == 0xFF) { i++; continue; }
    uint16_t seg = ((uint16_t)p[i + 2] << 8) | p[i + 3];
    if (m >= 0xC0 && m <= 0xC3) {
      *h = ((uint16_t)p[i + 5] << 8) | p[i + 6];
      *w = ((uint16_t)p[i + 7] << 8) | p[i + 8];
      return true;
    }
    if (m == 0xDA) return false;      // toi du lieu anh ma chua thay SOF
    i += 2 + seg;
  }
  return false;
}

static uint32_t pixels(framesize_t fs) {
  return (uint32_t)resolution[fs].width * resolution[fs].height;
}

// 🔴 Doi do phan giai xong thi AEC cua cam bien con chua hoi tu: anh luot bam
// luc dang di duong chi sang 7-71/255 (tat di duong la 90-119), server bao
// "Qua toi". Bo du khung sai co (ben duoi) la chua du. Chi anh TINH can cho;
// khung live khong goi ham nay de khoi mat fps.
static const unsigned long CAM_SETTLE_MS = 300;
static unsigned long       camSizeAt     = 0;

void cameraSettle() {
  while (camSizeAt && millis() - camSizeAt < CAM_SETTLE_MS) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
    else    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

framesize_t cameraSetMode(framesize_t fs, int quality) {
  if (pixels(fs) > pixels(camAllocSize)) {
    Serial.printf("Camera: %s lon hon co da cap phat — kep ve %s\n",
                  cameraFrameSizeName(fs), cameraFrameSizeName(camAllocSize));
    fs = camAllocSize;
  }
  if (quality < 4)  quality = 4;
  if (quality > 63) quality = 63;
  if (fs == camCurSize && quality == camCurQuality) return fs;

#if CAM_SOFT_JPEG
  // 🔴 KHONG doi co cam bien o che do anh tho: cam_hal chot co khung tu luc
  // init, set_framesize() nho hon thi moi khung bi driver bo im lang ("FB-SIZE")
  // — do 2026-12-16, live QVGA gui 0 khung. Cam bien dung yen o SVGA; chi ghi
  // co XIN, cameraGrab() tu thu nho. Khong doi phoi sang nen khong can settle.
  if (fs != camCurSize) Serial.printf("Camera: xin %s\n", cameraFrameSizeName(fs));
  camCurSize    = fs;
  camCurQuality = quality;
  return fs;
#endif

  sensor_t *s = esp_camera_sensor_get();
  if (!s) return camCurSize;
  bool sizeChanged = (fs != camCurSize);
  if (sizeChanged) {
    s->set_framesize(s, fs);
    camSizeAt = millis();
  }
  if (quality != camCurQuality)   s->set_quality(s, quality);
  camCurSize    = fs;
  camCurQuality = quality;

  // 🔴 Doi do phan giai xong thi BO khung cho toi khi JPEG THAT SU mang kich
  // thuoc moi. Do that tren board (2026-10-20):
  //   - live qvga xen voi anh HD: loat 3 khung chenh nhau 225-3012% (khung cut
  //     6 KB lan khung phinh 180 KB), burstBest() chon dung cai phinh;
  //   - bo co dinh 2 khung van chua du: anh luot ngay sau OCR (VGA) van 19 KB
  //     "1280x720" trong khi anh HD that cua cung canh la 40-50 KB.
  // fb->width KHONG dung duoc de kiem: driver bao kich thuoc DA CAU HINH, khong
  // phai kich thuoc cua du lieu trong khung. Kich thuoc that nam trong marker
  // SOF cua chinh file JPEG — doc no thi het doan.
  if (sizeChanged) {
    const uint16_t wantW = resolution[fs].width;
    unsigned long t = millis();
    int dropped = 0;
    for (int k = 0; k < 12; k++) {
      camera_fb_t *fb = esp_camera_fb_get();
      if (!fb) continue;
      uint16_t w = 0, h = 0;
      bool ok = jpegSize(fb->buf, fb->len, &w, &h) && w == wantW;
      esp_camera_fb_return(fb);
      if (ok) break;
      dropped++;
    }
    Serial.printf("Camera: doi sang %s, bo %d khung cu trong %lu ms\n",
                  cameraFrameSizeName(fs), dropped, millis() - t);
  }
  return fs;
}

// Muc nen cua cam bien (4..63, nho = net) -> thang IJG cua jpeg_yuv (1..100,
// lon = net). Doi chieu bang mat tren kinh 2026-12-16: q12 -> 64 doc chu duoc.
static int softQuality(int q) {
  int v = 100 - 3 * q;
  return v < 10 ? 10 : v > 95 ? 95 : v;
}

#if CAM_SOFT_JPEG
// ---------------------------------------------------------------------------
// Phoi sang tu chinh cho nav
// ---------------------------------------------------------------------------
// 🔴 AEC cua OV2640 keo dai thoi gian phoi TRUOC, het tran khung moi tang gain
// — nen ha gainceiling khong rut ngan duoc phoi sang (docs/ENGINEERING_NOTES.md: thu 16X khong
// duoc gi). Muon khung khong nhoe khi nguoi dung dang di thi phai tu cam tran
// thoi gian phoi. Do sang lay tu chinh khung live vua nen (jpeg_yuv tra meanY,
// khong ton them lan quet nao).
//
// Don vi phoi sang la DONG quet (set_aec_value 0..1200). Do 2026-12-16: anh
// tho SVGA chia xung 8 (RAW_CLKDIV) ra ~175 ms/khung, tuc ~0.27 ms/dong
// (~650 dong/khung). Gain theo bang cua driver: chi so
// 0..30 ung voi 1, 2, 2.5, 4, 5, 6, ... 31 lan.
//
// 🔴 Phoi sang DAI HON mot khung thi cam bien keo dai khung -> mat fps (do:
// phong toi, 640 dong -> khung tho tu 175 ms len ~250 ms). Nen tran luc toi
// phai DUOI so dong cua mot khung: thieu sang thi chiu anh toi, khong chiu mat
// fps — nav can thay vat som hon can anh dep.
//
// 🔴 Day la vong kin: con so trong bang lech mot chut cung tu bu o lan sau. Do
// bang lenh 'v' (dong "Phoi sang") roi moi chinh cac hang so duoi day.
static const int   AE_TARGET_Y   = 100;   // do sang muc tieu 0..255
static const int   AE_EXP_CAP    = 100;   // ~27 ms: tran khi con tang gain duoc
static const int   AE_EXP_DARK   = 480;   // gain da kich tran ma van toi: noi toi ~130 ms, < 1 khung
static const int   AE_GAIN_MAX   = 15;    // chi so 15 = 16x — qua nua thi hat nuot vat
static const unsigned long AE_EVERY_MS = 150;  // cam bien ap gia tri moi sau 1-2 khung

static bool          s_fast     = false;
static float         s_aeTotal  = 0;      // phoi sang x he so gain
static int           s_aeExp    = 0, s_aeGain = 0;
static uint8_t       s_aeMean   = 0;
static unsigned long s_aeLastAt = 0;

static float gainFactor(int idx) {
  if (idx <= 0) return 1.0f;
  if (idx == 1) return 2.0f;
  if (idx == 2) return 2.5f;
  return (float)(idx + 1);
}

// Doc phoi sang + gain cam bien dang dung de bat dau tu do, khoi mat vai khung
// sang choi/toi den. get_reg cua OV2640: bit 8 cua `reg` chon bank SENSOR.
// So vo ly thi tra 0 — vong kin tu do tu diem doan.
static float readHwTotal(sensor_t *s) {
  if (!s || !s->get_reg) return 0;
  int r04 = s->get_reg(s, 0x104, 0xFF), r10 = s->get_reg(s, 0x110, 0xFF);
  int r45 = s->get_reg(s, 0x145, 0xFF), g = s->get_reg(s, 0x100, 0xFF);
  if (r04 < 0 || r10 < 0 || r45 < 0 || g < 0) return 0;
  int exp = ((r45 & 0x3F) << 10) | (r10 << 2) | (r04 & 0x03);
  float gf = (float)(((g >> 7) & 1) + 1) * (((g >> 6) & 1) + 1) * (((g >> 5) & 1) + 1) *
             (((g >> 4) & 1) + 1) * (1.0f + (g & 0x0F) / 16.0f);
  if (exp < 1 || exp > 1300) return 0;
  return (float)exp * gf;
}

static void aeApply(sensor_t *s) {
  float maxTotal = (float)AE_EXP_DARK * gainFactor(AE_GAIN_MAX);
  if (s_aeTotal < 1.0f)     s_aeTotal = 1.0f;
  if (s_aeTotal > maxTotal) s_aeTotal = maxTotal;
  // Gain nho nhat du de phoi sang khong vuot tran; het gain moi noi tran.
  int g = 0;
  while (g < AE_GAIN_MAX && s_aeTotal / gainFactor(g) > AE_EXP_CAP) g++;
  int exp = (int)(s_aeTotal / gainFactor(g) + 0.5f);
  if (exp < 1) exp = 1;
  if (exp > AE_EXP_DARK) exp = AE_EXP_DARK;
  if (exp != s_aeExp)  s->set_aec_value(s, exp);
  if (g != s_aeGain)   s->set_agc_gain(s, g);
  s_aeExp  = exp;
  s_aeGain = g;
}

static void aeUpdate(uint8_t meanY) {
  s_aeMean = meanY;
  if (millis() - s_aeLastAt < AE_EVERY_MS) return;
  s_aeLastAt = millis();
  float m = meanY < 2 ? 2.0f : (float)meanY;
  float r = (float)AE_TARGET_Y / m;
  if (r > 0.92f && r < 1.08f) return;          // vung chet: khong dao dong
  if (r < 0.5f) r = 0.5f;                      // chay sang thi chua biet sang bao nhieu
  if (r > 2.0f) r = 2.0f;
  s_aeTotal *= 1.0f + (r - 1.0f) * 0.7f;       // giam chan: khung do co the con gia tri cu
  cameraLock();
  sensor_t *s = esp_camera_sensor_get();
  if (s) aeApply(s);
  cameraUnlock();
}

void cameraFastShutter(bool on) {
  if (on == s_fast) return;
  cameraLock();
  sensor_t *s = esp_camera_sensor_get();
  if (!s) { cameraUnlock(); return; }
  if (on) {
    float t = readHwTotal(s);
    s_aeTotal = t > 0 ? t : (float)AE_EXP_CAP * 4;
    s_aeExp = s_aeGain = -1;                   // ep ghi lan dau
    s->set_exposure_ctrl(s, 0);
    s->set_gain_ctrl(s, 0);
    aeApply(s);
    s_aeLastAt = millis();
    Serial.printf("Camera: phoi sang nhanh BAT (tran %d dong, gain toi %.0fx) - bat dau %d dong x %.1f (doc tu cam bien: %s)\n",
                  AE_EXP_CAP, gainFactor(AE_GAIN_MAX), s_aeExp, gainFactor(s_aeGain),
                  t > 0 ? "co" : "khong, doan");
  } else {
    // AEC/AGC cua cam bien chay tiep tu gia tri dang co nen hoi tu nhanh.
    s->set_gain_ctrl(s, 1);
    s->set_exposure_ctrl(s, 1);
    camSizeAt = millis();                      // anh tinh ke tiep cho AEC (cameraSettle)
    Serial.println("Camera: phoi sang nhanh TAT — tra AEC cho cam bien");
  }
  s_fast = on;
  cameraUnlock();
}

bool cameraFastShutterOn() { return s_fast; }

// ---------------------------------------------------------------------------
// Xung cam bien o che do anh tho
// ---------------------------------------------------------------------------
// 🔴 Voi anh tho (khong phai JPEG) driver esp32-camera dat CLKRC = 0x87: xung
// cam bien CHIA 8 (do tren kinh: CLKRC 0x87, R_DVP_SP 0x88 tu dong), nen YUV
// SVGA chi ra ~5.7 khung/s du phoi sang ngan — day moi la tran fps cua live,
// khong phai bo nen hay duong len. Do 2026-12-16 bang lenh 'x':
//   doi 8 -> 7 -> 6 -> 5 khi DANG chay: moi nac ~8 s, khong hong khung
//   chia 4 (0x83): MAT KHUNG HAN (DMA/PSRAM khong theo kip)
//   🔴 chia 5 dat NGAY LUC KHOI DONG: 30 s khong ra khung nao, roi hong lien
//      tiep -> lui ve chia 6 van chi 2.2 khung/s. Khong dang tin tren module
//      nay (da ho chan Y4) — GIU chia 8 cua driver.
// Muon tang fps that: thay module camera (JPEG cua cam bien, CAM_SOFT_JPEG 0)
// hoac cho nav init lai camera o CIF (driver tu chia 4 o CIF). Lenh 'x' van de
// thu; lay khung hong thi tu lui mot nac (rawClockBackoff) de khong mu han.
static const int RAW_CLKDIV = 7;    // gia tri ghi vao CLKRC[5:0]; chia = +1
static int s_rawDiv = -1;           // so chia CLKRC dang dat (-1 = chua doc)
static int s_rawFails = 0;          // so lan lay khung hong LIEN TIEP

static void setRawClock(sensor_t *s, int div) {
  int old = s->get_reg(s, 0x111, 0xFF);
  s->set_reg(s, 0x111, 0xFF, (old >= 0 ? (old & 0x80) : 0x80) | (div & 0x3F));
  s_rawDiv = div;
  Serial.printf("Camera: CLKRC 0x%02X -> 0x%02X (chia %d)\n", old, s->get_reg(s, 0x111, 0xFF), div + 1);
}

// Goi khi esp_camera_fb_get() tra rong o che do anh tho: cham lai mot nac.
static void rawClockBackoff() {
  if (++s_rawFails < 2) return;     // mot lan hong le thi chua ket luan
  s_rawFails = 0;
  if (s_rawDiv < 0 || s_rawDiv >= 7) return;
  sensor_t *s = esp_camera_sensor_get();
  if (!s) return;
  Serial.println("Camera: khong lay duoc khung tho - cham xung lai mot nac");
  cameraLock();
  setRawClock(s, s_rawDiv + 1);
  cameraUnlock();
}

// Sau init / cameraApplySettings (set_framesize ghi lai CLKRC 0x87).
static void cameraRawClockDefault(sensor_t *s) {
  if (s && s->get_reg && s->set_reg) setRawClock(s, RAW_CLKDIV);
}

void cameraRawClockStep() {
  cameraLock();
  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    if (s_rawDiv < 0) s_rawDiv = s->get_reg(s, 0x111, 0x3F);
    setRawClock(s, s_rawDiv <= 4 ? 7 : s_rawDiv - 1);
  }
  cameraUnlock();
}

void cameraPrintExposure() {
  if (!s_fast) { Serial.println("Phoi sang: cam bien tu dong (AEC)"); return; }
  Serial.printf("Phoi sang: kinh tu chinh — %d dong x gain %.1f, do sang %u/255 (muc tieu %d)\n",
                s_aeExp, gainFactor(s_aeGain), s_aeMean, AE_TARGET_Y);
}

// Thu nho 2x2 khi xin <= nua be ngang cam bien (live nav 400x300).
static int scaleFor(int wantW, int rawW) { return wantW * 2 <= rawW ? 2 : 1; }

static size_t encodeRaw(const camera_fb_t *raw, framesize_t want, int quality,
                        uint8_t *out, size_t cap, uint8_t *meanY) {
  s_rawFails = 0;
  if (raw->len < (size_t)raw->width * raw->height * 2) return 0;
  return jpegFromYuyv(raw->buf, raw->width, raw->height,
                      scaleFor(resolution[want].width, raw->width),
                      softQuality(quality), out, cap, meanY);
}
#else
void cameraFastShutter(bool) {}
void cameraRawClockStep() {}
bool cameraFastShutterOn() { return false; }
void cameraPrintExposure() { Serial.println("Phoi sang: cam bien tu dong (AEC)"); }
#endif

camera_fb_t *cameraGrab() {
  camera_fb_t *raw = esp_camera_fb_get();
#if !CAM_SOFT_JPEG
  return raw;
#else
  if (!raw) { rawClockBackoff(); return nullptr; }
  // Vo fb nam o PSRAM: cap/tra lien tuc tren RAM noi lam vun khoi lien ma TLS can.
  camera_fb_t *out = (camera_fb_t *)heap_caps_malloc(sizeof(camera_fb_t),
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const int sc = scaleFor(resolution[camCurSize].width, raw->width);
  const size_t ow = raw->width / sc, oh = raw->height / sc;
  // Tran 1 byte/diem anh: JPEG q95 cua anh nhieu hat that cung chua toi; nen
  // xong thi thu lai dung co.
  const size_t cap = ow * oh + 8192;
  uint8_t *jpg = out ? (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
  size_t len = jpg ? encodeRaw(raw, camCurSize, camCurQuality, jpg, cap, nullptr) : 0;
  if (out) *out = *raw;
  esp_camera_fb_return(raw);
  if (!len) {
    if (jpg) free(jpg);
    if (out) free(out);
    return nullptr;
  }
  uint8_t *fit = (uint8_t *)heap_caps_realloc(jpg, len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  out->buf    = fit ? fit : jpg;
  out->len    = len;
  out->width  = ow;
  out->height = oh;
  out->format = PIXFORMAT_JPEG;
  return out;
#endif
}

size_t cameraGrabLive(framesize_t want, int quality, uint8_t *out, size_t cap, CamLiveStat *st) {
  unsigned long t0 = millis();
  cameraLock();
#if !CAM_SOFT_JPEG
  cameraSetMode(want, quality);      // cam bien tu nen: phai doi co tren cam bien
#endif
  camera_fb_t *raw = esp_camera_fb_get();
  cameraUnlock();                    // fb la cua minh toi khi tra; nen ngoai khoa
  if (!raw) {
#if CAM_SOFT_JPEG
    rawClockBackoff();
#endif
    return 0;
  }
  st->tCap   = millis();
  st->waitMs = (uint16_t)(st->tCap - t0);
  st->meanY  = 0;
  size_t len = 0;
#if CAM_SOFT_JPEG
  len = encodeRaw(raw, want, quality, out, cap, &st->meanY);
#else
  (void)want; (void)quality;
  if (raw->format == PIXFORMAT_JPEG && raw->len <= cap) {
    memcpy(out, raw->buf, raw->len);
    len = raw->len;
  }
#endif
  esp_camera_fb_return(raw);
  st->encMs = (uint16_t)(millis() - st->tCap);
#if CAM_SOFT_JPEG
  if (len && s_fast) aeUpdate(st->meanY);
#endif
  return len;
}

void cameraRelease(camera_fb_t *fb) {
  if (!fb) return;
#if CAM_SOFT_JPEG
  free(fb->buf);
  free(fb);
#else
  esp_camera_fb_return(fb);
#endif
}

void cameraUseDefault() {
  cameraSetMode(camFrameSize, camJpegQuality);
}

framesize_t cameraParseSize(const char *name, framesize_t fallback) {
  if (!name) return fallback;
  struct { const char *n; framesize_t f; } map[] = {
    { "qqvga", FRAMESIZE_QQVGA }, { "qvga", FRAMESIZE_QVGA },
    { "cif",   FRAMESIZE_CIF   }, { "hvga", FRAMESIZE_HVGA },
    { "vga",   FRAMESIZE_VGA   }, { "svga", FRAMESIZE_SVGA },
    { "xga",   FRAMESIZE_XGA   }, { "hd",   FRAMESIZE_HD   },
    { "sxga",  FRAMESIZE_SXGA  }, { "uxga", FRAMESIZE_UXGA },
  };
  for (auto &m : map)
    if (strcasecmp(m.n, name) == 0) return m.f;
  return fallback;
}

const char *cameraSensorName() {
  sensor_t *s = cameraReady ? esp_camera_sensor_get() : nullptr;
  if (!s) return "";
  switch (s->id.PID) {
    case OV2640_PID: return "ov2640";
    case OV3660_PID: return "ov3660";
    case OV5640_PID: return "ov5640";
    default:         return "";
  }
}

const char *cameraMaxSizeName() {
  switch (camAllocSize) {
    case FRAMESIZE_QXGA: return "qxga";
    case FRAMESIZE_UXGA: return "uxga";
    case FRAMESIZE_SXGA: return "sxga";
    case FRAMESIZE_HD:   return "hd";
    case FRAMESIZE_XGA:  return "xga";
    case FRAMESIZE_SVGA: return "svga";
    case FRAMESIZE_VGA:  return "vga";
    default:             return "";
  }
}
