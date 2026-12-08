#include "audio_i2s.h"

#include "../../app_config.h"

i2s_chan_handle_t i2sTx = NULL;
i2s_chan_handle_t i2sRx = NULL;

i2s_std_config_t i2sTxCfg;
bool             i2sTxSlotBoth = true;

uint32_t i2sCurRate = SR;

// Doi tan so lay mau cua LOA. Mic PDM o cong I2S0 rieng, luon chay o SR nen
// khong phai dong vao — khac board cu (TX/RX chung khoi clock phai tat ca hai).
// Kenh TX phai dang tat luc reconfig.
bool i2sSetSampleRate(uint32_t hz) {
  if (hz == i2sCurRate) return true;
  i2s_channel_disable(i2sTx);

  i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(hz);
  esp_err_t e1 = i2s_channel_reconfig_std_clock(i2sTx, &clk);

  i2s_channel_enable(i2sTx);

  if (e1 != ESP_OK) {
    Serial.printf("Doi sample rate that bai: %s\n", esp_err_to_name(e1));
    return false;
  }
  i2sCurRate = hz;
  return true;
}

// Bom `ms` mili giay im lang vao DMA.
void i2sWriteSilence(int ms) {
  static int16_t zeros[256] = { 0 };
  size_t need = (size_t)i2sCurRate * ms / 1000 * sizeof(int16_t);
  size_t put  = 0, n;
  while (put < need) {
    size_t want = need - put;
    if (want > sizeof(zeros)) want = sizeof(zeros);
    if (i2s_channel_write(i2sTx, zeros, want, &n, 200 / portTICK_PERIOD_MS) != ESP_OK) break;
    put += n;
  }
}

bool i2sBegin() {
  // 🔴 HAI CONG RIENG: mic PDM chi co tren I2S0 cua ESP32-S3, nen loa phai o I2S1.
  // Moi cong mot kenh, goi i2s_new_channel hai lan (mot TX, mot RX).
  i2s_chan_config_t txc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  txc.auto_clear = true;

  // Noi dem DMA rong hon mac dinh. Day la lop chong giat cuoi cung: bo dem
  // PSRAM ben tren lo nhip nghen cua mang, con cho nay lo nhung luc CPU ban
  // (TLS, camera) khong kip quay lai day du lieu. 8 x 480 khung = 240 ms.
  txc.dma_desc_num  = 8;
  txc.dma_frame_num = 480;

  i2s_chan_config_t rxc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);

  if (i2s_new_channel(&txc, &i2sTx, NULL) != ESP_OK ||
      i2s_new_channel(&rxc, NULL, &i2sRx) != ESP_OK) {
    Serial.println("i2s_new_channel that bai");
    return false;
  }

  // ---- Loa: MAX98357A, I2S chuan Philips, 16-bit.
  // 🔴 Ghi CA HAI khe cung mot mau. MAX98357A chan SD_MODE tha noi = che do
  // mac dinh, amp phat (TRAI + PHAI) / 2. Chi ghi khe trai thi khe phai toan 0,
  // amp lay (L + 0)/2 = MOT NUA bien do — vua nho vua re (tin hieu thap 6 dB
  // trong khi tieng nen cua amp khong doi). (L + L)/2 = L thi du bien do.
  i2s_std_config_t sc = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(SR),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                  I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = PIN_BCLK,
      .ws   = PIN_WS,
      .dout = PIN_DOUT,
      .din  = I2S_GPIO_UNUSED,
      .invert_flags = { false, false, false },
    },
  };
  i2sTxCfg = sc;
  i2sTxCfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
  i2sTxSlotBoth = true;

  // ---- Mic: PDM tren board XIAO Sense, 16-bit mono. Tin hieu khe TRAI (chan
  // SELECT cua mic noi GND tren board). Neu doc ra toan 0 thi thu doi sang
  // I2S_PDM_SLOT_RIGHT.
  i2s_pdm_rx_config_t pc = {
    .clk_cfg  = I2S_PDM_RX_CLK_DEFAULT_CONFIG(SR),
    .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(
                  I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .clk = PIN_PDM_CLK,
      .din = PIN_PDM_DATA,
      .invert_flags = { false },
    },
  };
  pc.slot_cfg.slot_mask = I2S_PDM_SLOT_LEFT;

  // KHONG dung ESP_ERROR_CHECK: no abort ca chip, keo sap luon web server.
  esp_err_t e;
  if ((e = i2s_channel_init_std_mode(i2sTx, &i2sTxCfg)) != ESP_OK ||
      (e = i2s_channel_init_pdm_rx_mode(i2sRx, &pc))    != ESP_OK ||
      (e = i2s_channel_enable(i2sTx))                   != ESP_OK ||
      (e = i2s_channel_enable(i2sRx))                   != ESP_OK) {
    Serial.printf("I2S init that bai: %s — bo qua audio, camera van chay\n",
                  esp_err_to_name(e));
    return false;
  }
  i2sCurRate = SR;
  return true;
}
