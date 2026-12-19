// ============================================================================
// 🔴 Cac file nay la .cpp, KHONG phai .ino — co ly do. Arduino tu sinh
// prototype cho moi ham trong tab .ino roi chen len DAU file gop, tuc la
// truoc dong #include <WiFiClientSecure.h>. Luc do kieu WiFiClientSecure chua
// ton tai -> "redeclared as different kind of entity". File .cpp khong bi
// Arduino dong vao, nen khong dinh. Doi lai phai tu #include <Arduino.h> vi
// .cpp khong duoc chen san.
// ============================================================================
#include "audio_service.h"

#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>

#include "adpcm_codec.h"
#include "audio_buffers.h"
#include "audio_cues.h"
#include "audio_dsp.h"
#include "audio_i2s.h"
#include "audio_player.h"
#include "hazard_cues.h"
#include "audio_recorder.h"
#include "play_queue.h"
#include "../camera/camera_capture.h"
#include "../camera/camera_device.h"
#include "../camera/camera_live.h"
#include "../diag/serial_console.h"
#include "../net/device_session.h"
#include "../util/perf_probe.h"
#include "../../app_config.h"

// Bao lau sau turn_end ma chua co `reply` thi keu loi cho nguoi dung bam lai.
// E2E do duoc: nha nut -> tieng dau 502-560 ms (FIRMWARE_ENDPOINTS muc 14).
// 15 s du rong cho mang cham va lan server nghi lau, ma van du som de nguoi
// dung khiem thi khong dung do khong biet may con song khong.
static const unsigned long REPLY_TIMEOUT_MS = 15000;

// Truoc khi dung lai bo dem anh/tieng cho luot moi, duong len cua luot cu phai
// xong. Tren duong cham (hotspot 9 KB/s) anh 60 KB mat ~7 s; qua tran nay thi
// bo luot moi va keu loi, khong ghi de bo dem dang duoc gui.
static const unsigned long UPLINK_WAIT_MS = 8000;

// 🔴 Sau turn_end ma duong len van chua day het (anh/tieng ket trong socket) qua
// ngan nay thi bao loi NGAY. Do 2026-12-16 (hotspot -77..-82 dBm): ghi ket 25 s
// roi socket rot, trong luc do khong keu gi va server hien "dang nghe" mai.
// Dong ho REPLY_TIMEOUT_MS bi dat lai suot luc duong len ban nen khong bao gio
// keu. Ghi ket thi task mang van tu bo sau WS_IO_MS — day chi la bao cho nguoi dung.
static const unsigned long UPLINK_FAIL_MS = 6000;

// Giu nut ngan hon muc nay ma anh chua xong thi khong gui anh.
static const unsigned long IMG_MIN_HOLD_MS = 150;
// Cho anh toi da bay lau truoc khi turn_end di khong co anh.
static const unsigned long PHOTO_WAIT_MS   = 1500;

// 🔴 Khoi dong lai khi TLS khong bat tay noi vi het RAM noi LIEN.
// Do that tren board (2026-08-27): mot phien mbedtls doi ~45 KB lien, va sau
// khi httpd + audio da cap phat thi khoi lien lon nhat chi con 31-35 KB — phien
// dau tien (mo luc khoi dong) chay duoc, nhung rot roi thi KHONG mo lai duoc nua
// cho toi khi cam lai nguon. Voi thiet bi "bat nguon la chay", cam lai nguon la
// viec nguoi dung khiem thi khong tu biet de lam. Nen tu lam, nhung chi khi:
//   - mo hong lien tiep RESTART_FAILS lan (khong phai mot lan truot mang),
//   - va khoi lien lon nhat that su duoi nguong (khong phai mang hong),
//   - va dang ranh (khong giua luot, khong dang phat).
#define RESTART_ON_TLS_STARVE  API_USE_TLS
static const uint16_t RESTART_FAILS     = 6;
// 44 KB chu khong 48: do 2026-10-21 khoi lien con 47092-49140 B ma TLS van hong
// sau 16-22 s — tuc la STALL mang, khong phai het RAM (het RAM thi hong ngay
// lap tuc). Nguong 48 KB nam sat 49140 B nen khoi dong lai oan.
static const size_t   TLS_MIN_BLOCK     = 44 * 1024;

// ============================================================================
// Nen ban thu thanh ADPCM va day len NGAY trong luc dang thu
// ============================================================================
// Ban thu di len thanh khung 0x03 ADPCM THO, khong header RIFF (muc 10): cu du
// 505 mau la nen ra mot khoi 256 byte va giao ngay cho task mang. Luc nha nut
// chi con khoi cuoi.
static AdpcmEnc g_enc;
static size_t   g_encBytes = 0;   // so byte ADPCM da nen vao sendBuf
static size_t   g_pendSamp = 0;   // mau dau tien cua recBuf CHUA duoc nen

