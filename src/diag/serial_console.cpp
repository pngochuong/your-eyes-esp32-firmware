#include "serial_console.h"

#include "audio_diag.h"
#include "../audio/audio_cues.h"
#include "../audio/audio_service.h"
#include "../audio/hazard_cues.h"
#include "camera_diag.h"
#include "../camera/camera_device.h"
#include "../camera/camera_live.h"
#include "../net/device_session.h"
#include "../net/device_token.h"
#include "../net/wifi_manager.h"
#include "../util/perf_probe.h"

#include "soc/rtc_cntl_reg.h"

// Lenh '=': nap token vao NVS. Doc phan con lai cua dong.
//
// 🔴 KHONG in token, ke ca mot phan — spec cam (FIRMWARE_ENDPOINTS muc 1, buoc
// 1) va log Serial hay bi dan vao chat/issue. Chi in do dai.
static void readToken() {
  char buf[DEVICE_TOKEN_MAX + 2];
  size_t n = 0;
  unsigned long t = millis();
  // Cho co gioi han: day la task audio, cho vo han la nut chet theo.
  while (millis() - t < 3000) {
    if (!Serial.available()) { vTaskDelay(5 / portTICK_PERIOD_MS); continue; }
    int c = Serial.read();
    if (c == '\n' || c == '\r') break;
    if (n < sizeof(buf) - 1) buf[n++] = (char)c;
    t = millis();
  }
  buf[n] = 0;
  // Bo khoang trang hai dau — dan tu .env hay dinh dau cach cuoi.
  char *s = buf;
  while (*s == ' ' || *s == '\t') s++;
  size_t len = strlen(s);
  while (len && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = 0;

  if (len > DEVICE_TOKEN_MAX) {
    Serial.printf("Token dai %u ky tu, qua tran %u — KHONG luu\n",
                  (unsigned)len, (unsigned)DEVICE_TOKEN_MAX);
  } else if (tokenSave(s)) {
    Serial.printf("Da %s token (%u ky tu) vao NVS — mo lai phien\n",
                  len ? "luu" : "xoa", (unsigned)len);
    sessionKick();
  } else {
    Serial.println("Ghi NVS HONG — token khong doi");
  }
  memset(buf, 0, sizeof(buf));
}

// Lenh '!': khoi dong lai thang vao ROM download de nap firmware tu xa.
//
// 🔴 Nap qua cau RFC2217 (server -> ssh -> esp_rfc2217_server -> COMx) KHONG
// reset vao download duoc: chuoi DTR/RTS di qua mang bi tre nen lech nhip
// ("Wrong boot mode 0xa"), con bam BOOT+RST thi USB rot va cau giu cong chet
// (ClearCommError). Reset MEM thi khoi USB-Serial/JTAG khong bi reset — cong
// COM giu nguyen, esptool noi vao bang --before no-reset.
static void rebootToDownload() {
  Serial.println("Khoi dong lai vao che do nap (download) — nap bang --before no-reset");
  Serial.flush();
  delay(100);
  REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
  esp_restart();
}

// Kiem bang chon clip hazard (khong can loa), roi day ba ca bien vao loa:
// muc 3 thieu huong, muc 3 huong la + nhan la, muc 1.
static void hazardSelfTest() {
  Serial.println("\n===== KIEM BANG CHON CLIP HAZARD =====");
  struct Case { int level; const char *dir; const char *want; };
  static const Case cases[] = {
    { 1, "left",   "hazard_1" },
    { 2, "left",   "hazard_1 dir_left" },
    { 2, "center", "hazard_1 dir_center" },
    { 2, "right",  "hazard_1 dir_right" },
    { 2, "",       "hazard_1" },
    { 3, "center", "hazard_1 dir_center stop_now" },
    { 3, "",       "hazard_1 stop_now" },
    { 3, "up",     "hazard_1 stop_now" },
    { 0, "left",   "hazard_1" },
    { 9, "right",  "hazard_1 dir_right stop_now" },
  };
  int fail = 0;
  for (const Case &k : cases) {
    const char *ids[HAZARD_MAX_CUES];
    int n = hazardCueIds(k.level, k.dir, ids);
    char got[80] = "";
    bool clipsOk = true;
    for (int i = 0; i < n; i++) {
      if (i) strlcat(got, " ", sizeof(got));
      strlcat(got, ids[i], sizeof(got));
      if (!cueFind(ids[i])) clipsOk = false;
    }
    bool ok = !strcmp(got, k.want) && clipsOk;
    if (!ok) fail++;
    Serial.printf("  %s muc %d dir=%-6s -> %s%s\n", ok ? "OK " : "SAI", k.level,
                  k.dir[0] ? k.dir : "-", got, clipsOk ? "" : "  (thieu clip trong flash)");
  }
  Serial.printf("Ket qua: %d/%d dat\n", (int)(sizeof(cases) / sizeof(cases[0])) - fail,
                (int)(sizeof(cases) / sizeof(cases[0])));
  Serial.println("Phat ca bien: muc 3 khong huong, muc 3 huong 'up' nhan la, muc 1");
  audioSimulateHazard(3, "", "");
  audioSimulateHazard(3, "up", "xyz_new_label");
  audioSimulateHazard(1, "left", "person");
}

bool consolePressPending() {
  if (!Serial.available()) return false;
  int c = Serial.peek();
  return c == 'p' || c == 'P';
}

void consolePoll() {
  if (!Serial.available()) return;

  int c = Serial.read();

  if (c == '=') {
    readToken();
  } else if (c == '!') {
    rebootToDownload();
  } else if (c == 'm' || c == 'M') {
    diagSlotCompare();
  } else if (c == 't' || c == 'T') {
    diagSpeakerTone();
  } else if (c == 'k' || c == 'K') {
    diagAmpHold(30);
  } else if (c == 'w' || c == 'W') {
    Serial.println("\n===== KIEM TRA MANG =====");
    wifiSelfTest();
    sessionPrintStatus();
  } else if (c == 'v' || c == 'V') {
    Serial.println("\n===== PHIEN WEBSOCKET =====");
    sessionPrintStatus();
    livePrintStatus();
  } else if (c == 'b' || c == 'B') {
    // Nghe thu tieng loi canh tieng "da nhan" cua server. Nguoi dung khiem thi
    // phai phan biet duoc chung khi chi nghe mot lan.
    Serial.println("\n===== NGHE THU TIENG BAO =====");
    Serial.println("tieng loi (bip bip 400 Hz)");
    cueError();
  } else if (c == 'p' || c == 'P') {
    // 'P' = 6 s cho cau dai (lenh nhan tin, chi duong co dia chi).
    audioSimulatePress(c == 'P' ? 6000 : 3000);
  } else if (c == 'i' || c == 'I') {
    Serial.println("\n===== DAY LEN BANG GOI NHO (512 B, NoDelay) =====");
    wifiUploadTest(200 * 1024, 512, true);
  } else if (c == 'd' || c == 'D') {
    Serial.println("\n===== DO TOC DO TAI VE (khong TLS, host khac) =====");
    wifiDownloadTest();
  } else if (c == 'u' || c == 'U') {
    Serial.println("\n===== DO TOC DO DAY LEN WAN (khong TLS) =====");
    wifiUploadTest(200 * 1024, 4096, false);
  } else if (c == 's' || c == 'S') {
    Serial.println("\n===== QUET SONG WIFI =====");
    wifiScanReport();
  } else if (c == 'l' || c == 'L') {
    diagMicLevel();
  } else if (c == 'n' || c == 'N') {
    diagNoiseVsCamera();
  } else if (c == 'x' || c == 'X') {
    cameraRawClockStep();
  } else if (c == 'g' || c == 'G') {
    // Gia lap `cam` di duong (khong qua server) de do fps va anh luot sau khi
    // doi co. Go lan nua de tat.
    if (liveKind() == LIVE_NONE) liveCam(LIVE_NAV, FRAMESIZE_QVGA, 15, 15);
    else                         liveStop();
  } else if (c == 'c' || c == 'C') {
    // photoCapture() tra anh cu truoc khi chup — ma anh cu co the dang duoc
    // task mang day len. Cho duong len ranh moi chup.
    if (!sessionUplinkIdle()) Serial.println("Duong len dang day anh — thu lai sau");
    else                      diagCaptureTest();
  } else if (c == 'h') {
    // Hai khung mau cua FIRMWARE_ENDPOINTS 16/12. Ky vong: bip + "Ben trai.",
    // roi bip + "Phia truoc." + "Dung lai.".
    Serial.println("\n===== GIA LAP HAZARD (2 khung mau) =====");
    audioSimulateHazard(2, "left", "pole");
    audioSimulateHazard(3, "center", "motorbike");
  } else if (c == 'H') {
    hazardSelfTest();
  } else if (c == 'z' || c == 'Z') {
    Serial.println("\n===== GIA LAP 2 CLIP KHAN 0x05 (hazard_3 roi stop_now) =====");
    audioSimulateUrgentClip();
  } else if (c == 'r' || c == 'R') {
    memReport("theo yeu cau");
  }
}
