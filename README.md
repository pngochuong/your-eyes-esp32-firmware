# Your Eyes — firmware for AI-assisted glasses

C++/FreeRTOS firmware for **ESP32-S3** glasses that help visually impaired people. The wearer holds a button and asks a question out loud; the glasses take a photo, stream both to an AI server and speak the answer. While walking, the glasses stream video so the server can warn about obstacles.

## Features

| Feature | How it works |
|---|---|
| **Voice questions** ("what is in front of me?") | Hold the button: the mic opens at once, the photo is taken in parallel, and audio is ADPCM-encoded and uploaded **while the user is still talking** |
| **Obstacle warnings** | Continuous JPEG frames go up; warning clips from the server cut in over whatever is playing |
| **Reading text** | The server asks for a sharper still or a burst, and the glasses comply |
| **Instant feedback** | 31 short audio clips live in flash and play without a network round trip |
| **Self-recovery** | Reconnects after Wi-Fi loss or a dropped session, backing off from 0.5 to 8 s |

Speech recognition, OCR, scene description and speech synthesis run on the server: [seevia-voice-server](https://github.com/hohoangluan/seevia-voice-server). This firmware is one of three parts of [SeeVia](https://github.com/hohoangluan/seevia), together with that server and the [phone app platform](https://github.com/hohoangluan/seevia-app-platform).

## Architecture

```mermaid
flowchart LR
  subgraph G["Glasses — XIAO ESP32S3 Sense"]
    BTN([Push-to-talk button]) --> A["audio task<br/>orchestration"]
    MIC([PDM mic]) --> A
    CAM([Camera]) --> L["live task<br/>capture"]
    L <--> A
    A <--> S["wssess task<br/>all socket I/O"]
    L --> T["livetx task<br/>sends newest frame"]
    T --> S
    A --> SPK([MAX98357A + speaker])
  end
  S <-->|"WebSocket/TLS<br/>JPEG + ADPCM"| SRV[AI server]
```

Design rule: the building blocks (camera, recorder, protocol, playback queue, speaker) **never call each other**. Only [audio_service.cpp](src/audio/audio_service.cpp) knows the order of events and wires them together. Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Engineering problems solved

Each one was found by measuring on real hardware. Full write-ups: [docs/ENGINEERING_NOTES.md](docs/ENGINEERING_NOTES.md).

- **Uploads stalled for 6–13 s, then the socket died.** The cause was inside the Arduino core: the TLS connect timeout was silently reused as the write timeout, and the TCP send buffer was only 5.7 KB. Fixed on the firmware's own socket; photo upload dropped to 88–487 ms.
- **TLS needs ~45 KB of contiguous RAM.** The session is opened before other buffers are allocated, one socket is kept for the device's whole life, and large buffers are allocated once at boot.
- **The first words of a sentence were lost.** Recording only after the photo cost 220–480 ms. Capture moved to its own task so the mic opens on button press.
- **Races between tasks.** Only one task may flush the playback queue, and late replies from an earlier turn are rejected by turn id.
- **Own YUV422 → JPEG encoder.** An optional [software path](src/camera/jpeg_yuv.cpp) for when the sensor's JPEG block cannot be used, with 2×2 downscaling while reading pixels.

### Measured on real hardware

| Metric | Result |
|---|---|
| Button release → server reply | 159–505 ms |
| Button press → photo ready | ~140 ms |
| Obstacle stream | QVGA, up to 15 fps |

Measured over Wi-Fi against the live server with the sensor producing JPEG. A weak network is slower.

## Hardware

| Part | Role |
|---|---|
| Seeed XIAO ESP32S3 Sense (8 MB flash, 8 MB PSRAM) | MCU, Wi-Fi, camera, microphone |
| OV2640 camera | Images for OCR and scene description |
| On-board PDM microphone | Speech capture |
| MAX98357A + 3 W 8 Ω speaker | Spoken answers |
| Push button | Hold to talk (the BOOT button works for testing) |

Wiring: [docs/HARDWARE.md](docs/HARDWARE.md).

## Getting started

You need [arduino-cli](https://arduino.github.io/arduino-cli/) (or the Arduino IDE) and the `esp32:esp32` 3.3.x core. No external libraries.

```bash
git clone https://github.com/pngochuong/your-eyes-esp32-firmware.git
cd your-eyes-esp32-firmware

cp secrets.example.h secrets.h      # fill in a 2.4 GHz Wi-Fi network

arduino-cli compile --upload -p <PORT> \
  -b "esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB" .
```

Open the serial monitor at 115200 baud. `Audio san sang` means the firmware is up; type `v` to see the session state.

Questions and answers also need the server and a per-device token, stored in NVS rather than in source code. See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Repository layout

```
your-eyes-esp32-firmware.ino   setup() + loop()
app_config.h  board_config.h   server, GPIO pins, camera model
secrets.example.h              Wi-Fi configuration template
src/
  audio/    orchestration, recording, ADPCM, playback queue, speaker
  camera/   sensor control, capture, live stream, JPEG encoder
  net/      Wi-Fi, hand-written WebSocket, session protocol, token
  web/      web server with a live camera view
  diag/     serial diagnostic commands
  util/     memory allocation, timing
assets/cues/   source audio clips
tools/         clip generator, token provisioning, end-to-end test
test/          standalone hardware check sketches
docs/          architecture, hardware, development, protocol
```

Source comments and serial log messages are written in Vietnamese without diacritics.

## Known limitations

- TLS does not verify the server certificate (`setInsecure()`).
- The camera web server has no password; use it on trusted networks only.
- No automated test suite. Verification is by compilation, serial diagnostics and an [end-to-end script](tools/demo_e2e.py).
- No acoustic echo cancellation.

## Credits

- The web server and camera control page are based on Espressif's `CameraWebServer` example (Apache 2.0).
- Individual contributions: see the commit history.