static void encodeBegin() {
  adpcmEncReset(g_enc);
  dspStreamBegin();
  g_encBytes = 0;
  g_pendSamp = 0;
}

// Nen het cac khoi DAY co the nen tu so mau dang co, roi bao cho task mang.
// `flush` = thu xong roi, nen not phan le thanh mot khoi cuoi.
static void encodeUpTo(size_t haveSamp, bool flush) {
  if (!sendBuf) return;

  while (g_pendSamp < haveSamp) {
    size_t n = haveSamp - g_pendSamp;
    if (n > (size_t)ADPCM_BLOCK_SAMPLES) n = ADPCM_BLOCK_SAMPLES;
    // Chua du mot khoi va cung chua thu xong -> de danh cho lan sau.
    if (n < (size_t)ADPCM_BLOCK_SAMPLES && !flush) break;

    if (g_encBytes + ADPCM_BLOCK_BYTES > sendCap) {
      Serial.println("Bo dem gui day — dung nen");
      break;
    }
    g_encBytes += adpcmEncodeBlock(g_enc, recBuf + g_pendSamp, n,
                                   sendBuf + g_encBytes);
    g_pendSamp += n;
  }
  sessionAudioPush(g_encBytes, flush);
}

// Anh cua luot duoc chup tren task live trong luc task audio thu. Cai co nay:
// anh chua giao cho task mang. Chi task audio dung.
static bool          s_imgPending = false;
static unsigned long s_photoFrom  = 0;    // luc bam, de in anh mat bao lau

// Chup xong thi giao anh cho task mang. Goi giua hai lan doc mic.
static void sendPhotoIfReady() {
  if (!s_imgPending) return;
  LiveJobState st = liveJobState();
  if (st == LIVE_JOB_BUSY) return;
  s_imgPending = false;
  if (st == LIVE_JOB_OK) {
    Serial.printf("Anh luot san sang sau bam %lu ms\n", millis() - s_photoFrom);
    sessionImage(photoData(), photoSize());
  } else {
    Serial.println("Khong co anh — luot nay chi co tieng");
  }
}

// Ham goi lai cua recordWhileHeld()/recordFixed(): loc roi nen ngay mieng vua
// doc duoc, giua hai lan doc mic.
static void onRecChunk(size_t from, size_t count) {
  sendPhotoIfReady();
  dspStreamPrep(from, count);
  encodeUpTo(from + count, false);
}

static size_t encodeFinish(size_t pcmBytes) {
  encodeUpTo(pcmBytes / sizeof(int16_t), true);
  Serial.printf("Nen ADPCM: %u -> %u byte\n", (unsigned)pcmBytes, (unsigned)g_encBytes);
  return g_encBytes;
}

// ============================================================================
// Handler cua phien — chay trong task "wssess", chi xep hang
// ============================================================================
// Luot dang cho tra loi. Task audio ghi s_waitTurn TRUOC khi gui turn_start,
// nen luc reply toi thi chuoi da on dinh.
static char          s_waitTurn[24] = "";
static volatile bool s_waiting      = false;
static volatile bool s_gotReply     = false;
static volatile bool s_rejected     = false;   // error rate_limited cho luot nay
static volatile bool s_lost         = false;   // socket rot giua luc cho
static unsigned long s_waitSince    = 0;
static unsigned long s_turnEndAt    = 0;   // luc turn_end vao hang gui (cho UPLINK_FAIL_MS)

// 🔴 Socket rot thi phai bo moi tieng dang cho — nhung pqFlush() chi duoc chay
// tren task DOC (task audio): neu task mang xoa giua luc task audio dang
// pqRead() thi vi tri doc bi ghi lui va doan cu phat lai. Nen task mang chi
// dat co, task audio tu xoa.
static volatile bool s_dropAll = false;

// Moc first_byte_ms cua reply dang nhan (task mang ghi va doc).
static unsigned long s_firstByte = 0;
// Dem byte 0x02 cua reply dang nhan — in o reply_end de biet server CO gui tieng that
// hay chi gui cue (co `audio` trong JSON khong du ket luan khi loa hong, khong nghe duoc).
static size_t s_audioBytes = 0;

// Luc nha nut (turn_end) cua luot gan nhat. Chi de in "nha nut -> nghe tieng"
// — con so nguoi dung cam thay, ma bang thoi gian cua perf_probe khong co.
static volatile unsigned long s_releaseAt = 0;

// 🔴 Khung cua luot CU con dang bay khi nguoi dung bam lan moi. Server huy luot
// cu khi nhan turn_start, nhung nhung gi no da gui TRUOC do van toi kinh SAU
// pqFlush() — khong chan thi cau tra loi cu phat chen vao sau cau hoi moi.
// Chi chan reply cua luot do KINH dat id (bat dau bang 't') ma khong phai luot
// hien tai; `result-*` va cau noi cua live van phai di qua.
static char          s_curTurn[24] = "";
static volatile bool s_skipping    = false;

