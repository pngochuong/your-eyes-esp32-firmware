// ============================================================================
// Test_XIAO_Pins — kiem chan XIAO ESP32S3 Sense va duong ra ampli MAX98357A
// ----------------------------------------------------------------------------
// Lo: (1) tung chan D0..D10: keo len / keo xuong / day ra doc lai,
//     (2) chap giua cac chan, (3) xung I2S tren D3/D4/D5 co ra dung tan so,
//     (4) mic on board co nghe thay loa khong.
// KHONG lo: camera, Wi-Fi, firmware chinh.
//
// Tu chay mot lan sau khi boot; gui ky tu bat ky tren Serial de chay lai.
// ============================================================================
#include <Arduino.h>
#include <math.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/i2s_pdm.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_reg.h"
#include "esp_cpu.h"

#define SR        16000
#define PIN_BCLK  GPIO_NUM_4   // D3
#define PIN_WS    GPIO_NUM_5   // D4
#define PIN_DOUT  GPIO_NUM_6   // D5
#define PIN_CLK   GPIO_NUM_42  // mic PDM on board
#define PIN_DATA  GPIO_NUM_41

struct Pin { const char *name; int gpio; const char *use; };
static const Pin PINS[] = {
  { "D0",   1, "nut" },      { "D1",   2, "trong" },    { "D2",   3, "strap" },
  { "D3",   4, "amp BCLK" }, { "D4",   5, "amp LRC" },  { "D5",   6, "amp DIN" },
  { "D6",  43, "TX0" },      { "D7",  44, "RX0" },      { "D8",   7, "trong/SD" },
  { "D9",   8, "trong/SD" }, { "D10",  9, "trong/SD" },
};
static const int N = sizeof(PINS) / sizeof(PINS[0]);
static bool isFree[N];   // chan khong bi mach ngoai giu muc -> duoc phep day

static void asInput(int g, gpio_pull_mode_t pull) {
  gpio_set_direction((gpio_num_t)g, GPIO_MODE_INPUT);
  gpio_set_pull_mode((gpio_num_t)g, pull);
}

// Day voi dong nho nhat: neu chan bi chap thi dong cung chi vai mA.
static void asOutput(int g, int level) {
  gpio_set_pull_mode((gpio_num_t)g, GPIO_FLOATING);
  gpio_set_level((gpio_num_t)g, level);
  gpio_set_direction((gpio_num_t)g, GPIO_MODE_INPUT_OUTPUT);
  gpio_set_drive_capability((gpio_num_t)g, GPIO_DRIVE_CAP_0);
}

static void testPins() {
  Serial.println("\n=== [1] TUNG CHAN: keo len / keo xuong / day ra doc lai ===");
  for (int i = 0; i < N; i++) {
    int g = PINS[i].gpio;
    gpio_reset_pin((gpio_num_t)g);
    asInput(g, GPIO_PULLUP_ONLY);   delay(5); int up = gpio_get_level((gpio_num_t)g);
    asInput(g, GPIO_PULLDOWN_ONLY); delay(5); int dn = gpio_get_level((gpio_num_t)g);
    isFree[i] = (up == 1 && dn == 0);

    Serial.flush(); delay(30);   // USB CDC tung rot mat mot dong
    Serial.printf("  %-3s GPIO%-2d %-9s PU=%d PD=%d  ", PINS[i].name, g, PINS[i].use, up, dn);
    if (isFree[i]) {
      asOutput(g, 1); delayMicroseconds(200); int hi = gpio_get_level((gpio_num_t)g);
      asOutput(g, 0); delayMicroseconds(200); int lo = gpio_get_level((gpio_num_t)g);
      asInput(g, GPIO_FLOATING);
      Serial.printf("OUT1=%d OUT0=%d  %s\n", hi, lo, (hi == 1 && lo == 0) ? "OK" : "LOI OUTPUT");
    } else if (up == 0 && dn == 0) {
      Serial.println("bi giu THAP (noi GND / tro keo xuong ngoai / chap) - khong day");
    } else if (up == 1 && dn == 1) {
      Serial.println("bi giu CAO (noi 3V3 / tro keo len ngoai / chap) - khong day");
    } else {
      Serial.println("doc nhieu bat thuong - khong day");
    }
  }
}

