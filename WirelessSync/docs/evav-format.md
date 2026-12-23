# EvaPulse `.evav` Binary Video Container Specification (v1)

`.evav` is a lightweight, self-contained MJPEG container designed for streaming frame-by-frame directly from ESP32 `LittleFS` or microSD with **zero RAM frame table** and **zero RGB565 framebuffer**.

## Binary Layout (All Integers Little-Endian)

| Byte Offset | Size | Type | Field | Description |
| --- | --- | --- | --- | --- |
| `0` | 4 B | `char[4]` | `magic` | ASCII `"EVAV"` (`0x45 0x56 0x41 0x56`) |
| `4` | 2 B | `uint16` | `version` | Format version (`1`) |
| `6` | 2 B | `uint16` | `width` | Frame width in pixels (`128`, `240`, etc.) |
| `8` | 2 B | `uint16` | `height` | Frame height in pixels (`128`, `320`, etc.) |
| `10` | 2 B | `uint16` | `fps` | Playback frame rate (e.g. `12`, `15`) |
| `12` | 4 B | `uint32` | `frame_count` | Number of JPEG frames `N` (`N >= 1`) |
| `16` | `(N + 1) × 4` B | `uint32[N+1]` | `offsets` | Absolute file byte offsets of frames `0..N-1`, plus sentinel `offsets[N] == file_size` |
| `16 + (N+1)×4` | variable | `uint8[]` | `payload` | Concatenated baseline `4:2:0` non-progressive JPEG frames |

## Streaming Playback on ESP32
1. Read 16-byte header and validate magic `"EVAV"`, `version == 1`, `frame_count > 0`.
2. For frame index `i`:
   - Seek to `16 + i * 4` and read 8 bytes (`startOff`, `endOff`).
   - Frame byte length is `endOff - startOff`.
   - Seek to `startOff` and decode directly via `JPEGDEC` file callbacks, pushing MCU strips straight to SPI TFT.
3. Increment `i = (i + 1) % frame_count` on `1000 / fps` ms cadence.
