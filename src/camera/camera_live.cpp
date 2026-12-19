#include "camera_live.h"

#include "camera_device.h"
#include "freertos/idf_additions.h"
#include "../../app_config.h"

// Tran cua server (FIRMWARE_ENDPOINTS muc 11). Vuot thi server bo khung, nen
// bo ngay o day cho do ton duong len.
static const size_t LIVE_MAX_BYTES = 300 * 1024;
static const int    LIVE_MAX_FPS   = 15;

// Muc nen cho `capture` don: server khong noi, ma anh nay de OCR doc chu nho.
static const int    CAPTURE_QUALITY = 12;

// Spec muc 6.1: server chi coi khung 0x04 la anh net khi be rong >= 90 % cua
// `size` xin; nho hon thi no coi la khung live thuong va ngoi cho 12 s. Nen
// kiem be rong THAT trong SOF cua JPEG (fb->width chi la co da cau hinh) va
// chup lai vai lan neu truot. Hong het thi KHONG gui (spec: dung gui anh cu).
static const int    CAPTURE_TRIES   = 3;
// Gui anh net xong nhuong bay lau roi moi gui lai khung live (spec 6.1, giong
// CAPTURE_HOLD_MS cua trang gia lap).
static const unsigned long CAPTURE_HOLD_MS = 300;
// 🔴 Server bo khung live tuoi tren 0.35 s. Duong len ban qua muc nay thi bo
// khung dang giu va chup khung moi, khong gui anh cu.
static const unsigned long LIVE_FRAME_WAIT_MS   = 250;   // tinh tu LUC CHUP, khong phai luc dua
static const unsigned long CAPTURE_FRAME_WAIT_MS = 2000;
// Anh UXGA ~130-190 KB: o gui co the dang ban voi khung live/luot hoi. Cho lau
// hon khung live thuong (2 s) — mat anh nay la server cho oan 12 s.
static const int    CAPTURE_SEND_TRIES = 4;

// 🔴 OCR live tu thoat khi server khong gui `end`. Server het tran can chu
// (OCR_ALIGN_TIMEOUT_S = 20 s) ma khong co anh nao thi CHI noi "Thoat doc chu."
// va khong gui `end` (docs/2026-10-21-firmware-thay-doi-can-sua.md muc 5).
// Khong tu dung thi camera day VGA 5 fps len mai cho toi lan bam sau. Tinh tu
// lenh live gan nhat (`cam`/`capture`), du rong cho 20 s can chu + doc lai.
// Nav KHONG co tran: no chi dung khi server bao `end`.
static const unsigned long OCR_IDLE_MAX_MS = 45000;

// 🔴 Chup va gui CHAY SONG SONG (2026-12-16). Truoc day mot task chup -> nen
// -> CHO GUI XONG roi moi chup khung sau: fps = 1 / (chup + nen + ghi TLS),
// server xin 8 fps ma duong len cham thi con 2-4. Gio:
//   task "live"   (core 1): chup + nen lien tuc theo fps, ghi vao o trong
//   task "livetx" (core 0): lay khung MOI NHAT gui di; dang gui ma co khung moi
//                           hon thi khung cu chua gui bi DE, khong xep hang
// fps = min(cam bien, nen, duong len) va khung toi server luon la khung moi
// nhat — voi canh bao vat can, do tre quan trong hon fps tho.
// Ba o: mot dang gui, mot cho gui, mot dang nen — luon co o trong cho task
// live, khong ai phai doi ai. Nen tren core 1 vi core 0 da ganh Wi-Fi + TLS.
#define LIVE_SLOTS 3
// Du cho SVGA nen 64 (~30-60 KB) cua live OCR; nav 400x300 chi ~9 KB.
static const size_t LIVE_BUF_BYTES = 160 * 1024;