static void testShorts() {
  Serial.println("\n=== [2] CHAP GIUA CAC CHAN ===");
  int found = 0;
  for (int i = 0; i < N; i++) {
    if (!isFree[i]) continue;
    for (int level = 0; level <= 1; level++) {
      for (int j = 0; j < N; j++)
        if (j != i) asInput(PINS[j].gpio, level ? GPIO_PULLDOWN_ONLY : GPIO_PULLUP_ONLY);
      delay(2);
      asOutput(PINS[i].gpio, level);
      delay(2);
      for (int j = 0; j < N; j++) {
        if (j == i || !isFree[j]) continue;
        if (gpio_get_level((gpio_num_t)PINS[j].gpio) == level) {
          Serial.printf("  CHAP: %s -> %s (muc %d)\n", PINS[i].name, PINS[j].name, level);
          found++;
        }
      }
      asInput(PINS[i].gpio, GPIO_FLOATING);
    }
  }
  if (!found) Serial.println("  khong thay chan nao chap nhau (trong cac chan tu do)");
  for (int i = 0; i < N; i++) asInput(PINS[i].gpio, GPIO_FLOATING);
}

// ---------------------------------------------------------------- I2S
static i2s_chan_handle_t tx, rx;
static volatile int  toneHz  = 0;     // 0 = im lang
static volatile int  toneAmp = 0;

static void writerTask(void *) {
  static int16_t blk[160];            // 10 ms
  float ph = 0;
  for (;;) {
    int hz = toneHz, amp = toneAmp;
    for (int i = 0; i < 160; i++) {
      blk[i] = hz ? (int16_t)(sinf(ph) * amp) : 0;
      ph += 2.0f * (float)PI * hz / SR;
      if (ph > 2.0f * (float)PI) ph -= 2.0f * (float)PI;
    }
    size_t w;
    i2s_channel_write(tx, blk, sizeof(blk), &w, portMAX_DELAY);
  }
}

static bool i2sStart() {
  i2s_chan_config_t txc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  txc.auto_clear = true;
  i2s_chan_config_t rxc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  if (i2s_new_channel(&txc, &tx, NULL) != ESP_OK) return false;
  if (i2s_new_channel(&rxc, NULL, &rx) != ESP_OK) return false;

  i2s_std_config_t sc = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(SR),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                    I2S_SLOT_MODE_MONO),
    .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = PIN_BCLK, .ws = PIN_WS,
                  .dout = PIN_DOUT, .din = I2S_GPIO_UNUSED,
                  .invert_flags = { false, false, false } },
  };
  sc.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;

  i2s_pdm_rx_config_t pc = {
    .clk_cfg  = I2S_PDM_RX_CLK_DEFAULT_CONFIG(SR),
    .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                               I2S_SLOT_MODE_MONO),
    .gpio_cfg = { .clk = PIN_CLK, .din = PIN_DATA, .invert_flags = { false } },
  };
  pc.slot_cfg.slot_mask = I2S_PDM_SLOT_LEFT;

  if (i2s_channel_init_std_mode(tx, &sc) != ESP_OK) return false;
  if (i2s_channel_init_pdm_rx_mode(rx, &pc) != ESP_OK) return false;
  if (i2s_channel_enable(tx) != ESP_OK) return false;
  if (i2s_channel_enable(rx) != ESP_OK) return false;
  xTaskCreatePinnedToCore(writerTask, "wr", 4096, NULL, 5, NULL, 0);
  return true;
}

// Dem canh ngay tren pad: bat them duong vao, duong ra I2S giu nguyen.
static void measurePin(int g, const char *name, float expectHz) {
  gpio_ll_input_enable(&GPIO, (gpio_num_t)g);
  const uint32_t mhz = getCpuFrequencyMhz();
  const uint32_t window = mhz * 5000;   // 5 ms
  uint32_t edges = 0, high = 0, total = 0;

  portDISABLE_INTERRUPTS();
  uint32_t prev = (REG_READ(GPIO_IN_REG) >> g) & 1;
  uint32_t t0 = esp_cpu_get_cycle_count();
  while (esp_cpu_get_cycle_count() - t0 < window) {
    uint32_t v = (REG_READ(GPIO_IN_REG) >> g) & 1;
    edges += v ^ prev;
    high  += v;
    total++;
    prev = v;
  }
  portENABLE_INTERRUPTS();

  float hz = edges / 2.0f / 0.005f;
  Serial.printf("  %-9s GPIO%d: %8.0f Hz, muc cao %3.0f%%", name, g, hz,
                100.0f * high / (total ? total : 1));
  if (expectHz > 0)
    Serial.printf("  (can %.0f Hz) %s\n", expectHz,
                  fabsf(hz - expectHz) < expectHz * 0.05f ? "OK" : "SAI");
  else
    Serial.println(edges ? "  co du lieu" : "  dung yen");
}

static double goertzel(const int16_t *x, size_t n, double f) {
  double c = 2.0 * cos(2.0 * PI * f / SR), s1 = 0, s2 = 0, mean = 0;
  for (size_t i = 0; i < n; i++) mean += x[i];
  mean /= n;
  for (size_t i = 0; i < n; i++) {
    double s0 = (x[i] - mean) + c * s1 - s2;
    s2 = s1; s1 = s0;
  }
  double m = s1 * s1 + s2 * s2 - c * s1 * s2;
  return (m > 0 ? sqrt(m) : 0) / (n / 2.0);
}

