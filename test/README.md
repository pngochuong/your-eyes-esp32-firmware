# Hardware check sketches

Each folder is a standalone sketch, flashed on its own to check one piece of hardware before it goes into the main firmware. Arduino does not compile this folder with the main sketch.

| Sketch | Board | Checks |
|---|---|---|
| [Test_XIAO_Pins](Test_XIAO_Pins/Test_XIAO_Pins.ino) | XIAO ESP32S3 Sense | Pins D0–D10, shorts, I2S clocks to the amplifier, on-board mic |
| [Test_MKE_M21](Test_MKE_M21/Test_MKE_M21.ino) | ESP32-S3 Dev Module | SIM7680C 4G module: network, SMS, calls |
| [Test_MKE_M21_PPP](Test_MKE_M21_PPP/Test_MKE_M21_PPP.ino) | ESP32-S3 Dev Module | The ESP32 getting its own IP over PPP through the 4G module |

The two 4G sketches are an experiment and are not part of the main firmware.