// `reply.live` cua reply gan nhat — quyet dinh `cam` ke tiep la OCR hay nav.
static volatile LiveKind s_pendingLive = LIVE_NONE;

// ---- cuoc goi (muc 16). Task mang ghi theo `call_state`, task audio doc de
// biet nut bam nghia la gi va khi nao vao vong song cong.
enum CallSt : uint8_t { CALL_NONE, CALL_RING_IN, CALL_RING_OUT, CALL_ACTIVE };
static volatile CallSt s_call = CALL_NONE;
static char            s_callId[64] = "";
static portMUX_TYPE    s_callMux = portMUX_INITIALIZER_UNLOCKED;
// Kinh vua gui call_hangup. Server chua kip xu ly thi van gui tieng cuoc goi
// them mot nhip — bo di, va khong quay lai vong goi cho toi khi server bao
// trang thai moi. Co han: server khong tra gi thi sau HANGUP_MUTE_MS nghe lai.
static volatile bool   s_hangupSent = false;
static unsigned long   s_hangupAt   = 0;
static const unsigned long HANGUP_MUTE_MS = 3000;

static bool hangupMuting() {
  return s_hangupSent && millis() - s_hangupAt < HANGUP_MUTE_MS;
}

static void hReady() {
  Serial.println("San sang — giu nut de hoi");
}

static void hDown() {
  // Muc 1, buoc 16: dung phat, tat camera live, bo luot do dang.
  s_dropAll  = true;
  s_skipping = false;
  liveStop();
  s_pendingLive = LIVE_NONE;
  if (s_waiting) s_lost = true;
  // Muc 16.2: rot phien thi server cup cuoc goi thuong. Chuoi khan cap van
  // chay — server gui lai `call_state` ngay sau hello_ok, luc do moi vao lai.
  s_call       = CALL_NONE;
  s_hangupSent = false;
}

static void hReply(const SessionReply &r) {
  unsigned long receivedAt = millis();
  bool ours  = r.turn[0] == 't';            // id kinh tu sinh: "t%04x-%lu"
  s_skipping = ours && strcmp(r.turn, s_curTurn) != 0;
  if (s_skipping) {
    Serial.printf("<< reply %s cua luot cu — bo\n", r.turn);
    return;
  }
  bool waitingForTurn = s_waiting && strcmp(r.turn, s_waitTurn) == 0;
  unsigned long releaseAt = waitingForTurn ? s_releaseAt : 0;
  if (waitingForTurn) s_gotReply = true;

  if (!strcmp(r.live, "ocr"))      s_pendingLive = LIVE_OCR;
  else if (!strcmp(r.live, "nav")) s_pendingLive = LIVE_NAV;

  s_firstByte = 0;
  s_audioBytes = 0;
  PqEvent e = {};
  e.type        = PQ_REPLY;
  e.hasAudio    = r.hasAudio;
  e.prerollMs   = r.prerollMs;
  e.firstByteMs = receivedAt;
  strncpy(e.turn, r.turn, sizeof(e.turn) - 1);
  pqPushEvent(e);

  // Cue phat tu flash NGAY tai day trong luong — truoc moi khoi 0x02 cua reply
  // nay, vi reply luon toi truoc khoi cua no (muc 1, buoc 11).
  for (int i = 0; i < r.nCues; i++) {
    PqEvent c = {};
    c.type = PQ_CUE;
    strncpy(c.cue, r.cues[i], sizeof(c.cue) - 1);
    pqPushEvent(c);
  }

  if (releaseAt) {
    Serial.printf("<< reply %s: %d cue, live=%s, audio=%s — %lu ms sau nha nut\n",
                  r.turn, r.nCues, r.live[0] ? r.live : "null", r.hasAudio ? "co" : "khong",
                  receivedAt - releaseAt);
  } else {
    Serial.printf("<< reply %s: %d cue, live=%s, audio=%s\n",
                  r.turn, r.nCues, r.live[0] ? r.live : "null", r.hasAudio ? "co" : "khong");
  }
}

static void hAudio(const uint8_t *p, size_t n) {
  if (s_skipping || hangupMuting()) return;
  if (!s_firstByte) s_firstByte = millis();
  s_audioBytes += n;
  pqPushAudio(p, n);
}