static int16_t mic[SR / 2];

static size_t recordMic() {
  size_t got = 0, r = 0;
  // Bo 250 ms dau: DMA con du lieu cu, loa con dang len tieng.
  for (int i = 0; i < 4; i++) i2s_channel_read(rx, mic, SR / 8, &r, 500);
  while (got < sizeof(mic)) {
    if (i2s_channel_read(rx, (uint8_t *)mic + got, sizeof(mic) - got, &r, 1000) != ESP_OK) break;
    got += r;
  }
  return got / sizeof(int16_t);
}

// So tho cua mic: phan biet "mic chet / toan 0" voi "mic song nhung khong nghe loa".
static void micRaw(const char *tag) {
  size_t n = recordMic();
  int lo = 32767, hi = -32768;
  double sum = 0, sq = 0;
  for (size_t i = 0; i < n; i++) {
    if (mic[i] < lo) lo = mic[i];
    if (mic[i] > hi) hi = mic[i];
    sum += mic[i];
    sq  += (double)mic[i] * mic[i];
  }
  double dc = n ? sum / n : 0, var = n ? sq / n - dc * dc : 0;
  Serial.printf("  mic %-5s: %u mau, min=%d max=%d dc=%.0f rms=%.1f\n", tag,
                (unsigned)n, lo, hi, dc, var > 0 ? sqrt(var) : 0.0);
  Serial.flush();
}

static void testI2s() {
  Serial.println("\n=== [3] XUNG I2S RA AMPLI (do tai pad ESP32) ===");
  toneHz = 1000; toneAmp = 16000; delay(500);
  measurePin(PIN_BCLK, "BCLK D3", SR * 32.0f);
  measurePin(PIN_WS,   "LRC  D4", SR);
  measurePin(PIN_DOUT, "DIN  D5", 0);
  toneHz = 0; delay(500);
  Serial.println("  khi im lang:");
  measurePin(PIN_DOUT, "DIN  D5", 0);

  Serial.println("\n=== [4] LOA -> MIC ON BOARD (giu yen, dat loa gan board) ===");
  toneHz = 0; delay(400);
  micRaw("im");
  toneHz = 1000; toneAmp = 12000; delay(200);
  micRaw("phat");
  toneHz = 0;
  const int freqs[] = { 600, 1000, 2000 };
  int heard = 0;
  for (int k = 0; k < 3; k++) {
    toneHz = 0; delay(400);
    size_t n = recordMic();
    if (n < SR / 8) { Serial.println("  khong doc duoc mic"); return; }
    double quiet = goertzel(mic, n, freqs[k]);
    toneHz = freqs[k]; toneAmp = 12000; delay(200);
    n = recordMic();
    double loud = goertzel(mic, n, freqs[k]);
    toneHz = 0;
    double ratio = loud / (quiet > 1.0 ? quiet : 1.0);
    Serial.printf("  %4d Hz: im=%7.1f  phat=%7.1f  gap %6.1f lan  %s\n",
                  freqs[k], quiet, loud, ratio, ratio > 8 ? "NGHE THAY" : "khong ro");
    if (ratio > 8) heard++;
  }
  Serial.println(heard >= 2 ? "  => AMPLI + LOA RA TIENG"
                            : "  => mic khong nghe thay loa (day/nguon amp/loa, hoac loa xa)");

  Serial.println("\n  Nghe bang tai: 3 tieng bip 1000 Hz tang dan");
  for (int a = 6000; a <= 24000; a += 9000) {
    toneAmp = a; toneHz = 1000; delay(600); toneHz = 0; delay(400);
  }
}

static bool i2sUp = false;

static void runAll() {
  Serial.println("\n########## TEST CHAN XIAO ESP32S3 ##########");
  if (!i2sUp) {
    testPins();
    testShorts();
    for (int i = 0; i < N; i++) gpio_reset_pin((gpio_num_t)PINS[i].gpio);
    i2sUp = i2sStart();
    if (!i2sUp) { Serial.println("I2S init HONG"); return; }
  } else {
    Serial.println("(test GPIO chi chay luc boot - bam RESET de chay lai phan [1][2])");
  }
  testI2s();
  Serial.println("\n########## XONG ##########");
}

void setup() {
  Serial.begin(115200);
  delay(4000);
  runAll();
}

void loop() {
  if (Serial.available()) {
    int c = Serial.read();
    while (Serial.available()) Serial.read();
    if (c == 'x') ESP.restart();
    runAll();
  }
  delay(20);
}