static uint8_t      *s_buf[LIVE_SLOTS]   = {nullptr, nullptr, nullptr};
static size_t        s_len[LIVE_SLOTS];
static unsigned long s_tCap[LIVE_SLOTS];
static int           s_ready   = -1;      // o cho gui (-1 = khong co)
static int           s_sending = -1;      // o task livetx dang gui
static bool          s_txHold  = false;   // anh `capture` dang gui thang, livetx dung tay
static portMUX_TYPE  s_mux     = portMUX_INITIALIZER_UNLOCKED;

static LiveSendFn        s_send = nullptr;
static TaskHandle_t      s_task = nullptr;
static TaskHandle_t      s_txTask = nullptr;

// Lenh moi nhat. Task "audio"/"wssess" ghi, task "live" doc — moi truong mot
// nguoi ghi, va task live doc lai MOI vong nen khong can khoa.
static volatile LiveKind    s_kind    = LIVE_NONE;
static volatile framesize_t s_size    = FRAMESIZE_VGA;
static volatile int         s_fps     = 5;
static volatile int         s_quality = 12;
static volatile bool        s_capReq  = false;
static volatile framesize_t s_capSize = FRAMESIZE_UXGA;
static volatile bool        s_paused  = false;
static volatile unsigned long s_lastCmd = 0;     // millis() cua `cam`/`capture` gan nhat
// Dem de lenh 'v' biet live con chay that khong — server khong bao gi noi lai.
static volatile uint32_t s_sent = 0, s_dropped = 0;
// Chup hong (khong tinh vao s_dropped — do la loi CHUP, khong phai duong len),
// thoi gian cho khung / nen, khung bi khung moi hon de truoc khi kip gui, va
// tuoi khung luc gui xong — de 'v' thay live cham vi dau.
static volatile uint32_t s_grabFail = 0, s_grabN = 0, s_waitMsSum = 0, s_encMsSum = 0;
static volatile uint32_t s_superseded = 0, s_ageMsSum = 0, s_bytesSum = 0;
static volatile unsigned long s_statSince = 0;

// Viec chen ngang (anh luot hoi). Task audio ghi s_job roi moi dat BUSY.
static LiveJobFn             s_job      = nullptr;
static volatile LiveJobState s_jobState = LIVE_JOB_IDLE;

LiveKind liveKind() { return s_kind; }

// Chup mot anh `capture` dung co xin roi gui. Tra ve true neu da gui.
static bool captureAndSend(framesize_t fs) {
  const uint16_t wantW = resolution[fs].width;
  for (int k = 0; k < CAPTURE_TRIES; k++) {
    cameraLock();
    framesize_t got = cameraSetMode(fs, CAPTURE_QUALITY);
    cameraSettle();
    camera_fb_t *fb = cameraGrab();
    cameraUnlock();
    if (!fb) continue;
    uint16_t w = 0, h = 0;
    // Bi kep (CAM_SOFT_JPEG chi cap toi SVGA) thi chup lai cung khong to hon:
    // xet theo co THAT da dat, gui anh to nhat co duoc thay vi chup hong 3 lan.
    const uint16_t needW = got != fs ? resolution[got].width : wantW;
    bool sized = fb->format == PIXFORMAT_JPEG && jpegSize(fb->buf, fb->len, &w, &h) &&
                 (uint32_t)w * 10 >= (uint32_t)needW * 9;
    if (!sized || fb->len > LIVE_MAX_BYTES) {
      Serial.printf("Live: anh capture %ux%u %u KB (xin %s%s) — chup lai\n", w, h,
                    (unsigned)(fb->len / 1024), cameraFrameSizeName(fs),
                    got != fs ? ", bi kep" : "");
      cameraRelease(fb);
      continue;
    }
    // Anh nay gui THANG tu task live: bao livetx dung tay, doi no gui xong
    // khung dang do (o gui cua session chi co mot cho).
    portENTER_CRITICAL(&s_mux);
    s_txHold = true;
    portEXIT_CRITICAL(&s_mux);
    for (;;) {
      portENTER_CRITICAL(&s_mux);
      bool busy = s_sending >= 0;
      portEXIT_CRITICAL(&s_mux);
      if (!busy) break;
      vTaskDelay(2 / portTICK_PERIOD_MS);
    }
    bool sent = false;
    for (int i = 0; i < CAPTURE_SEND_TRIES && !sent && s_send; i++)
      sent = s_send(fb->buf, fb->len, CAPTURE_FRAME_WAIT_MS);
    portENTER_CRITICAL(&s_mux);
    s_ready  = -1;            // khung live chup truoc anh nay da cu
    s_txHold = false;
    portEXIT_CRITICAL(&s_mux);
    Serial.printf("Live: anh capture %ux%u %u KB — %s\n", w, h,
                  (unsigned)(fb->len / 1024), sent ? "da gui" : "KHONG gui duoc");
    if (sent) s_sent = s_sent + 1; else s_dropped = s_dropped + 1;
    cameraRelease(fb);
    return sent;
  }
  Serial.println("Live: chup capture hong — khong gui, de server tu het 12 s");
  return false;
}

