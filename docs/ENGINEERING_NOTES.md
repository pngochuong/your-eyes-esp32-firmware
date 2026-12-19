# Engineering notes

Constraints that were learned the hard way, written as symptom → cause → fix. Read the relevant part before changing related code. Figures were measured on real hardware.

## Network and TLS

### Uploads stall for seconds, then the socket dies
- **Symptom:** a 24 KB photo took 381 ms once and 13.4 s another time; the session dropped after 6–13 s.
- **Cause 1:** core 3.3.x copies `setConnectionTimeout()` into the TLS write timeout. Lowering the connect timeout to 6 s lowered the write timeout too.
- **Cause 2:** the prebuilt sdkconfig sets the TCP send buffer to 5744 B (4 segments). After a lost segment there are rarely enough duplicate ACKs for fast retransmit, so TCP waits for the RTO: 3 → 6 → 12 s.
- **Fix:** restore the write timeout to 20 s after connecting, and raise `snd_buf` of that one socket to 16 KB ([ws_client.cpp](../src/net/ws_client.cpp)). Photo upload then took 88–487 ms.
- **On a core upgrade:** recheck the `snd_buf` field name and both sdkconfig values.

### A TLS session needs ~45 KB of contiguous RAM
After the web server and audio buffers are allocated, the largest free block is only 31–35 KB. So the session is opened right after Wi-Fi, one socket is kept for the device's lifetime, and the device restarts only when repeated failures coincide with low contiguous RAM.

### "TLS fails after 16–22 s" is not out-of-memory
Out of memory makes `connect()` fail immediately. A slow failure is a network stall or the server. Measure from a computer on the same network before changing firmware.

### A completed TCP handshake does not prove the path works
On one 4G network, TCP 443 connected in 1.3 s but TLS on the same socket died after 124 s. A reachability probe has to complete the TLS handshake, with `setHandshakeTimeout()` set (in seconds).

### Enabling IPv6 takes away the choice of path
Once the interface has a global IPv6 address, the core's `hostByName()` asks for AAAA first and never tries IPv4; clearing the flag does not release the address. On a network that advertises IPv6 without routing it, every connection fails. The firmware does not enable IPv6.

### Several access points with the same name
By default the core joins the first one found (measured −84 dBm while a −66 dBm AP was available). The firmware scans all channels and picks by signal strength.

## Audio

### An I2S TX channel with nothing written to it buzzes
The DMA buffer is 240 ms deep and empty when enabled. It must be **primed full** with silence before steady writes; writing only at the consumption rate keeps it permanently near empty.

### `pgm_read_word()` corrupts PCM
It returns `uint16_t`, so negative samples become large positive values. On the ESP32, read flash arrays like normal memory.

### Separating hardware faults from data faults
Play a 1 kHz sine generated directly as `int16_t`. If it is loud and clean, amplifier, speaker and power are fine.

### "Button released" must mean continuously high
A loose contact drops the signal briefly: recordings came out 35–150 ms long although the button was held for more than a second. Recording now stops only after 100 ms of continuous release.

### Silent recordings must not be amplified
An idle PDM mic has sharp spikes; with ×64 gain the speech recogniser invented words. Gain stays at 1 until a block with enough energy arrives.

### Open the mic first, capture in parallel
Reading the mic only after the photo lost the first 220–480 ms, because DMA holds only ~90 ms.

### ADPCM format
IMA/DVI (WAV format tag `0x0011`), 256-byte blocks. Python's `audioop` uses a different, incompatible variant.

## Camera

### Why a custom JPEG encoder
In software JPEG mode, `frame2jpg()` converts YUV to RGB and the encoder converts back to YCbCr, and the library is built with `-Os`. [jpeg_yuv](../src/camera/jpeg_yuv.cpp) takes YUYV directly, downscales 2×2 while reading and uses the same IJG quantisation tables: PSNR within 0.05 dB of libjpeg.

### In raw mode the frame rate ceiling is the sensor
The driver divides the sensor clock by 8 (~5.7 fps at SVGA). Dividing by 4 loses frames; 5 was unstable at boot. The divider stays at 8.

### Capture and upload must run in parallel
With one task, fps = 1 / (capture + encode + TLS write). Two tasks are used, and a frame not yet sent is overwritten by a newer one.

### Blur while walking
The OV2640 auto-exposure lengthens exposure before raising gain, so lowering the gain ceiling has no effect. Real control requires turning AEC off and capping exposure time (done in software JPEG mode).

### Wait for exposure after a resolution change
A frame grabbed immediately is very dark. Wait ~300 ms before a still.

### Blurry photos in a dark room
Lack of light is a physical limit; software settings only trade blur for noise. A light is needed.

## Concurrency

- **Only the audio task may call `pqFlush()`.** A flush from the network task during a read replays old audio.
- **Reject replies from the previous turn.** The server cancels a turn when it receives `turn_start`, but data already sent still arrives.
- **Set "waiting for reply" before sending `turn_end`.** The server can answer within 200 ms.
- **No unbounded loop in the audio task.** The button stops working and the device looks broken.
- **A button press must not stop obstacle warnings.** Only live OCR is cancelled by a new turn.

## Arduino and tooling

- **Everything in `src/` is `.cpp`.** Arduino inserts generated prototypes above the `#include` lines of `.ino` files, causing `redeclared as different kind of entity`.
- **`Serial` must never wait for a reader.** With USB plugged in and no monitor open, each print blocked for up to 2 s on the button and network tasks. `Serial.setTxTimeoutMs(0)` fixes it. Opening a monitor makes the symptom vanish, which makes this hard to find.
