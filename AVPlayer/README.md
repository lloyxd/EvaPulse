# EvaPulse — AV Player (I2S master clock + 128×128 MJPEG)

Synchronized audio/video firmware for the ESP32 DevKit V1 prototype: `MAX98357A` I2S MP3 playback is the master clock, and the `KMR1441_SPI V2` (`ST7735S`) panel draws the MJPEG frame that matches elapsed audio samples. The sketch never starts Wi-Fi or BLE, so the 32 KB RGB565 framebuffer and `JPEGDEC` keep a large heap.

## Current DevKit V1 Wiring

### Display (`KMR1441_SPI V2`)

| Display Pin | ESP32 Pin | Notes |
| --- | --- | --- |
| `VCC` | `VIN` (5V) | Required while `J1` is open |
| `GND` | `GND` | Common ground |
| `CS` | `GPIO 5` | Chip Select |
| `RESET` | `GPIO 4` | Hardware Reset |
| `A0` (DC) | `GPIO 2` | Data/Command |
| `SDA` (MOSI) | `GPIO 23` | Hardware VSPI MOSI |
| `SCK` | `GPIO 18` | Hardware VSPI SCLK |
| `LED` | `3V3` | Backlight |

The sketch uses `SlowST7735` at `8 MHz`, `setRotationKMR(2)` (`_xstart = 0`, `_ystart = 0`), and `clearAllGRAM()` so the panel stays free of diagonal shift and leftover GRAM static.

### Audio (`MAX98357A`)

| MAX98357A Pin | ESP32 Pin | Notes |
| --- | --- | --- |
| `BCLK` | `GPIO 26` | I2S Bit Clock |
| `LRC` | `GPIO 27` | I2S Left/Right Clock (WS) |
| `DIN` | `GPIO 25` | I2S Data In |
| `VIN` | `5V` / `VIN` | Power |
| `GND` | `GND` | Common ground |

- **Onboard `BOOT` button (`GPIO 0` on ESP32/S3, `GPIO 9` on ESP32-C3):**
  - **Starts at:** `15%` volume (audible on the 0.5 W speaker without clipping)
  - **Press:** smoothly increases volume by `+5%` (up to `100%`)
  - **Hold ≥ 3 seconds:** smoothly fades volume down to `0%` while the track keeps playing

`board_config.h` also maps ESP32-S3 (`TFT 12/11/10/9/8`, `I2S 15/16/17`, `BOOT 0`) and ESP32-C3 (`BOOT 9`) so the same sketch can move between targets.

## Sync Architecture

- **Master clock:** I2S samples accepted by `AudioOutputI2S::ConsumeSample()`. `SyncedSmoothVolumeI2S` keeps the verified Q24 per-sample volume ramper and counts those samples.
- **Elapsed time:** `audioElapsedMs = (samplesPlayed * 1000) / sampleRate`.
- **Core 0:** `audioTask` (stack `8192`, priority `2`) runs `mp3->loop()`, restarts the track, resets the clock, and increments `trackGeneration`.
- **Core 1:** `loop()` reads the audio clock and draws `targetFrame = (elapsedMs * AV_VIDEO_FPS) / 1000`, clamped to the last frame. Serial prints `audioMs`, `targetFrame`, `drawnFrames`, `droppedFrames`, and `freeHeap` every 5 seconds.

## Quick-Start Runbook

### Step 1 — Convert & Install a Clip
Drop a video with an audio track into `VideoFile/` and run `convert_av.py`:

```powershell
python "AVPlayer\convert_av.py" "VideoFile\<YOUR_CLIP>" --install
```

This writes the packed MP3 + MJPEG blobs and `AVPlayer/av_data.h` (`AV_TITLE`, sample/frame metadata, `av_audio_mp3`, `av_video_mjpeg`, and `av_video_offsets`). Generated media stays out of Git.

### Step 2 — Compile & Flash (`Huge APP` Partition Required)
```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\AVPlayer"
```

Required libraries: `ESP8266Audio`, `JPEGDEC`, `Adafruit_GFX`, `Adafruit_ST7735`. Board: ESP32 Arduino Core 3.3.0, 4 MB flash, `Huge APP`.