static const char *kindName(LiveKind k) {
  return k == LIVE_OCR ? "OCR" : k == LIVE_NAV ? "chi duong" : "khong";
}

// Chup + nen mot khung vao o trong roi dua cho livetx. Khong cho mang.
static void produceFrame(framesize_t fs, int quality) {
  int slot = -1;
  portENTER_CRITICAL(&s_mux);
  for (int i = 0; i < LIVE_SLOTS; i++)
    if (i != s_ready && i != s_sending) { slot = i; break; }
  portEXIT_CRITICAL(&s_mux);
  if (slot < 0 || !s_buf[slot]) return;     // khong the xay ra voi 3 o

  CamLiveStat st;
  size_t n = cameraGrabLive(fs, quality, s_buf[slot], LIVE_BUF_BYTES, &st);
  s_grabN = s_grabN + 1;
  if (!n) { s_grabFail = s_grabFail + 1; return; }
  s_waitMsSum = s_waitMsSum + st.waitMs;
  s_encMsSum  = s_encMsSum + st.encMs;
  s_bytesSum  = s_bytesSum + n;
  if (n > LIVE_MAX_BYTES) {
    Serial.printf("Live: khung %u KB vuot tran 300 KB — bo\n", (unsigned)(n / 1024));
    return;
  }

  portENTER_CRITICAL(&s_mux);
  s_len[slot]  = n;
  s_tCap[slot] = st.tCap;
  if (s_ready >= 0) s_superseded = s_superseded + 1;
  s_ready = slot;
  portEXIT_CRITICAL(&s_mux);
  if (s_txTask) xTaskNotifyGive(s_txTask);
}

void livePrintStatus() {
  unsigned long dt = millis() - s_statSince;
  uint32_t sent = s_sent, n = s_grabN, ok = n - s_grabFail;
  Serial.printf("Live    : %s, %s %d fps nen %d — da gui %u khung 0x04 (%.1f fps), bo %u, bi khung moi de %u\n",
                kindName(s_kind), cameraFrameSizeName(s_size), s_fps, s_quality,
                (unsigned)sent, dt ? sent * 1000.0f / dt : 0.0f, (unsigned)s_dropped,
                (unsigned)s_superseded);
  Serial.printf("          chup %u lan (%.1f fps), hong %u, TB cho khung %u ms + nen %u ms, %u B/khung\n",
                (unsigned)n, dt ? n * 1000.0f / dt : 0.0f, (unsigned)s_grabFail,
                ok ? (unsigned)(s_waitMsSum / ok) : 0u, ok ? (unsigned)(s_encMsSum / ok) : 0u,
                ok ? (unsigned)(s_bytesSum / ok) : 0u);
  Serial.printf("          tuoi khung luc gui xong TB %u ms (tinh tu luc chup)\n",
                sent ? (unsigned)(s_ageMsSum / sent) : 0u);
  cameraPrintExposure();
  if (s_task)
    Serial.printf("Stack task live con it nhat %u B\n",
                  (unsigned)uxTaskGetStackHighWaterMark(s_task));
  // Dem lai tu dau de lan 'v' sau ra so cua rieng khoang giua hai lan.
  s_sent = s_dropped = s_superseded = 0;
  s_grabN = s_grabFail = s_waitMsSum = s_encMsSum = s_ageMsSum = s_bytesSum = 0;
  s_statSince = millis();
}