// Clip canh bao khan 0x05 (spec 17/12 muc 3). KHONG qua luat chan reply luot
// cu (s_skipping) va khong can reply/reply_end: canh bao vat can luon phai keu.
// play_queue giu clip moi nhat ke ca khi bam nut; dang giu nut thi task audio
// chua goi playerPump() nen clip tu phat sau khi nha (mic chung I2S).
static void hUrgentAudio(const uint8_t *p, size_t n, bool first, bool last) {
  static size_t total = 0;
  static unsigned long t0 = 0;
  if (first) { pqUrgentClipBegin(); total = 0; t0 = millis(); }
  pqUrgentClipAppend(p, n);
  total += n;
  if (last) {
    pqUrgentClipCommit();
    Serial.printf("<< CANH BAO 0x05: %u B (~%u ms tieng), nhan trong %lu ms\n",
                  (unsigned)total, (unsigned)(total / 8), millis() - t0);
  }
}

static void hReplyEnd(const char *turn) {
  if (s_skipping) { s_skipping = false; return; }
  Serial.printf("<< reply_end %s: %u byte tieng 0x02 (~%u ms)\n", turn, (unsigned)s_audioBytes,
                (unsigned)(s_audioBytes / 8));   // IMA 4 bit x 16 kHz = 8 byte/ms
  s_audioBytes = 0;
  PqEvent e = {};
  e.type        = PQ_REPLY_END;
  e.firstByteMs = s_firstByte;
  strncpy(e.turn, turn, sizeof(e.turn) - 1);
  pqPushEvent(e);
  s_firstByte = 0;
}

static void hHazard(int level, const char *dir, const char *kind) {
  // Chon clip theo hazard_cues.h (ban 16/12). Server da chong lam phien va co
  // the nang muc 2 -> 3 cho cung vat — kinh phat MOI khung, khong gop theo kind.
  const char *ids[HAZARD_MAX_CUES];
  int n = hazardCueIds(level, dir, ids);
  Serial.printf("<< HAZARD muc %d, dir=%s, kind=%s ->", level, dir[0] ? dir : "-",
                kind[0] ? kind : "-");
  for (int i = 0; i < n; i++) Serial.printf(" %s", ids[i]);
  if (!pqUrgentGroup(ids, n)) Serial.print("  [HANG KHAN DAY - BO]");
  Serial.println();
}

void audioSimulateUrgentClip() {
  const char *ids[] = { "hazard_3", "stop_now" };
  for (const char *id : ids) {
    const CueClip *c = cueFind(id);
    if (!c) { Serial.printf("Khong co clip %s trong flash\n", id); continue; }
    for (uint32_t off = 0; off < c->bytes; off += 1024) {
      uint32_t n = c->bytes - off < 1024 ? c->bytes - off : 1024;
      hUrgentAudio(c->data + off, n, off == 0, off + n >= c->bytes);
    }
  }
}

void audioSimulateHazard(int level, const char *dir, const char *kind) {
  hHazard(level, dir ? dir : "", kind ? kind : "");
}

static void hCue(const char *id) {
  // Cue cua live (huong dan can chu) — keu ngay, khong xep sau cau dang doc.
  pqUrgent(id);
}

static void hCam(const char *size, int fps, int quality, const char *mode) {
  // Server moi gui kem `mode`. Thieu (server cu) thi doan: `cam` dau tien sau
  // mot reply co live -> dung kieu reply do noi; `cam` sau do (OCR xong, server
  // tu dung lai nav) khong co reply di kem — theo kich thuoc (muc 6).
  LiveKind k = !strcmp(mode, "nav") ? LIVE_NAV
             : !strcmp(mode, "ocr") ? LIVE_OCR
             : s_pendingLive;
  s_pendingLive = LIVE_NONE;
  if (k == LIVE_NONE) k = (!strcasecmp(size, "qvga") || !strcasecmp(size, "qqvga")) ? LIVE_NAV : LIVE_OCR;
  liveCam(k, cameraParseSize(size, FRAMESIZE_VGA), fps, quality);
}

static void hCapture(const char *size) {
  liveCapture(cameraParseSize(size, FRAMESIZE_UXGA));
}

static void hLiveEnd() {
  liveStop();
}

static void hError(const char *code) {
  if (!strcmp(code, "rate_limited")) {
    // Muc 11: bao bang cue cuc bo, khong thu lai don dap. Luot vua gui bi bo.
    pqUrgent("system_busy");
    if (s_waiting) s_rejected = true;
  }
}

static void hCallState(const char *call, const char *state, const char *peer,
                       const char *reason) {
  CallSt st = !strcmp(state, "ringing_in")  ? CALL_RING_IN
            : !strcmp(state, "ringing_out") ? CALL_RING_OUT
            : !strcmp(state, "active")      ? CALL_ACTIVE
            :                                 CALL_NONE;      // ended / la
  if (call[0]) {
    // Id co the doi tu id tam sang id that — luon giu cai moi nhat.
    portENTER_CRITICAL(&s_callMux);
    strncpy(s_callId, call, sizeof(s_callId) - 1);
    s_callId[sizeof(s_callId) - 1] = 0;
    portEXIT_CRITICAL(&s_callMux);
  }
  s_hangupSent = false;
  s_call       = st;
  Serial.printf("<< CUOC GOI %s: %s%s%s%s\n", peer[0] ? peer : "?", state,
                reason[0] ? " (" : "", reason, reason[0] ? ")" : "");
}

