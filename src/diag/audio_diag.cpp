#include "audio_diag.h"

#include <math.h>
#include <WiFi.h>
#include "esp_camera.h"

#include "../audio/audio_buffers.h"
#include "../audio/audio_i2s.h"
#include "../audio/audio_player.h"
#include "../audio/audio_recorder.h"
#include "../camera/camera_device.h"
#include "../../app_config.h"

// -------------------------------------------------------- do meo tieng loa
// Goertzel: nang luong tai DUNG mot tan so, khong phai lam ca FFT. Re, chinh
// xac, va chi can vai dong.
static double goertzel(const int16_t *x, size_t n, double freq) {
  double w     = 2.0 * PI * freq / (double)SR;
  double coeff = 2.0 * cos(w);
  double s1 = 0.0, s2 = 0.0;

  for (size_t i = 0; i < n; i++) {
    double s0 = (double)x[i] + coeff * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  double mag2 = s1 * s1 + s2 * s2 - coeff * s1 * s2;
  return (mag2 > 0 ? sqrt(mag2) : 0.0) / ((double)n / 2.0);
}

// Phat sin 440 Hz ra loa VA thu lai bang mic cung luc, roi do ty le hai so
// voi song co ban. Day la phep do khach quan thay cho viec nghe bang tai:
//   THD thap o moi muc          -> loa/amp tot, re den tu cho khac
//   THD tang manh theo bien do  -> sut nguon hoac amp qua tai (thieu tu loc)
//   THD cao o moi muc           -> loa hong hoac qua nho so voi cong suat
// Ngoai ra so "co ban" cho biet bien do ra co TANG TUYEN TINH theo % khong;
// khong tang nua la da cham tran.
//
// 400 mau o 16 kHz = dung 11 chu ky cua 440 Hz, nen lap lai lien mach khong
// co diem gay pha.
static void distortionTest(int pct) {
  const uint32_t F     = 440;
  const size_t   TONEN = 400;
  const size_t   RECN  = SR / 2;              // thu 0.5 s

  int16_t tone[TONEN];
  for (size_t i = 0; i < TONEN; i++)
    tone[i] = (int16_t)(sinf(2.0f * (float)PI * F * (float)i / (float)SR)
                        * (pct / 100.0f) * 32000.0f);

  size_t got = 0;
  unsigned long t0 = millis();

  while (got < RECN && millis() - t0 < 3000) {
    size_t w = 0, r = 0;
    i2s_channel_write(i2sTx, tone, sizeof(tone), &w, 200 / portTICK_PERIOD_MS);
    i2s_channel_read(i2sRx, (uint8_t *)(recBuf + got), sizeof(tone), &r,
                     200 / portTICK_PERIOD_MS);
    got += r / sizeof(int16_t);
  }

  if (got < SR / 5) { Serial.println("  thu khong du de do"); return; }

  // Bo 1/3 dau: loa con dang len tieng va AEC cua mic con dang chinh.
  size_t skip = got / 3;
  const int16_t *x = recBuf + skip;
  size_t n = got - skip;

  // Quet ca DUOI tan so goc, khong chi cac hai bac tren. Ly do: neu driver
  // rai mau xen ke hai khe thay vi nhan doi, tan so ra bi CHIA DOI — luc do
  // do o 440 Hz se thay gan nhu khong co gi, ma nang luong that nam o 220.
  // Chi do cac hai bac tren thi khong bao gio phat hien duoc loi kieu do.
  const double f[] = { 110, 220, 330, 440, 550, 660, 880, 1320 };
  double m[8];
  double peak = 0;
  int    peakI = 0;

  for (int i = 0; i < 8; i++) {
    m[i] = goertzel(x, n, f[i]);
    if (m[i] > peak) { peak = m[i]; peakI = i; }
  }

  Serial.printf("  %3d%%:", pct);
  for (int i = 0; i < 8; i++) Serial.printf(" %.0f=%.0f", f[i], m[i]);
  Serial.printf("   | dinh o %.0f Hz\n", f[peakI]);
}

// ============================================================================
// 'm' — so sanh cach ghi khe I2S
// ============================================================================
void diagSlotCompare() {
  // Nghe thu HAI kieu ghi khe, ngay sat nhau, de tai so sanh truc tiep.
  // Doi khe phai init lai kenh TX; RX khong dung toi nen khong anh huong.
  Serial.println("\n===== SO SANH CACH GHI KHE =====");
  i2s_channel_disable(i2sRx);

  // 🔴 Dung reconfig_std_slot, KHONG dung init_std_mode lan hai: IDF tra
  // loi "the channel has initialized already" va kenh ket o trang thai
  // da tat. Kenh phai DANG TAT khi reconfig.
  for (int k = 0; k < 2; k++) {
    bool both = (k == 1);
    i2sTxCfg.slot_cfg.slot_mask = both ? I2S_STD_SLOT_BOTH : I2S_STD_SLOT_LEFT;

    i2s_channel_disable(i2sTx);
    esp_err_t re = i2s_channel_reconfig_std_slot(i2sTx, &i2sTxCfg.slot_cfg);
    i2s_channel_enable(i2sTx);

    if (re != ESP_OK) {
      Serial.printf("Doi khe that bai: %s\n", esp_err_to_name(re));
      break;
    }
    i2sTxSlotBoth = both;

    Serial.printf("  [%c] %s — nghe ky\n", 'A' + k,
                  both ? "CA HAI khe (dang dung)" : "CHI khe TRAI (kieu cu)");
    playTone(440, 0.7f, 1500);
    i2sWriteSilence(500);
  }

  // Tra ve cau hinh dang dung.
  i2sTxCfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
  i2s_channel_disable(i2sTx);
  i2s_channel_reconfig_std_slot(i2sTx, &i2sTxCfg.slot_cfg);
  i2s_channel_enable(i2sTx);
  i2sTxSlotBoth = true;
  i2s_channel_enable(i2sRx);

  Serial.println("A = chi khe trai (cu), B = ca hai khe (moi).");
  Serial.println("Bao lai: cai nao TO hon, cai nao SACH hon?");
}

// ============================================================================
// 'k' — giu tin hieu I2S lien tuc de DO bang dong ho / oscilloscope
// ============================================================================
// Khac 't': khong co do meo, khong ngat quang, khong fade — sin 440 Hz phat
// LIEN TUC voi pha noi lien de co thoi gian dua dau do vao chan amp. Dung khi
// 't' im lang va can biet loi o phia ESP32 (khong ra xung) hay phia amp (co xung
// ma khong ra tieng).
//   BCLK (D3) / LRC (D4) khi dang chay: dong ho DC doc ~1.6 V (xung 50% duty)
//     -> doc 0 V hoac 3.3 V co dinh = ESP32 khong ra xung HOAC day dut/sai chan
//   DIN (D5): doc dao dong, thuong 0.5-2.5 V tuy mau
//   VIN amp ~5 V, SD ~ >1.4 V hoac de ho
// Dung khi co ky tu bat ky tren Serial, hoac het `sec` giay.
void diagAmpHold(int sec) {
  Serial.println("\n===== GIU TIN HIEU I2S LIEN TUC (de do dong ho) =====");
  Serial.printf("Phat sin 440 Hz bien do 70%% trong %d giay. Gui ky tu bat ky de dung.\n", sec);
  Serial.printf("Chan: BCLK=GPIO%d (D3)  LRC=GPIO%d (D4)  DIN=GPIO%d (D5)\n",
                (int)PIN_BCLK, (int)PIN_WS, (int)PIN_DOUT);
  Serial.println("Do bang dong ho (DC) so voi GND:");
  Serial.println("  BCLK, LRC ~1.6 V  = ESP32 dang ra xung dung");
  Serial.println("  0 V hoac 3.3 V co dinh = khong ra xung / day dut / sai chan");
  Serial.println("  VIN cua amp ~5 V, SD >1.4 V hoac de ho");

  static int16_t blk[320];                  // 20 ms moi khoi, noi pha lien tuc
  const float step = 2.0f * (float)PI * 440.0f / (float)SR;
  float phase = 0.0f;
  unsigned long t0 = millis();

  i2sWriteSilence(400);                     // moi day DMA truoc, tranh re luc vao
  while (millis() - t0 < (unsigned long)sec * 1000UL) {
    if (Serial.available()) { while (Serial.available()) Serial.read(); break; }
    for (size_t i = 0; i < sizeof(blk) / sizeof(blk[0]); i++) {
      blk[i] = (int16_t)(sinf(phase) * 0.7f * 32000.0f);
      phase += step;
      if (phase > 2.0f * (float)PI) phase -= 2.0f * (float)PI;
    }
    size_t put = 0, w;
    while (put < sizeof(blk)) {
      if (i2s_channel_write(i2sTx, (uint8_t *)blk + put, sizeof(blk) - put, &w,
                            1000 / portTICK_PERIOD_MS) != ESP_OK) {
        Serial.println("I2S ghi loi — dung");
        return;
      }
      put += w;
    }
  }
  i2sWriteSilence(300);
  Serial.println("Xong.");
}

// ============================================================================
// 't' — thu loa bang song sin
// ============================================================================
void diagSpeakerTone() {
  // Phat song sin SACH do chinh ESP32 sinh ra, tang dan bien do.
  // Muc dich: tach phan cung khoi phan mem.
  //   sin cung re            -> loi o amp/loa/nguon, khong phai du lieu
  //   re tang theo bien do   -> sut nguon hoac amp qua tai (thieu tu loc)
  //   re ngay ca khi im lang -> tieng nen cua amp class-D luon dong cat
  //   sin sach het           -> loi nam o file server gui hoac duong phat
  Serial.println("\n===== THU LOA BANG SONG SIN =====");
  Serial.println("Nghe ky va nho: RE bat dau tu muc nao?");

  i2s_channel_disable(i2sRx);
#if LOWER_WIFI_TX
  wifi_power_t txSaved = WiFi.getTxPower();
  WiFi.setTxPower(WIFI_POWER_11dBm);
#endif
  Serial.println("  [1] Im lang 2 giay — day la tieng nen cua amp");
  i2sWriteSilence(2000);

  const int pct[] = { 25, 50, 70, 100 };
  for (int k = 0; k < 4; k++) {
    Serial.printf("  [%d] Sin 440 Hz, bien do %d%%\n", k + 2, pct[k]);
    playTone(440, pct[k] / 100.0f, 1200);
    i2sWriteSilence(300);
  }

  // Do bang may thay vi nghe bang tai. Mic nam ngay canh loa nen thu
  // lai duoc chinh tieng loa vua phat; hai bac cao la meo do amp/loa
  // sinh ra, khong phai co trong tin hieu goc.
  Serial.println("\n  --- DO MEO TIENG (mic thu lai tieng loa) ---");
  Serial.println("  Giu yen, dung noi gi trong 8 giay toi.");
  // Quet ca cac muc RAT THAP. Neu tieng ra da ngung tang tu 10% thi amp
  // bao hoa ngay tu day — luc do moi viec chinh phan mem deu vo nghia,
  // van de nam o nguon hoac o loa.
  if (i2s_channel_enable(i2sRx) == ESP_OK) {
    const int lv[] = { 5, 10, 20, 40, 70, 100 };
    for (int k = 0; k < 6; k++) distortionTest(lv[k]);
    i2s_channel_disable(i2sRx);
  }

#if LOWER_WIFI_TX
  WiFi.setTxPower(txSaved);
#endif
  if (i2s_channel_enable(i2sRx) != ESP_OK)
    Serial.println("Khong bat lai duoc mic");

  Serial.println("Xong. Bao lai: re tu muc nao?");
}

// ============================================================================
// 'l' — do muc mic
// ============================================================================
void diagMicLevel() {
  Serial.println("\n===== DO MUC MIC (6 giay) =====");
  Serial.println("Im lang 1.5 s dau, sau do noi / vo tay.");
  Serial.println("  dc = muc DC trung binh, rms = tieng (da bo DC), dinh = mau lon nhat");

  int16_t blk[1000];                       // 62.5 ms moi khoi
  double  quiet = -1.0;
  int32_t allPeak = 0;
  long    zeroRun = 0;

  for (int step = 0; step < 24; step++) {  // 24 x 250 ms
    double sum = 0, sumSq = 0;
    int32_t peak = 0;
    size_t  cnt = 0;

    for (int k = 0; k < 4; k++) {
      size_t got = recordBlock(blk, 1000);
      for (size_t i = 0; i < got; i++) {
        sum += blk[i];
        int32_t a = blk[i] < 0 ? -(int32_t)blk[i] : (int32_t)blk[i];
        if (a > peak) peak = a;
        sumSq += (double)blk[i] * (double)blk[i];
      }
      cnt += got;
    }
    if (cnt < 1000) {
      Serial.println("  KHONG DOC DUOC MIC (timeout) — kiem tra chan PDM CLK/DATA");
      return;
    }
    double dc  = sum / (double)cnt;
    double var = sumSq / (double)cnt - dc * dc;
    double rms = var > 0 ? sqrt(var) : 0;
    if (peak == 0) zeroRun++; else zeroRun = 0;
    if (step < 6 && (quiet < 0 || rms < quiet)) quiet = rms;
    if (peak > allPeak) allPeak = peak;

    int bar = (int)(rms / 60.0);           // 60 don vi / dau '#'
    if (bar > 50) bar = 50;
    char line[64];
    for (int i = 0; i < bar; i++) line[i] = '#';
    line[bar] = 0;
    Serial.printf("  %2d dc=%6.0f rms=%6.1f dinh=%5ld |%s\n",
                  step, dc, rms, (long)peak, line);
  }

  Serial.printf("Nen im lang ~%.1f, dinh lon nhat %ld.\n", quiet, (long)allPeak);
  if (allPeak == 0)
    Serial.println("=> TOAN SO 0: mic khong ra du lieu. Thu doi slot_mask sang I2S_PDM_SLOT_RIGHT.");
  else if (allPeak < 300)
    Serial.println("=> Rat nho: mic song nhung can khuech dai (dsp tu nhan toi 64x).");
  else
    Serial.println("=> Mic hoat dong, co tin hieu.");
}

// ============================================================================
// 'n' — nen nhieu khi camera bat va khi camera tat
// ============================================================================
void diagNoiseVsCamera() {
  // Phep thu A/B: camera la nghi pham so mot cho nen nhieu tang gap 4
  // sau khi thay module 120 do cap 75mm. Cap FPC 75mm mang 8 duong du
  // lieu song song dap o 16 MHz — no la mot cai ang-ten. Tat han camera
  // roi do lai la biet ngay, khong phai doan.
  Serial.println("\n===== DO NEN NHIEU: CAMERA BAT vs TAT =====");
  Serial.println("Giu im lang trong 4 giay toi...");

  double onRms = measureNoiseOnly();
  Serial.printf("Camera BAT : nen nhieu = %.1f\n", onRms);

  esp_err_t de = esp_camera_deinit();
  if (de != ESP_OK) {
    Serial.printf("Khong tat duoc camera: %s\n", esp_err_to_name(de));
    return;
  }

  vTaskDelay(400 / portTICK_PERIOD_MS);   // cho rail on dinh lai
  double offRms = measureNoiseOnly();
  Serial.printf("Camera TAT : nen nhieu = %.1f\n", offRms);

  if (offRms > 0 && onRms > offRms * 1.5)
    Serial.printf("=> CAMERA LA NGUON NHIEU (gap %.1f lan). Tach day mic "
                  "ra xa cap FPC, hoac ha CAM_XCLK_HZ.\n", onRms / offRms);
  else
    Serial.println("=> Camera KHONG phai nguon nhieu. Tim o duong nguon mic.");

  Serial.println("Bat lai camera...");
  if (!cameraReinit()) Serial.println("LOI: khong bat lai duoc camera, hay reset board.");
}