// Task gui: lay khung moi nhat, gui, lap lai. Chi goi s_send — khong cham camera.
static void liveTxTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, 500 / portTICK_PERIOD_MS);
    for (;;) {
      portENTER_CRITICAL(&s_mux);
      int i = (s_txHold || s_ready < 0) ? -1 : s_ready;
      if (i >= 0) { s_ready = -1; s_sending = i; }
      portEXIT_CRITICAL(&s_mux);
      if (i < 0) break;

      // 🔴 Server bo khung tuoi > 0.35 s: tinh han cho tu LUC CHUP. Khung da
      // gia trong luc nen/xep hang thi bo luon, khong ton duong len.
      long wait = (long)LIVE_FRAME_WAIT_MS - (long)(millis() - s_tCap[i]);
      bool ok = wait > 0 && s_send && s_send(s_buf[i], s_len[i], (unsigned long)wait);
      if (ok) {
        s_sent = s_sent + 1;
        s_ageMsSum = s_ageMsSum + (millis() - s_tCap[i]);
      } else {
        s_dropped = s_dropped + 1;
      }
      portENTER_CRITICAL(&s_mux);
      s_sending = -1;
      portEXIT_CRITICAL(&s_mux);
    }
  }
}

static void liveTask(void *) {
  unsigned long tNext = 0;
  for (;;) {
    // Phoi sang nhanh chi khi nav DANG chay. Chi task nay doi — liveStop() o
    // task khac chi doi s_kind, vong sau o day tu tra AEC cho cam bien.
    bool wantFast = (s_kind == LIVE_NAV) && !s_paused;
    if (wantFast != cameraFastShutterOn()) cameraFastShutter(wantFast);

    if (s_jobState == LIVE_JOB_BUSY) {
      s_jobState = s_job() ? LIVE_JOB_OK : LIVE_JOB_FAIL;
      continue;
    }

    if (s_capReq) {
      s_capReq = false;
      Serial.printf("Live: chup mot anh %s\n", cameraFrameSizeName(s_capSize));
      captureAndSend(s_capSize);
      tNext = millis() + CAPTURE_HOLD_MS;
      // Live con chay thi vong sau tu chup theo s_size. Khong con thi tra
      // camera ve HD, de UXGA khong o lai cho web stream.
      if (s_kind == LIVE_NONE) {
        cameraLock();
        cameraUseDefault();
        cameraUnlock();
      }
      continue;
    }

    if (s_kind == LIVE_NONE || s_paused) {
      // Ngu cho toi khi co lenh. Thuc dinh ky de khong phu thuoc vao viec
      // ai do quen danh thuc.
      ulTaskNotifyTake(pdTRUE, 500 / portTICK_PERIOD_MS);
      continue;
    }

    if (s_kind == LIVE_OCR && millis() - s_lastCmd > OCR_IDLE_MAX_MS) {
      Serial.printf("Live OCR: %lu s khong co lenh moi, server khong gui `end` — tu dung\n",
                    OCR_IDLE_MAX_MS / 1000);
      liveStop();
      continue;
    }

    int fps = s_fps;
    if (fps < 1) fps = 1;
    if (fps > LIVE_MAX_FPS) fps = LIVE_MAX_FPS;
    unsigned long period = 1000UL / fps;

    long wait = (long)(tNext - millis());
    if (wait > 0) {
      ulTaskNotifyTake(pdTRUE, (wait + portTICK_PERIOD_MS - 1) / portTICK_PERIOD_MS);
      continue;
    }
    tNext = millis() + period;
    produceFrame(s_size, s_quality);
  }
}