static bool liveSend(const uint8_t *jpg, size_t len, unsigned long waitMs) {
  return sessionLiveFrame(jpg, len, waitMs);
}

static void onPlayed(const char *turn, unsigned long firstByteMs, unsigned long firstAudioMs,
                     bool aborted) {
  sessionPlayed(turn, firstByteMs ? firstByteMs : firstAudioMs, firstAudioMs, aborted);
  Serial.printf(">> played %s%s\n", turn, aborted ? " (aborted)" : "");
  if (aborted || !firstAudioMs) return;
  if (s_releaseAt && !strcmp(turn, s_curTurn)) {
    unsigned long r = s_releaseAt;
    s_releaseAt = 0;
    Serial.printf(">> %s: nha nut -> byte tieng dau %ld ms, -> ra loa %ld ms\n", turn,
                  firstByteMs ? (long)(firstByteMs - r) : -1L, (long)(firstAudioMs - r));
  }
}

void startSession() {
  SessionHandlers h = {};
  h.onReady    = hReady;
  h.onDown     = hDown;
  h.onReply    = hReply;
  h.onAudio    = hAudio;
  h.onUrgentAudio = hUrgentAudio;
  h.onReplyEnd = hReplyEnd;
  h.onHazard   = hHazard;
  h.onCue      = hCue;
  h.onCam      = hCam;
  h.onCapture  = hCapture;
  h.onLiveEnd  = hLiveEnd;
  h.onError    = hError;
  h.onCallState = hCallState;
  if (cameraIsReady()) sessionSetCamera(cameraSensorName(), cameraMaxSizeName());
  sessionBegin(h);
}

// ============================================================================
// Mot luot hoi
// ============================================================================
static bool btnDown() { return btnPressedRaw(); }

// Luc nut nha han lan truoc. Bam lai som hon PRESS_GAP_MS thi chua tinh — xem
// waitRelease().
static unsigned long s_releasedAt = 0;
static const unsigned long PRESS_GAP_MS = 250;

// Ham dung cua playerPump(): nguoi dung bam nut, socket vua rot, hoac cuoc goi
// vua noi may (server da tu dung moi cau dang doc — muc 16.2).
static bool stopPlayback() {
  return btnDown() || consolePressPending() || s_dropAll ||
         (s_call == CALL_ACTIVE && !s_hangupSent);
}

