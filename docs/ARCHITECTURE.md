# Firmware architecture

For anyone reading or changing the code. The frame-by-frame server contract is in [FIRMWARE_ENDPOINTS.md](FIRMWARE_ENDPOINTS.md).

## Boot sequence

```
setup()
  cameraStart()         a dead camera is not fatal (questions go out as audio only)
  wifiConnect(30 s)     picks the strongest AP; boot continues without a network
  startSession()        opens the WebSocket and sends hello — early, while RAM is contiguous
  startCameraServer()   only with a network and a camera
  startAudio()          allocates buffers, opens I2S, creates the audio and live tasks
loop()                  every 10 s: watches Wi-Fi
```

## Tasks

| Task | Core | Job | Why it is separate |
|---|---|---|---|
| `audio` | 1 | Button, mic, speaker, orchestration | The only place that knows the order of events |
| `wssess` | 0 | All socket reads and writes, ping, backoff | mbedTLS does not allow two tasks to share a session |
| `live` | 1 | Captures frames the server asks for, and the question photo | Capture must not block mic reads |
| `livetx` | 0 | Sends the newest live frame | A slow uplink must not slow capture |
| `httpd` | — | Web server, MJPEG stream | Provided by ESP-IDF |

## Modules

| Module | Files | Owns | Does not touch |
|---|---|---|---|
| Orchestration | `audio/audio_service` | The sequence of a turn, live ↔ camera wiring | — |
| Session | `net/device_session` | `hello`, ordered send queue, close codes, JSON parsing | Audio, images, button |
| WebSocket | `net/ws_client` | RFC 6455: handshake, frames, ping/close | JSON, protocol |
| Playback queue | `audio/play_queue` | One ADPCM stream with markers bound to byte positions; urgent queue | Decoding, I2S |
| Speaker | `audio/audio_player` | Plays the queue, preroll, interruption | Network, button |
| Recording | `audio/audio_recorder`, `audio_dsp` | Mic reads, filtering, gain | Where the data goes |
| Codec | `audio/adpcm_codec` | IMA ADPCM 4:1, both directions | I/O |
| Camera | `camera/camera_device`, `camera_tuning`, `camera_capture`, `camera_live` | Sensor, exposure, capture | WebSocket (a `send` function is passed in) |
| Encoder | `camera/jpeg_yuv` | YUV422 → JPEG, no allocation | Camera |

A feature that needs two modules is wired in `audio_service`; modules do not call each other.

## One question turn

```mermaid
sequenceDiagram
  participant U as Wearer
  participant G as Glasses
  participant S as Server
  U->>G: hold button
  G->>S: turn_start
  par
    G->>S: 0x01 JPEG photo
  and
    G->>S: 0x03 ADPCM audio, ~1 KB at a time
  end
  U->>G: release
  G->>S: turn_end
  S->>G: reply (cue ids, whether audio follows)
  G-->>U: cue from flash
  S->>G: 0x02 ADPCM audio
  G-->>U: speaker
  S->>G: reply_end
  G->>S: played (playback timestamps)
```

- **Pressing while audio plays** interrupts it. Data from the previous turn still in flight is dropped by comparing turn ids.
- **Pressing without speaking** still sends `turn_end`; the server treats it as "stop".
- **No `reply` within 15 s**, or an uplink stuck for more than 6 s, produces an error beep.

## Playback path

`play_queue` holds three kinds of data, in priority order:

1. **Urgent warning clips** (`0x05`): interrupt the current sentence; a newer clip replaces an older one; a button press does not discard it.
2. **Urgent cues from flash** (live-mode guidance).
3. **The `0x02` stream**, with `reply` / cue / `reply_end` markers at the exact byte position.

The network task only writes. The audio task only reads, and is the only one allowed to flush.

## Live mode

The server is in charge: `cam` (continuous), `capture` (single still), `end`. Obstacle warnings (`nav`) keep running while the wearer asks a question. Text reading (`ocr`) is cancelled by a new turn, and stops itself if the server is silent for 45 s.

While a question is being uploaded, live frames are throttled by byte budget so the voice goes first. A frame that waited more than 250 ms is dropped because the server ignores stale frames.

## Memory

| Buffer | Size | Location |
|---|---|---|
| Camera frame buffers | 2 × UXGA JPEG (2 × SVGA raw in software JPEG mode) | PSRAM |
| PCM recording | 10 s × 16 kHz ≈ 320 KB | PSRAM |
| ADPCM upload | ¼ of the recording | PSRAM |
| Playback queue | 512 KB (~64 s of audio) | PSRAM |
| TLS session | ~45 KB contiguous | Internal RAM |

Large buffers are allocated once at boot to avoid fragmentation. If reopening TLS keeps failing **and** the largest free internal block is under 44 KB, the device restarts itself.

## Software JPEG mode

Setting `CAM_SOFT_JPEG` to `1` makes the sensor output raw YUV422 and encodes JPEG on the ESP32. Frames are limited to SVGA and the frame rate is lower. In this mode the firmware also drives exposure itself during `nav`, capping exposure time so frames stay sharp while walking.

## Legacy protocol paths

The firmware still handles the JSON `hazard` frame and full-duplex calls (`call_state`, section 16 of the contract). The current server sends neither; they remain for compatibility.
