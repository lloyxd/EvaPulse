# EvaPulse — Audio Playback (MAX98357A I2S)

Prototype I2S MP3 playback sketch using `ESP8266Audio` and a `MAX98357A` 3W Class-D amplifier.

## Current DevKit V1 Wiring

| MAX98357A Pin | ESP32 Pin | Notes |
| --- | --- | --- |
| `BCLK` | `GPIO 26` | I2S Bit Clock |
| `LRC` | `GPIO 27` | I2S Left/Right Clock (WS) |
| `DIN` | `GPIO 25` | I2S Data In |
| `VIN` | `5V` / `VIN` | Power |
| `GND` | `GND` | Common ground |

## Providing Audio (`music.h`)

`music.h` is ignored in Git to avoid committing large binary MP3 arrays. To build locally, generate `Audio-amplifier/music.h` defining `const unsigned char music_mp3[] PROGMEM = { ... };` (for example with `xxd -i track.mp3 > music.h` and renaming the array to `music_mp3`), or swap to an `.incbin` blob in the upcoming AV integration pass.
