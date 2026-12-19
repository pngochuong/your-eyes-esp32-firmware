# Development

## Arduino settings

| Setting | Value |
|---|---|
| Board | `XIAO_ESP32S3` |
| PSRAM | `OPI PSRAM` (required; buffers do not fit without it) |
| Partition scheme | `Default with spiffs (3MB APP/1.5MB SPIFFS)` |
| Core | arduino-esp32 3.3.x (checked with 3.3.10) |

The repository folder must have the same name as the `.ino` file, or Arduino reports `main file missing from sketch`.

```bash
FQBN="esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB"
arduino-cli compile -b "$FQBN" .
arduino-cli compile --upload -p <PORT> -b "$FQBN" .
arduino-cli monitor -p <PORT> -c baudrate=115200
```

## Configuration

| To change | Edit |
|---|---|
| Wi-Fi | `secrets.h` (copy of `secrets.example.h`, not committed) |
| Server address, TLS or LAN, device id | [app_config.h](../app_config.h) |
| GPIO pins, maximum recording time, XCLK | [app_config.h](../app_config.h) |
| Software JPEG mode | `CAM_SOFT_JPEG` in [app_config.h](../app_config.h) |
| Camera model | [board_config.h](../board_config.h) |
| Volume, preroll | [audio_player.cpp](../src/audio/audio_player.cpp) |

A knob used by a single module lives in that module's `.cpp`.

To override a switch on one machine without editing tracked files, create `local_config.h` next to the sketch (ignored by git), for example `#define CAM_SOFT_JPEG 1`.

## Provisioning the device token

The token is stored in NVS, never in source code, and never printed. Set it once; it survives reflashing.

- Type `=<token>` in the serial monitor, or
- put `VISIONCARE_DEVICE_CLIENT_TOKEN=...` in a `.env` file (ignored by git) and run:

```powershell
powershell -ExecutionPolicy Bypass -File tools\nap_token.ps1 -Port <PORT>
```

## Updating the audio clips

Copy the new `assets/cues/` from the server, then:

```bash
python tools/gen_cue_clips.py
```

The script verifies each file's sha256 against `manifest.json` and generates `src/audio/cue_clips_data.h`. Do not edit that file by hand.

## Serial commands

| Key | Action |
|---|---|
| `=<token>` | Store the token and reopen the session |
| `v` | Session and live status (fps, frame age, dropped frames) |
| `p` / `P` | Simulate holding the button for 3 s / 6 s |
| `c` | Test capture with brightness and sharpness |
| `l` | Measure mic level for 6 s |
| `b` | Play the error beep |
| `t` / `k` / `m` | Rising sine / 30 s continuous sine / compare I2S slots |
| `n` | Noise floor with the camera on and off |
| `w` / `s` | Check the network stage by stage / scan Wi-Fi |
| `u` / `d` / `i` | Upload / download / small-packet upload speed (no TLS) |
| `g` | Toggle a simulated live stream, without the server |
| `z` | Simulate urgent warning clips |
| `h` / `H` | Simulate the legacy `hazard` frame / check clip selection |
| `x` | Step the sensor clock divider (software JPEG mode, experiments only) |
| `r` | Free memory |
| `!` | Reboot into download mode (for remote flashing) |

Every button press prints a per-stage timing table and memory usage.

## End-to-end test

[tools/demo_e2e.py](../tools/demo_e2e.py) (Windows) uses the computer's speaker as the person asking. Each time the glasses report a button press, the script speaks a Vietnamese question for the mic to pick up, then summarises each turn from the serial log.

```bash
python tools/demo_e2e.py --auto 3     # 3 simulated turns
```

It needs `pyserial` and the Vietnamese Windows voice. Close the serial monitor first.

## Troubleshooting

| Symptom | Check |
|---|---|
| Cannot join Wi-Fi | The ESP32-S3 only supports 2.4 GHz; type `s` to scan |
| `502 Bad Gateway` when opening the session | The server or tunnel is not answering; not a device fault |
| Close code `4401` | Wrong token |
| Close code `4000` | Another session with the same device id replaced this one |
| Camera initialises but delivers no frames | Reseat the camera module; try `CAM_SOFT_JPEG 1` |
| Distorted or quiet speaker | Type `t` to separate a hardware fault from a data fault |

## Code conventions

- Comments are Vietnamese **without diacritics** and explain *why*. 🔴 marks something that broke once already.
- Every header starts with a block stating what the module **does and does not** handle.
- New modules go in `src/` as `.cpp` files (Arduino only compiles that folder recursively).
