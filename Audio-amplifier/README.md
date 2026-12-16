# EvaPulse — Audio Playback (MAX98357A I2S)

Prototype I2S MP3 playback sketch using `ESP8266Audio` and a `MAX98357A` 3W Class-D mono amplifier, with automatic track looping and `BOOT` button volume controls.

## Current DevKit V1 Wiring

| MAX98357A Pin | ESP32 Pin | Notes |
| --- | --- | --- |
| `BCLK` | `GPIO 26` | I2S Bit Clock |
| `LRC` | `GPIO 27` | I2S Left/Right Clock (WS) |
| `DIN` | `GPIO 25` | I2S Data In |
| `VIN` | `5V` / `VIN` | Power |
| `GND` | `GND` | Common ground |

- **Onboard `BOOT` button (`GPIO 0` on ESP32/S3, `GPIO 9` on ESP32-C3):**
  - **Starts at:** `1%` volume (via smooth per-sample Q24 volume scaling so `1%` is audible and transitions have zero clicks or playback interruption)
  - **Press:** smoothly increases volume by `+5%` (up to `100%`)
  - **Hold ≥ 3 seconds:** smoothly fades volume down to `0%` while the song keeps playing

## Quick-Start Runbook (Flash Any Audio File)

### Step 1 — Convert & Install the Audio File
Drop any `.m4a`, `.mp3`, `.wav`, `.ogg`, or `.flac` track into `AudioFile/` and run `convert_audio.py`:

```powershell
python "Audio-amplifier\convert_audio.py" "AudioFile\<YOUR_AUDIO_FILE>" --install
```

**What this does automatically:**
1. Transcodes to **mono MP3** (`44.1 kHz`), auto-stepping bitrate down (`96 → 80 → 64 → ... kbps`) until the track fits inside `--max-kb 2400` (~2.34 MB, safe inside the 3 MB `Huge APP` partition).
2. Writes `Audio-amplifier/src/music.mp3`, `Audio-amplifier/src/music_blob.S` (GNU `.incbin` with SHA-256 cache-busting comment for fast Arduino builds), and `Audio-amplifier/music_data.h`.

*(All generated audio binaries and blobs are excluded via `.gitignore`.)*

### Step 2 — Compile & Flash (`Huge APP` Partition Required)
```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\Audio-amplifier"
```
