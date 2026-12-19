# Hardware

## Parts

| # | Part | Role | Notes |
|---|---|---|---|
| 1 | Seeed XIAO ESP32S3 Sense (ESP32-S3R8, 8 MB flash, 8 MB OPI PSRAM) | MCU, Wi-Fi, camera, mic | Powered at 5 V over USB-C |
| 2 | MAX98357A I2S class-D amplifier | Drives the speaker | VIN 5 V recommended; SD/MODE floating = (L+R)/2 |
| 3 | 3 W 8 Ω mini speaker | Audio output | Bridge-tied output: never connect a speaker lead to GND |
| 4 | MSM261D3526H1CPM PDM microphone | Speech capture | On the Sense expansion board |
| 5 | OV2640 camera | Images | Board-to-board connector |
| 6 | MKE-M02 button module | Hold to talk | Internal pull-up, active low |

## Wiring

XIAO label → GPIO: D0=1 · D1=2 · D2=3 · D3=4 · D4=5 · D5=6 · D6=43 · D7=44 · D8=7 · D9=8 · D10=9.

| Function | GPIO (label) |
|---|---|
| Amp BCLK / LRC / DIN (I2S1) | 4 (D3) / 5 (D4) / 6 (D5) |
| Button | 1 (D0). The BOOT button (GPIO0) also works for testing |
| PDM mic CLK / DATA (I2S0) | 42 / 41 — on board |
| Camera XCLK / SIOD / SIOC / PCLK / VSYNC / HREF | 10 / 40 / 39 / 13 / 38 / 47 — on board |
| Camera D0–D7 | 15, 17, 18, 16, 14, 12, 11, 48 — on board |
| Fill light (`FLASH_LED_PIN`) | not fitted (`-1`) |

Free pins: D1, D6, D7, D8–D10 (the last three are shared with the SD card). Avoid D2, a strapping pin.

PDM input only exists on I2S0 of the ESP32-S3, so the speaker uses I2S1. The two ports have independent clocks.

All pins are declared in [app_config.h](../app_config.h) and [camera_pins.h](../camera_pins.h).

## Checking the board

The [Test_XIAO_Pins](../test/Test_XIAO_Pins/Test_XIAO_Pins.ino) sketch checks header pins D0–D10, shorts between them, the I2S clocks going to the amplifier and the on-board mic.