bool liveBegin(LiveSendFn send) {
  s_send = send;
  if (s_task) return true;
  // Ba o xin MOT lan, chi PSRAM: lui ve RAM noi 480 KB la giet TLS.
  for (int i = 0; i < LIVE_SLOTS; i++) {
    if (!s_buf[i])
      s_buf[i] = (uint8_t *)heap_caps_malloc(LIVE_BUF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_buf[i]) {
      Serial.println("Khong du PSRAM cho bo dem live");
      return false;
    }
  }
  s_statSince = millis();
  // Task gui chi doi co va goi s_send: stack nho, dat o PSRAM cho khoi ton RAM
  // noi (sdkconfig cua core co FREERTOS_TASK_CREATE_ALLOW_EXT_MEM). Khong duoc
  // thi lui ve RAM noi.
  if (xTaskCreatePinnedToCoreWithCaps(liveTxTask, "livetx", 3072, nullptr, 1, &s_txTask, 0,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
      xTaskCreatePinnedToCore(liveTxTask, "livetx", 3072, nullptr, 1, &s_txTask, 0) != pdPASS) {
    Serial.println("Khong tao duoc task livetx");
    s_txTask = nullptr;
    return false;
  }
  // Stack 6 KB RAM noi: bo nen jpeg_yuv giu ~3.5 KB tren stack, va day la
  // vong lap nong nhat — stack o PSRAM se cham. Core 1: core 0 da ganh Wi-Fi,
  // TLS va task gui; task audio (core 1, cung uu tien) chu yeu nam cho DMA nen
  // chi nhuong toi da mot tick.
  if (xTaskCreatePinnedToCore(liveTask, "live", 6144, nullptr, 1, &s_task, 1) != pdPASS) {
    Serial.println("Khong tao duoc task live");
    s_task = nullptr;
    return false;
  }
  return true;
}

static void wake() { if (s_task) xTaskNotifyGive(s_task); }

void liveCam(LiveKind kind, framesize_t fs, int fps, int quality) {
  s_size    = fs;
  s_fps     = fps;
  s_quality = quality;
  s_lastCmd = millis();
  if (s_kind != kind)
    Serial.printf("Live %s: %s, %d fps, nen %d\n", kindName(kind),
                  cameraFrameSizeName(fs), fps, quality);
  s_kind = kind;
  wake();
}

void liveCapture(framesize_t fs) {
  s_capSize = fs;
  s_lastCmd = millis();
  s_capReq  = true;
  wake();
}

void liveJobStart(LiveJobFn job) {
  s_job = job;
  if (!s_task) {
    s_jobState = job() ? LIVE_JOB_OK : LIVE_JOB_FAIL;
    return;
  }
  s_jobState = LIVE_JOB_BUSY;
  wake();
}

LiveJobState liveJobState() { return s_jobState; }

void liveStop(bool restoreCamera) {
  if (s_kind != LIVE_NONE) Serial.printf("Live %s: dung\n", kindName(s_kind));
  s_kind   = LIVE_NONE;
  s_capReq = false;
  // Khung da chup ma chua gui thi bo: server vua noi `end`.
  portENTER_CRITICAL(&s_mux);
  s_ready = -1;
  portEXIT_CRITICAL(&s_mux);
  if (!restoreCamera) return;
  // Tra camera ve HD cho web stream va luot hoi. Khoa vi task live co the
  // dang chup do dang.
  cameraLock();
  cameraUseDefault();
  cameraUnlock();
}

void livePause(bool paused) {
  if (s_paused == paused) return;
  s_paused = paused;
  if (s_kind != LIVE_NONE)
    Serial.printf("Live %s: %s\n", kindName(s_kind), paused ? "tam dung" : "chay lai");
  wake();
}

void liveOnPress() {
  // 🔴 CHI OCR. Nav song qua luot moi (muc 6): nguoi dung hoi gio giua duong
  // van phai duoc canh bao xe toi. Dung nham nav o day la tat canh bao vat can
  // cho toi khi server gui lai `cam` — tuc khong bao gio, vi server tuong nav
  // van chay.
  // Khong tra camera ngay o day: doi co mat vai tram ms va mic phai mo NGAY.
  // Anh cua luot tu dat lai che do.
  if (s_kind == LIVE_OCR) liveStop(false);
}
