#include "camera_device.h"

#include "camera_tuning.h"
#include "../../app_config.h"
#include "../../board_config.h"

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
// 🔴 2026-10-21: ha anh luot xuong SVGA (de xuat cua client, de tang toc).
// Server thu MOI anh luot ve canh dai 896 cho Gemma (LLM_IMAGE_MAX_SIDE) tru
// doc chu/doc tien, nen HD chi con 896x504 = 452 nghin diem khi toi Gemma;
// SVGA 800x600 = 480 nghin diem, lai la ca khung 4:3 (HD cua OV2640 cat bot
// tren duoi). Ta canh/hoi/tim do khong mat gi, byte con khoang mot nua.
// Chu nho can do phan giai cao thi live OCR cua server tu xin `capture uxga`
// (camAllocSize van UXGA). Chua chot: server dang doc THANG anh luot cho doc
// chu (neu can khung dat) va doc tien — hai viec do can server xac nhan.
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
static framesize_t camAllocSize = FRAMESIZE_UXGA;

// Che do dang nap vao cam bien, de cameraSetMode() bo qua khi khong doi.
static framesize_t camCurSize    = FRAMESIZE_SVGA;
static int         camCurQuality = 12;

static SemaphoreHandle_t camMutex = nullptr;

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

  // JPEG de stream va gui server
  config.pixel_format = PIXFORMAT_JPEG;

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
  Serial.println();
  Serial.println("========== CAMERA INFO ==========");

  if (sensor != nullptr) {
    Serial.printf("Sensor PID      : 0x%04X\n", sensor->id.PID);
    Serial.printf("Sensor VER      : 0x%02X\n", sensor->id.VER);
    Serial.printf("XCLK            : %d Hz\n", sensor->xclk_freq_hz);
  }

  Serial.printf("PSRAM detected  : %s\n", psramFound() ? "YES" : "NO");
  // Ep kieu vi cac ham nay tra uint32_t (long unsigned int); %u mong doi
  // unsigned int. Tren ESP32 hai kieu cung 32-bit nen chay van dung, nhung
  // de nguyen thi build luon co canh bao.
  Serial.printf("PSRAM size      : %u byte\n", (unsigned)ESP.getPsramSize());
  Serial.printf("Free PSRAM      : %u byte\n", (unsigned)ESP.getFreePsram());
  Serial.printf("Free heap       : %u byte\n", (unsigned)ESP.getFreeHeap());

  Serial.println("Lens            : 120 do, cap FPC 75mm");
  Serial.printf("Resolution      : %s\n", cameraFrameSizeName(camFrameSize));
  Serial.printf("JPEG quality    : %d\n", camJpegQuality);
  Serial.printf("Grab mode       : %s\n",
                psramFound() ? "LATEST" : "WHEN_EMPTY");
  Serial.println("=================================");
  Serial.println();
}

// =====================================================
// Bat camera len
// =====================================================
bool cameraStart() {
  Serial.println(psramFound() ? "Da phat hien PSRAM"
                              : "CANH BAO: Khong phat hien PSRAM - ha xuong SVGA");

  camera_config_t config;
  buildCameraConfig(config);

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif

  // ---------------------------------------------------
  // Khoi tao camera
  // ---------------------------------------------------
  Serial.println("Dang khoi tao camera...");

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

  Serial.println("Camera init thanh cong");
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

framesize_t cameraSetMode(framesize_t fs, int quality) {
  if (pixels(fs) > pixels(camAllocSize)) {
    Serial.printf("Camera: %s lon hon co da cap phat — kep ve %s\n",
                  cameraFrameSizeName(fs), cameraFrameSizeName(camAllocSize));
    fs = camAllocSize;
  }
  if (quality < 4)  quality = 4;
  if (quality > 63) quality = 63;
  if (fs == camCurSize && quality == camCurQuality) return fs;

  sensor_t *s = esp_camera_sensor_get();
  if (!s) return camCurSize;
  bool sizeChanged = (fs != camCurSize);
  if (sizeChanged)                s->set_framesize(s, fs);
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
