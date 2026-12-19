// ============================================================================
// VisionCare — camera OCR + mo ta canh + tra loi bang giong noi
// ============================================================================
// File nay CHI lo trinh tu khoi dong va viec trong chung Wi-Fi. Moi chi tiet
// nam trong src/, moi thu muc mot viec:
//
//   src/camera/  bat camera, nap profile cam bien, chup anh de gui
//   src/net/     Wi-Fi, phien WebSocket /v2/session voi server
//   src/web/     web server xem truc tiep va chinh cam bien
//   src/audio/   I2S, thu mic, nen/giai ADPCM, hang phat, phat ra loa
//   src/diag/    cac lenh chan doan go qua Serial
//   src/util/    tien ich chung
//
// Ten + mat khau Wi-Fi o secrets.h. Endpoint, chan GPIO o app_config.h.
// Chon model camera o board_config.h.
// ============================================================================
#include <Arduino.h>
#include <WiFi.h>

#include "app_config.h"
#include "src/audio/audio_service.h"
#include "src/camera/camera_device.h"
#include "src/camera/camera_tuning.h"
#include "src/net/wifi_manager.h"
#include "src/web/web_led.h"
#include "src/web/web_server.h"

// ================================== Wi-Fi ==================================
// NGUON DUY NHAT cua ten mang va mat khau la secrets.h (khong commit). Lan dau:
// chep secrets.example.h thanh secrets.h roi dien. Doi mang thi sua file do va
// nap lai firmware.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "Chua co secrets.h — chep secrets.example.h thanh secrets.h, neu khong kinh khong vao duoc mang"
#include "secrets.example.h"
#endif

const char* WIFI_SSID     = SECRET_WIFI_SSID;
const char* WIFI_PASSWORD = SECRET_WIFI_PASSWORD;
// ===========================================================================

void setup() {
  // 🔴 Serial KHONG duoc cho nguoi doc. Cam USB ma khong mo monitor thi moi lan
  // in treo toi 2 s (core: 20 x 100 ms), ngay tren task doc nut va task mang:
  // bam nut tre, khong an, turn_end di cham 2 s (do 2026-12-12). Timeout 0 =
  // khong ai doc thi bo log. Dem 2 KB de log khong bi cut khi co doc (4 KB thi
  // khoi RAM lien tut sat muc TLS can).
  Serial.setTxBufferSize(2048);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  // Tat log noi bo cua core (Wi-Fi, lwip, camera...): chung chi lam ngap console.
  // Loi that van co dong Serial.print rieng cua tung khoi.
  Serial.setDebugOutput(false);

  delay(1000);

  Serial.println("\n=== YOUR EYES ===");

  // 🔴 Camera hong KHONG duoc dung ca may (sua 2026-12-16). Truoc day `return`
  // o day: thay module camera loi la mat luon Wi-Fi, phien, nut, mic, loa — va
  // dong bao loi in trong 1-2 s dau, luc PC chua kip mo cong, nen board trong
  // nhu chet han. Gio chay tiep: luot hoi chi gui tieng ("Khong co anh"), chi
  // bo web server (khong co gi de stream). loop() nhac loi camera moi 30 s.
  bool camOk = cameraStart();

  webLedBegin();

  // Mat Wi-Fi thi KHONG return: nut bam, mic va loa van phai hoat dong,
  // va loop() ben duoi se tu ket noi lai khi song quay ve.
  bool wifiOk = wifiConnect(30000);

  // 🔴 Mo phien WS NGAY BAY GIO, truoc startCameraServer() va startAudio().
  // mbedtls can ~45 KB RAM noi LIEN; sau khi httpd + audio lay phan cua chung
  // thi khoi lien lon nhat da do duoc chi con 31-35 KB. Phien nay duoc GIU suot,
  // nen day la lan bat tay duy nhat trong ca doi may — phai cho no luc RAM con
  // thoang nhat.
  //
  // "Bat nguon la chay": khong co nut bat, khong cho ai bam gi — co dien la
  // kinh tu noi Wi-Fi, tu mo phien, tu noi lai khi rot. Mat Wi-Fi luc nay cung
  // goi: task phien tu cho mang roi tu noi.
  startSession();

  if (wifiOk && camOk) {
    startCameraServer();

    Serial.print("Web: http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(camOk ? "Bo qua web server vi chua co mang"
                         : "Bo qua web server vi camera hong");
  }

  // Goi SAU startCameraServer() de camera va httpd chiem RAM truoc;
  // phan PSRAM con lai moi la phan audio that su duoc dung.
  if (!startAudio()) {
    Serial.println("Audio KHONG khoi dong duoc — camera van chay binh thuong");
  }
}

void loop() {
  // Web server va camera chay trong task rieng, audio o task "audio" (core 1),
  // phien WS o task "wssess" (core 0) — task do tu noi lai socket khi Wi-Fi ve.
  // Loop chi con viec trong chung Wi-Fi.
  static bool serverStarted = (WiFi.status() == WL_CONNECTED);

  if (!cameraIsReady()) {
    // Nhac lai: dong loi luc khoi dong thuong bi mat (PC mo cong cham hon).
    static unsigned long lastWarn = 0;
    if (!lastWarn || millis() - lastWarn > 30000) {
      lastWarn = millis();
      Serial.println("CAMERA HONG (init that bai) — luot hoi chi gui tieng. Kiem cap/module camera.");
    }
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Mat WiFi — dang ket noi lai...");
    WiFi.disconnect();

    if (wifiConnect(20000) && !serverStarted && cameraIsReady()) {
      // Lan dau vao duoc mang sau khi setup() that bai: gio moi co IP
      // de web server bind vao.
      startCameraServer();
      serverStarted = true;

      Serial.print("Mo trinh duyet: http://");
      Serial.println(WiFi.localIP());
    }
  }

  delay(10000);
}
