# Glasses ↔ server contract

Condensed English edition of the contract maintained in the server repository ([seevia-voice-server](https://github.com/hohoangluan/seevia-voice-server), `docs/reference/GLASSES_PROTOCOL.md`), limited to what firmware needs. Source comments cite it by section number. Where a dated revision differs from a numbered section, the newer revision wins.

The main path is **one WebSocket per device: `wss://<host>/v2/session`** (TLS, port 443).

## 0. Notes of 09–10 Dec

### 0.1 Changes
- Obstacle stream is `cam qvga` at 15 fps, quality 15.
- "Find object" became a live session (section 6.2).
- The server sends `cam.mode` (`"nav"` or `"ocr"`) with every `cam`. Without it, firmware infers the mode from `reply.live`, then from the frame size.
- `played` is mandatory for **every** `reply` with audio, including `result-*`. The server uses it as a receipt; send `"aborted":true` when playback was cut off.

## Revision 17 Dec: capabilities, large images, audio warnings

### 1. `hello` declares capabilities (optional)

```json
{"t":"hello","device":"glasses-123","token":"…","cue_version":2,"fw":"2.2.0","accept":"ima_adpcm",
 "camera":{"sensor":"ov2640","max":"uxga"},"urgent_audio":true}
```

| Field | Meaning | If absent |
|---|---|---|
| `camera.sensor` | `ov3660` / `ov2640`, from `sensor->id.PID` | `ov2640` |
| `camera.max` | Largest size available without reinitialising the camera | `uxga` |
| `urgent_audio` | The device can play `0x05` frames | Server uses `0x02` |

The server never asks for more than `camera.max`.

### 2. Image sizes
- `qxga` = 2048 × 1536 is a valid size for `cam` and `capture`.
- `hello_ok` may add `turn_size`, `turn_quality` and `turn_images` (several photos per turn, at least 600 ms apart, all before `turn_end`). These are optional; this firmware sends one SVGA photo per turn.
- The live frame limit is 700 KB.
- After changing size, discard old frames until the JPEG has the new width. The server accepts a width of at least 0.9 × the requested width.

### 3. Obstacle warnings are audio (`0x05`)
- One binary frame `0x05` carries one complete IMA ADPCM clip (16 kHz mono, 256-byte blocks), usually ≤ 1.5 s, at most 24 KB.
- Play it at once, interrupting speech. No `reply_end` wait and no `played`. A newer urgent clip replaces the current one. While the button is held, play after release.
- `0x05` is not subject to the "drop the old turn" rule and needs no `reply` around it. A button press clears pending speech but **keeps the newest urgent clip**.
- Devices that did not declare `urgent_audio` receive the same clip as `0x02`, queued behind buffered speech.

## Revision 16 Dec: `hazard` frame (superseded)

The current server no longer sends this frame. Firmware keeps the handling:

```json
{"t":"hazard","level":3,"dir":"center","kind":"motorbike"}
```

| `level` | Clips, in order |
|---|---|
| 1 | `hazard_1` |
| 2 | `hazard_1`, `dir_*` |
| 3 | `hazard_1`, `dir_*`, `stop_now` |

`dir` is where the object is (`left`, `center`, `right`), not a turn instruction. An unknown `dir` drops the direction clip but level 3 still plays `stop_now`. `kind` is for logging only.

## 1. What the device does, in order

**Power on**
1. Load the token from NVS (section 2). Never compile it in, log it or put it in a URL.
2. Declare `cue_version` = the value in `assets/cues/manifest.json` for the clips in flash (section 7).

**Connect**

3. Open `wss://<host>/v2/session`. The server accepts first and checks `hello` afterwards, so **always read the close code** rather than the HTTP status.
4. Send `hello` as the first frame within 10 s. Wait for `hello_ok` before any `turn_start`.
5. Send `ping` every 25 s, idle or not. The server closes with 1001 after 60 s without an application frame.
6. Keep the socket open; do not reconnect per turn.

**One turn**

7. On press: stop playback and send `turn_start` (device-generated `turn` id, `t_press_ms` from `millis()`). The server cancels the previous turn.
8. Send the photo as `0x01` + JPEG (≤ 2 MB), in parallel with audio.
9. While held, stream `0x03` + ADPCM in chunks of any size. Do not buffer until release.
10. On release: send `turn_end` with the matching `turn` and `t_release_ms`.

**Playback**

11. On `reply`, play all `cues` from flash immediately, then the `0x02` blocks that follow, then `reply_end`.
12. Play strictly in arrival order (section 4.2). Buffer `preroll_s` (0.2 s) before the first block.
13. Send `played` (`first_byte_ms`, `first_audio_ms`) after every turn with audio.

**Warnings**

14. A warning can arrive between two `0x02` blocks. Queue it as urgent at once.

**Live**

15. Do exactly what the latest command says (`cam`, `capture`, `cue`, `end`); send `0x04` + JPEG (section 6).

**Disconnects**

16. On a drop: stop playback and live camera, abandon the turn, reconnect with backoff 0.5 → 1 → 2 → 4 → 8 s (±20 %, reset on success), send a new `hello`. After close code 4000, do **not** reconnect.

## 2. Token

- Sent in `hello.token` (a `Authorization: Bearer` header is also accepted).
- Missing or wrong token closes the socket with 4401.
- A shared token covers questions and live mode. A per-device token, bound to the device id, is required for incoming-message and call announcements and navigation.

## 3. Frames: glasses → server

Text frames are UTF-8 JSON. The first byte of a binary frame is its type.

| Frame | Content | Notes |
|---|---|---|
| text `hello` | See above | First frame, within 10 s |
| text `turn_start` | `{"t":"turn_start","turn":"<id>","t_press_ms":123456}` | Limit 30 turns per minute |
| binary `0x01` + JPEG | Photo for the turn | After `turn_start`, ≤ 2 MB |
| binary `0x03` + ADPCM | Turn audio | Section 10. Limit 30 s |
| text `turn_end` | `{"t":"turn_end","turn":"<id>","t_release_ms":125000}` | Ignored if `turn` does not match |
| binary `0x04` + JPEG | Live frame | Only meaningful while live is on |
| text `cancel` | `{"t":"cancel"}` | Cancels turn and live OCR; `nav` keeps running |
| text `played` | `{"t":"played","turn":"<id>","first_byte_ms":412,"first_audio_ms":455}` | Section 7 |
| text `ping` | `{"t":"ping"}` | Server answers `pong` |

Malformed or unknown frames get `{"t":"error","code":"bad_frame"}`; the connection stays open.

## 4. Frames: server → glasses

| Frame | Content | Notes |
|---|---|---|
| text `hello_ok` | `{"t":"hello_ok","session":"…","cue_version":2,"ping_s":25}` | |
| text `reply` | `{"t":"reply","turn":"<id>","cues":["received"],"live":null,"audio":{…}}` | Sent before the audio. `live` is `"ocr"`, `"nav"` or `null`; `audio` is `null` for cue-only replies |
| binary `0x02` + ADPCM | Audio blocks | Multiples of 256 bytes |
| text `reply_end` | `{"t":"reply_end","turn":"<id>"}` | End of that reply's audio |
| text `cam` / `capture` / `cue` / `end` | Live control | Section 6 |
| text `error` | `rate_limited` / `too_large` / `bad_frame` | Connection stays open |

Server text frames are under 1536 bytes; ignore unknown fields. If no speech was recognised, `reply` carries `cues:["no_speech"]` and `audio:null`. If the device's `cue_version` is older than the server's, `cues` is empty and the cue is spoken in the audio.

### 4.1 Server-initiated `result-*`
Results from the phone (call placed, message sent, permission errors, incoming messages) arrive as ordinary `reply` … `reply_end` with `turn` = `result-<id>` (`.1`, `.2` for further sentences). Play them and report `played`; do not treat them as the answer to the last button press.

### 4.2 Audio queue
The server keeps **one ordered `0x02` channel** per session and sends each sentence completely before the next, so the device only plays in arrival order. Speech from live mode has no `reply` / `reply_end` around it. `turn_start`, `cancel`, a closed socket or a replacing session drop unfinished `result-*` sentences.

## 5. Read-back, cancel, confirmation

For commands with side effects (calls, emergency, directions):

1. The server reads the command back as normal audio.
2. A cancel window runs while that sentence plays. If the audio never reaches the device, the command never runs.
3. A button press, `cancel` or a dropped socket within the window cancels it.
4. When unsure, the server asks a question; the wearer answers with the next turn. It waits up to 90 s.
5. **Pressing without speaking** during music, navigation or warnings means "stop" if held under 800 ms (server default). Send `t_press_ms` and `t_release_ms` from the same clock. A longer silent hold returns `no_speech`.

## 6. Live: reading, finding, obstacle warnings

Live runs on the same socket. Commands may arrive after `reply_end` or while idle.

| Frame | Meaning |
|---|---|
| `{"t":"cam","size":"qxga","fps":3,"quality":10,"mode":"ocr"}` | Configure the camera and send `0x04` until `end`. Typical: reading `qxga` 3 fps, finding `uxga` 4 fps, warnings `qvga` 15 fps, banknote retry `vga` 5 fps |
| `{"t":"capture","size":"uxga"}` | Take **one** still at `size` (section 6.1) |
| `{"t":"cue","id":"hold_still"}` | Play a clip from flash |
| `{"t":"end"}` | Stop sending `0x04`, release the camera |

**`nav` survives new turns:** `turn_start` and `cancel` do not stop it. It ends on `end`, socket close or a replacing session. **`ocr` is cancelled by a new turn.** `ocr` started during navigation temporarily replaces `nav`; the server restores it afterwards.

### 6.1 `capture` stills
- Sizes: `qvga` 320×240, `vga` 640×480, `svga` 800×600, `xga` 1024×768, `sxga` 1280×1024, `uxga` 1600×1200, `qxga` 2048×1536.
- The server treats a `0x04` frame as the still only if its width is ≥ 0.9 × the requested width, and waits about 12 s.
- Stop live frames while capturing, then pause about 300 ms after sending. If capture fails, do not resend an old image.

### 6.2 Finding objects
To the device this is an `ocr` live session with a different frame rate. Guidance arrives as `0x02` audio without `reply` / `reply_end`, and ends with `end`.

## 7. Cue clips and `played`

- `assets/cues/` holds one `<id>.wav` per clip (IMA ADPCM, 16 kHz mono, 256-byte blocks) plus `manifest.json` with `cue_version` and each file's sha256.
- Verify against the manifest when generating flash data and declare its `cue_version` in `hello`.
- `played` carries `first_byte_ms` (first audio byte received) and `first_audio_ms` (first sound), on the device's `millis()` clock.

### 7.1 Diagnostics in `hello`
`hello` may include `uptime_ms`, `reset_reason`, `wifi_drops`, `last_wifi_reason`, `rssi` and `fw`. They are only recorded.

### 7.2 Debug fields
`reply` carries `stt` (what the server heard) and `intent`; `reply_end` carries `text` (what it said). Print them; never drive behaviour from them.

## 8. Legacy HTTP endpoints

`POST /process`, `POST /v2/image`, `POST /v2/turn` and `WS /v2/live` still exist on the server for older firmware. They have no server push and no `played`. This firmware does not use them.

## 9. WebSocket close codes

| Code | Meaning | Device action |
|---|---|---|
| `4000` | A newer session for this device replaced this one | Do not reconnect |
| `4400` | First frame was not a valid `hello` | Fix firmware |
| `4401` | Bad or missing token | Do not retry; report a configuration error |
| `1001` | No application frame for 60 s | Reconnect with backoff |
| `1009` | Frame too large | Fix firmware |
| other / drop | | Reconnect with backoff |

One socket per device.

## 10. Audio format

Both directions: IMA ADPCM 4-bit, mono, **16 000 Hz**, **256-byte blocks** (505 samples, ~8 110 bytes/s), **no RIFF header**. Each block is self-contained. The device may send any chunk size; the server sends multiples of 256.

## 11. Limits

| Item | Limit | On excess |
|---|---|---|
| Turn photo (`0x01`) | 2 MB | `error too_large` |
| Turn audio | 30 s | Rest is dropped |
| Live frame (`0x04`) | 700 KB, 60 fps | Frame dropped |
| Turns per minute | 30 | `error rate_limited` |

On `rate_limited`, tell the wearer with a local cue and wait; do not retry in a burst.

## 12. Latency

- Keep the socket open; a TLS handshake per turn costs time.
- Send the photo on the socket right after `turn_start`; the server waits at most 1.5 s for it after `turn_end`.
- Stream audio while the wearer speaks so the server can start early.
- A WebSocket sends frames in order, so a large photo delays the audio behind it. Keep the photo small.

## 13. Suggested state machine

```
OFFLINE --connect--> CONNECTING --hello_ok--> IDLE
IDLE --press--> LISTENING (turn_start, 0x01 + 0x03)
LISTENING --release--> WAITING (turn_end)
WAITING --reply--> PLAYING (cues from flash, then 0x02 after preroll)
PLAYING --reply_end--> IDLE | LIVE_OCR | LIVE_NAV
LIVE_OCR --end/press--> IDLE or LISTENING
LIVE_NAV --press--> LISTENING (nav continues) ; --end--> IDLE
any state --socket drop--> OFFLINE
```

## 14. Server-side end-to-end results

The server's simulated-device tests pass for calls, music, navigation, warnings and emergency. Release → first audio 502–560 ms in that test.

## 15. Debug and observer sessions

`WS /v2/observe` and `hello.debug` serve the server's demo pages. A real device does not use them.

## 16. Internet calls (legacy)

The server has removed this audio bridge; calls now use the phone's SIM (section 17.1). Firmware keeps the handling:

- Server sends `call_state` (`ringing_in`, `ringing_out`, `active`, `ended`).
- While ringing in, a press sends `call_answer`; while ringing out or active, a press sends `call_hangup`. Both carry `call`.

### 16.2 Active call
Speech playback is flushed, live frames pause, no `turn_start` is sent, and mic ADPCM goes up as `0x05` while the far end arrives as `0x02`.

### 16.4 Echo
There is no acoustic echo cancellation.

## 17. Phone channel, announcements, navigation

### 17.1 Calls, messages, emergency
These use the phone's SIM, through an Android app. To the device they are ordinary turns; results come back as `result-*`.

### 17.2 Walking navigation
The phone supplies GPS and the server builds the route. Directions arrive as `0x02` audio and the device receives `cam … "mode":"nav"` for warnings. Handle `cam` and `end` even when idle.

### 17.3 Messages and incoming calls
"Read my messages" returns one `result-*` per message; the server reads the next only after `played` for the previous one. Incoming calls and messages are announced as `result-phone-*` replies when the device is idle.