static unsigned long waitRelease() {
  // 🔴 Vong nay TUNG khong co gioi han. Khi chan nut chap xuong GND that thi no
  // cho vinh vien: thiet bi cam tit, khong log gi, nhin giong hong hoan toan.
  const unsigned long STUCK_MS = 15000;
  unsigned long t = millis();
  // 🔴 "Da nha" = nut o muc cao LIEN TUC RELEASE_STABLE_MS, khong phai mot lan
  // doc. Do that tren board (2026-10-20): 5 luot trong 1.5 s, moi luot thu
  // 0-500 ms — nut doi luc nha, moi lan doi la mot turn_start moi, an vao tran
  // 30 luot/phut cua server.
  const unsigned long RELEASE_STABLE_MS = 60;
  unsigned long tHigh = 0;
  for (;;) {
    if (btnDown()) {
      tHigh = 0;
      if (millis() - t > STUCK_MS) {
        Serial.printf("LOI PHAN CUNG: GPIO%d o muc thap lien tuc %lu s.\n",
                      BTN, STUCK_MS / 1000);
        Serial.println("Nut bi ket, chap, hoac day tin hieu cham GND.");
        break;
      }
    } else {
      if (!tHigh) tHigh = millis();
      if (millis() - tHigh >= RELEASE_STABLE_MS) break;
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
  s_releasedAt = millis();
  return tHigh ? tHigh : s_releasedAt;
}

static void newTurnId(char *out, size_t cap) {
  // Kinh tu sinh id (muc 3). Ghep mot tem ngau nhien luc khoi dong de id cua
  // lan bat may truoc khong trung id cua lan nay trong metrics cua server.
  static uint16_t boot = (uint16_t)esp_random();
  static uint32_t n = 0;
  snprintf(out, cap, "t%04x-%lu", boot, (unsigned long)++n);
}

static void runTurn(bool simulated, unsigned long holdMs) {
  perfBegin(simulated ? "GIA LAP MOT LUOT" : "MOT LUOT BAM NUT");
  Serial.println(simulated ? "\n===== GIA LAP BAM NUT =====" : "\n===== BAM NUT =====");

  // Muc 1, buoc 7: dung moi thu dang phat. Server cung bo cau dang doc khi
  // nhan turn_start (muc 4.2), nen phan con trong hang la phan bo di.
  pqFlush();
  liveOnPress();
  // 🔴 Bo `live` cua reply cu chua kip co `cam` (luot bi huy giua chung).
  // Con sot lai thi `cam` qvga ke tiep — server dung lai nav — bi coi la OCR,
  // va lan bam sau liveOnPress() tat mat canh bao vat can.
  s_pendingLive = LIVE_NONE;
  s_releaseAt   = 0;
  perfMark("dung phat + live");

  if (!sessionReady()) {
    Serial.println("Chua co phien voi server — keu loi, thu mo lai ngay");
    // Bam nut la nguoi dung chu dong — ke ca sau 4000/4401 cung thu lai.
    sessionKick();
    cueError();
    if (!simulated) waitRelease();
    return;
  }

  // Bo dem anh + tieng cua luot truoc phai xong viec tren duong len.
  if (!sessionUplinkIdle()) {
    unsigned long t = millis();
    while (!sessionUplinkIdle() && millis() - t < UPLINK_WAIT_MS)
      vTaskDelay(10 / portTICK_PERIOD_MS);
    if (!sessionUplinkIdle()) {
      Serial.println("Duong len van con ban voi luot truoc — bo luot nay");
      cueError();
      if (!simulated) waitRelease();
      return;
    }
    Serial.printf("Doi luot truoc day xong %lu ms\n", millis() - t);
  }

  char turn[24];
  newTurnId(turn, sizeof(turn));
  unsigned long tPress = millis();

  strncpy(s_curTurn, turn, sizeof(s_curTurn) - 1);
  strncpy(s_waitTurn, turn, sizeof(s_waitTurn) - 1);
  s_gotReply = false;
  s_rejected = false;
  s_lost     = false;
  // 🔴 Bat co cho NGAY TU DAY, khong doi toi sau turn_end. Do that tren board
  // (2026-10-20): server tra `reply` ~200 ms sau turn_end — nhanh hon luc task
  // audio in xong bang thoi gian + bo nho roi moi bat co. Reply toi luc co con
  // tat thi hReply() khong ghi nhan, va 15 s sau kinh keu loi oan du da phat
  // xong cau tra loi. Dong ho 15 s van chi tinh tu turn_end (o duoi).
  s_waitSince = millis();
  s_waiting   = true;
  sessionTurnStart(turn, tPress);
  perfMark("turn_start");

  // 1. Anh chup tren task live, mic mo NGAY. 🔴 Truoc day chup xong moi doc mic:
  // DMA mic chi giu ~90 ms nen mat 220-480 ms dau cau, STT nghe sai chu dau.
  s_photoFrom  = tPress;
  s_imgPending = true;
  liveJobStart(photoCapture);

  // 2. Thu va day tieng THEO LUONG (muc 1, buoc 9). Anh giao cho task mang ngay
  // khi chup xong, giua hai lan doc mic (onRecChunk).
  encodeBegin();
  sessionAudioOpen(sendBuf);
  size_t pcmBytes = 0;
  unsigned long releaseAt = 0;
  if (simulated) pcmBytes = recordFixed(holdMs, onRecChunk);
  else           pcmBytes = recordWhileHeld(onRecChunk, releaseAt);
  perfMark("thu am + nen + day");

  if (simulated) releaseAt = millis();
  else if (releaseAt) s_releasedAt = millis();  // Da loc nha nut trong vong thu.
  else releaseAt = waitRelease();
  perfMark("cho nha nut");

  // Nha truoc khi anh kip chup. Cu bam cuc ngan la lenh "dung" (muc 5.5): khong
  // can anh, tiet kiem duong len. Dai hon thi cho anh — phai di TRUOC turn_end.
  if (s_imgPending && (simulated || releaseAt - tPress >= IMG_MIN_HOLD_MS)) {
    unsigned long t = millis();
    while (liveJobState() == LIVE_JOB_BUSY && millis() - t < PHOTO_WAIT_MS)
      vTaskDelay(5 / portTICK_PERIOD_MS);
    sendPhotoIfReady();
  }
  s_imgPending = false;

  // 🔴 Cu bam ngan KHONG bi bo nhu truoc (MIN_MS). Voi server nay "bam khong
  // noi" la mot lenh that — dung nhac, dung chi duong (muc 5.5) — nen van phai
  // turn_end du khong co tieng nao.
  s_releaseAt = releaseAt;
  encodeFinish(pcmBytes);
  bool ended = sessionTurnEnd(turn, releaseAt);
  perfMark("turn_end");

  dspStreamReport(pcmBytes / sizeof(int16_t));

  if (!ended) {
    s_waiting = false;
    Serial.println("Mat phien giua luot — keu loi");
    cueError();
  } else {
    s_waitSince = millis();
    s_turnEndAt = s_waitSince;
  }
  perfReport();
  memReport("sau mot luot");
  // 🔴 Cho viec chup xong han truoc khi nhan luot / lenh moi: no con dang ghi
  // bo dem anh.
  while (liveJobState() == LIVE_JOB_BUSY) vTaskDelay(5 / portTICK_PERIOD_MS);
  // Anh KHONG tra o day: task mang co the van dang day no. photoCapture() cua
  // luot sau tu tra, va luot sau chi chup khi duong len da ranh (o tren).
}

void audioSimulatePress(unsigned long holdMs) {
  runTurn(true, holdMs);
}

// ============================================================================
// Cuoc goi (FIRMWARE_ENDPOINTS muc 16)
// ============================================================================
// Bam nut khi dang co cuoc goi: KHONG phai mot luot hoi. Server bo qua
// turn_start khi ringing_out/active, nen gui turn_start luc nay chi lam nguoi
// dung tuong may lien.
static void onCallPress() {
  pqFlush();                  // dung cau "Me dang goi. Bam nut de nghe." dang doc
  char id[64];
  portENTER_CRITICAL(&s_callMux);
  memcpy(id, s_callId, sizeof(id));
  portEXIT_CRITICAL(&s_callMux);

  if (!sessionReady()) {
    sessionKick();
    cueError();
  } else if (s_call == CALL_RING_IN) {
    Serial.println("\n===== BAM NUT: NGHE MAY =====");
    sessionCallAnswer(id);
  } else {
    // ringing_out (ke ca chuoi khan cap) hoac active: cup / huy.
    Serial.println("\n===== BAM NUT: CUP MAY =====");
    s_hangupAt   = millis();
    s_hangupSent = true;
    sessionCallHangup(id);
  }
  waitRelease();
}

// Vong song cong: moi vong doc DUNG mot khoi mic (~31.6 ms, nhip cua ca vong),
// nen + gui 0x05, roi phat DUNG mot khoi tieng dau kia. Chay toi khi cuoc goi
// het, nguoi dung bam cup, hoac socket rot.
//
// Lenh Serial KHONG chay trong luc goi: lenh chan doan dung chung recBuf[] va
// I2S voi vong nay.
//
// 🔴 Chua co khu vong (AEC): mic nghe ca tieng loa, nen dau kia nghe lai giong
// minh tre ~0.3-0.5 s. Spec muc 16.4 cung ghi AEC "chua kiem".
static void runCall() {
  Serial.println("\n===== DANG GOI =====");
  pqFlush();                  // server da dung moi cau dang doc (muc 16.2)
  livePause(true);            // muc 16.2: ngung 0x04 khi active

  // sendBuf lam vong mic. Luot hoi truoc (neu con) phai day xong truoc.
  unsigned long t = millis();
  while (!sessionUplinkIdle() && millis() - t < 1000)
    vTaskDelay(10 / portTICK_PERIOD_MS);

  adpcmEncReset(g_enc);
  dspStreamBegin();
  sessionCallMicOpen(sendBuf, sendCap);
  playerCallBegin();

  uint8_t       out[ADPCM_BLOCK_BYTES];
  uint32_t      sent = 0, dropped = 0;
  bool          pressed = false;
  unsigned long t0 = millis();

  while (s_call == CALL_ACTIVE && !s_hangupSent && sessionReady() && !s_dropAll) {
    if (btnDown() && millis() - s_releasedAt >= PRESS_GAP_MS) {
      vTaskDelay(30 / portTICK_PERIOD_MS);      // loc nhieu nut; DMA loa con ~240 ms
      if (btnDown()) { pressed = true; break; }
    }
    size_t n = recordBlock(recBuf, ADPCM_BLOCK_SAMPLES);
    if (n) {
      dspStreamPrep(0, n);
      size_t b = adpcmEncodeBlock(g_enc, recBuf, n, out);
      if (sessionCallMicPush(out, b)) sent++;
      else                            dropped++;
    }
    playerCallStep();
  }

  sessionCallMicClose();
  playerCallEnd();
  livePause(false);
  Serial.printf("Het vong goi sau %lu s: mic %u khoi, bo %u khoi\n",
                (millis() - t0) / 1000, (unsigned)sent, (unsigned)dropped);

  // Cup SAU khi da tra loa: giu nut ma loa con mo thi DMA can va re.
  if (pressed) onCallPress();
}

// ============================================================================
static void checkReplyWait() {
  if (!s_waiting) return;
  if (s_gotReply || s_rejected) { s_waiting = false; return; }
  if (s_lost) {
    s_waiting = false;
    Serial.println("Socket rot khi dang cho tra loi — bam lai sau khi noi lai");
    cueError();
    return;
  }
  // Dong ho chi chay khi luot da RA KHOI kinh. Duong len khung 10 s thi server
  // chua co gi de tra loi — keu loi luc do la oan, con nguoi dung bam lai thi
  // huy mat luot dang toi.
  if (!sessionUplinkIdle()) {
    if (millis() - s_turnEndAt > UPLINK_FAIL_MS) {
      s_waiting = false;
      Serial.printf("Duong len ket qua %lu s sau nha nut — keu loi (mang yeu?)\n",
                    UPLINK_FAIL_MS / 1000);
      cueError();
      return;
    }
    s_waitSince = millis();
    return;
  }
  if (millis() - s_waitSince > REPLY_TIMEOUT_MS) {
    s_waiting = false;
    Serial.printf("Qua %lu s khong co reply cho %s — keu loi\n",
                  REPLY_TIMEOUT_MS / 1000, s_waitTurn);
    cueError();
  }
}

static void maybeRestart() {
#if RESTART_ON_TLS_STARVE
  if (sessionReady() || sessionFailStreak() < RESTART_FAILS) return;
  if (s_waiting || playerActive() || !pqEmpty() || s_call != CALL_NONE) return;
  if (WiFi.status() != WL_CONNECTED) return;      // mang hong thi restart vo ich
  size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (big >= TLS_MIN_BLOCK) return;
  Serial.printf("TLS hong %u lan lien, khoi lien RAM noi %u B < %u B — khoi dong lai\n",
                (unsigned)sessionFailStreak(), (unsigned)big, (unsigned)TLS_MIN_BLOCK);
  delay(200);
  ESP.restart();
#endif
}

static void audioTask(void *arg) {
  for (;;) {
    // Lenh chan doan qua Serial. Xem serial_console.h.
    consolePoll();

    if (s_dropAll) { s_dropAll = false; pqFlush(); }

    if (btnDown() && millis() - s_releasedAt >= PRESS_GAP_MS) {
      vTaskDelay(30 / portTICK_PERIOD_MS);      // loc nhieu nut
      if (btnDown()) {
        if (s_call != CALL_NONE) onCallPress();
        else                     runTurn(false, 0);
        continue;
      }
    }

    if (s_call == CALL_ACTIVE && !s_hangupSent && sessionReady()) {
      runCall();
      continue;
    }

    // Phat moi thu dang co. Tra ve ngay khi hang rong; bam nut thi tra ve
    // ngay — vong sau bat duoc nut va mo luot moi.
    playerPump(stopPlayback);

    checkReplyWait();
    maybeRestart();
    vTaskDelay(10 / portTICK_PERIOD_MS);        // vTaskDelay, KHONG delay()
  }
}

// ============================================================================
// Khoi tao — goi sau startCameraServer()
// ============================================================================
bool startAudio() {
  pinMode(BTN, INPUT_PULLUP);
#if BTN_ALT >= 0
  pinMode(BTN_ALT, INPUT_PULLUP);
#endif

  // Nut khong duoc phep dang bam luc khoi dong. Neu doc ra dang bam thi gan
  // nhu chac chan la chap day.
  delay(5);                     // cho dien tro keo len on dinh
  if (btnPressedRaw()) {
    Serial.printf("CANH BAO: GPIO%d dang o muc thap NGAY LUC KHOI DONG.\n", BTN);
    Serial.println("Nut dang bi ket hoac day tin hieu cham GND. May se tu");
    Serial.println("kich hoat lien tuc cho toi khi sua day.");
  }

  flashLedBegin();

  memReport("truoc khi cap phat audio");

  if (!audioBuffersAlloc()) return false;
  pqBegin(stageBuf, stageCap);

  if (!i2sBegin()) {
    audioBuffersFree();         // tra lai vai tram KB cho camera
    return false;
  }

  playerSetPlayedHandler(onPlayed);
  liveBegin(liveSend);

  // Ghim core 1: core 0 dang lo Wi-Fi/TCP + task wssess. Priority 1 = duoi httpd.
  if (xTaskCreatePinnedToCore(audioTask, "audio", 12288, NULL, 1, NULL, 1) != pdPASS) {
    Serial.println("Khong tao duoc task audio");
    audioBuffersFree();
    return false;
  }

  memReport("sau khi cap phat audio — day la muc nen thuc te");

  Serial.printf("Audio san sang (toi da %u giay/luot).\n",
                (unsigned)(recMaxSamp / SR));
  Serial.printf("Giu nut GPIO%d (hoac BOOT GPIO%d) de chup + thu. Go 'v' xem phien, 'r' xem bo nho, 'l' do muc mic.\n",
                BTN, BTN_ALT);
  return true;
}
