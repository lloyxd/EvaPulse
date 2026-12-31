# Project EvaBox — SPI TFT Video Pipeline Guide & Troubleshooting Log

> **Purpose of this file:** Whenever a new video (`.mp4`, `.mov`, `.gif`, etc.) is dropped into this `VideoFile/` folder, follow the **Quick-Start Runbook** below to convert, install, flash, and verify it on the ESP32 + **2.0" `240×320` `ST7789V` (`Unvision M200T-RGB-7-V1.0`)** or **1.44" `128×128` `ST7735S` (`KMR1441_SPI V2`)** display. Every hardware quirk and bug we already debugged is documented here so nothing has to be rediscovered.

---

## 1. Quick-Start Runbook (Next Time You Add a Video Here)

### Step 1 — Convert & Install One or More Videos
Run `convert_video.py` from `C:\Users\const\Documents\Arduino\Project EvaBox` (pass one or multiple video files to bundle them together):

```powershell
# Single video
python "C:\Users\const\Documents\Arduino\Project EvaBox\FormattedVideos\convert_video.py" `
  "C:\Users\const\Documents\Arduino\Project EvaBox\VideoFile\<YOUR_VIDEO_FILE>" `
  --name "<short_clean_name>" `
  --fps 15 `
  --mode crop `
  --install

# Multiple animations resized for the 2.0" 240x320 ST7789V (320x240 landscape)
python "C:\Users\const\Documents\Arduino\Project EvaBox\FormattedVideos\convert_video.py" `
  "VideoFile\clip1.mp4" "VideoFile\clip2.mp4" "VideoFile\clip3.mp4" `
  --name "st7789_3pack" `
  --clip-names "anim_1" "anim_2" "anim_3" `
  --width 320 --height 240 `
  --fps 6 --clip-fps 1=4 --clip-fps 2=6 --clip-fps 3=8 `
  --max-kb 2450 `
  --mode crop `
  --install
```

**What this does automatically:**
1. Aspect-preserving center-crops (or letterboxes with `--mode letterbox`) every frame to `--width` × `--height` (defaults to `--size 128` square if omitted).
2. Encodes frames as **baseline JPEG** (`progressive=0`, `optimize=1`, required by `JPEGDEC`).
3. Automatically lowers JPEG quality in steps of 5 (from `75` down to `25`) until the combined video bundle fits inside `--max-kb 2200` (~2.15 MB, leaving safe headroom inside the 3 MB `Huge APP` flash partition).
4. Saves archives in `FormattedVideos/<name>_128x128_<fps>fps.mjpeg` and `.h` (including the `video_clips[]` table for multi-clip switching).
5. Because `--install` is passed, updates the sketch automatically:
   - Copies `.mjpeg` → `VideoPlayer/src/video.mjpeg`
   - Copies `.h` → `VideoPlayer/video_data.h`
   - Regenerates `VideoPlayer/src/video_blob.S` with an `.incbin` directive pointing to `video.mjpeg`

**Useful flags:**
- `--width W` / `--height H`: output rectangular dimensions (e.g. `--width 320 --height 240` for landscape or `--width 240 --height 320` for portrait on the 2.0" `ST7789V`; defaults to `--size` square when omitted).
- `--clip-fps INDEX=FPS`: override target FPS for an individual 1-based clip index (e.g. `--clip-fps 2=6`).
- `--clip-names <n1> <n2> ...`: optional display labels for each clip (logged on Serial when switching).
- `--clip-trim INDEX=SPEC`: trim one input before sampling. `INDEX` is the 1-based clip number. `SPEC` is `DURATION` (seconds from 0) or `START:DURATION`. `START:` with an empty duration keeps from `START` through EOF. Repeat once per clip. Example: `--clip-trim "5=0.0334:3.0"` skips the first 33.4 ms, then keeps a 3.0 s loop.
- `--clip-crop INDEX=X,Y,W,H`: focus-crop one input in source pixels, overriding `--mode` for that clip. Use `X,Y,W,H` or `X,Y,SIZE` (square). The box is clamped inside the frame, then resized to the output square. Repeat once per clip. Example: `--clip-crop "5=0,46,612"` keeps full width and crops a 612×612 square starting at `(0, 46)`.
- `--mode crop` *(default)*: fills the entire 128×128 screen with no black bars.
- `--mode letterbox`: keeps full original aspect ratio with black bars.
- `--fps 10` or `--fps 12`: use for longer videos (>45–60 s) so they fit in flash with good quality.
- `--quality 75`: starting JPEG quality (`10–95`).
- `--max-kb 2200`: flash size cap in KB (safe max for `Huge APP` is ~2200–2400 KB since code + libraries take ~350–400 KB of the 3 MB app partition).

**Switching animations & live tuning on the ESP32:**
- Press the onboard **`BOOT`** button (`GPIO 0` on ESP32/ESP32-S3, `GPIO 9` on ESP32-C3) at any time during playback to jump immediately to the next bundled animation.
- Over Serial Monitor (`115200` baud), send live commands without reflashing:
  `next` | `prev` | `clip <1..N>` | `rot <0..3>` | `inv <0|1>` | `spi <MHz>` | `test` | `info`

### 2.0" `ST7789V` (`Unvision M200T-RGB-7-V1.0`) Wiring (ESP32 DevKit V1)
Switch between `DISPLAY_ST7789_240X320` and `DISPLAY_ST7735_128X128` in `VideoPlayer/display_config.h`.

| Display Pin | ESP32 DevKit V1 Pin | Notes |
| --- | --- | --- |
| **`CS`** | **`GPIO 5`** | Chip Select |
| **`DC`** | **`GPIO 2`** | Data / Command |
| **`RST`** | **`GPIO 4`** | Hardware Reset |
| **`SDA`** | **`GPIO 23`** | Hardware VSPI MOSI |
| **`SCL`** | **`GPIO 18`** | Hardware VSPI SCLK |
| **`VCC`** | **`3V3`** *(or **`VIN` 5V**)* | Onboard `Q1` 3.3V LDO + `D1–D5` level shifters; try `3V3` first, switch to `VIN` if dim/blank |
| **`GND`** | **`GND`** | Common ground (7-pin header; backlight is hardwired on via `R6 = 5.1 Ω`) |

---

### Step 2 — Check the ESP32 COM Port
Plug in the ESP32 DevKit V1 over USB and find its port (usually `COM5`, ignore Bluetooth COM ports):

```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli board list
```

---

### Step 3 — Compile & Flash to the ESP32
**CRITICAL:** You **must** use `PartitionScheme=huge_app` (`Huge APP (3MB No OTA/1MB SPIFFS)`). Default 1.2 MB app partitions will fail with a "Sketch too big" error.

```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\VideoPlayer"
```

*(If uploading from Arduino IDE instead of CLI: select **Tools → Board → ESP32 Dev Module** and **Tools → Partition Scheme → Huge APP (3MB No OTA/1MB SPIFFS)**, then open `VideoPlayer/VideoPlayer.ino` and click Upload.)*

---

### Step 4 — Verify Playback on Serial Monitor (115200 baud)
After flashing, the ESP32 prints a boot diagnostic on Frame 0:

```text
=== EvaBox 128x128 Video Player ===
Frames: 606 @ 15 fps (2226457 bytes)
  cb: x=0 y=0 w=128 wUsed=128 h=16 px0=0x....
  ...
Frame 0: open=1 decode=1 err=0 128x128 total=61 ms
```

Confirm:
- `open=1 decode=1 err=0`
- Dimensions are `128x128`
- `total` is ~55–65 ms/frame (smooth ~15 fps at 8 MHz SPI)

---

## 2. Verified Hardware, Wiring & Software Setup

### Hardware Profile
| Component | Verified Details |
| --- | --- |
| **Board** | ESP32 DevKit V1 (4 MB Flash) |
| **Display Module** | `KMR1441_SPI V2` — 1.44" 128×128 SPI TFT LCD (Tronic.lk, **no SD card slot** on back) |
| **Driver IC** | Genuine **ST7735S** — verified via `RDDID (0x04) = 0x7C89F0` |
| **GRAM Geometry** | `128×160` (`GM` strapped for `128×160`; hardware column range is **`0..127`**, NOT `2..129`) |
| **Onboard Power PCB** | `U1 = 662K` (XC6206 3.3V LDO, ~250 mV dropout), `J1` is **open**, `R1 = 5.1 Ω` in series with LED backlight |

### Exact Pin Wiring
| Display Pin | ESP32 Pin | Important Notes |
| --- | --- | --- |
| **VCC** | **`VIN` (5V)** | **Required** because `J1` is open and `VCC` feeds the `662K` 3.3V LDO. Feeding `3V3` undervolts the controller. |
| **GND** | **`GND`** | Common ground |
| **CS** | **`GPIO 5`** | Chip Select |
| **RESET** | **`GPIO 4`** | Hardware Reset |
| **A0** *(DC)* | **`GPIO 2`** | Data/Command *(boot strapping pin + onboard LED; works fine, move to `GPIO 27` if boot issues ever occur)* |
| **SDA** *(MOSI)* | **`GPIO 23`** | Hardware VSPI MOSI |
| **SCK** | **`GPIO 18`** | Hardware VSPI Clock |
| **LED** | **`3V3`** | **KEEP ON 3V3 — DO NOT connect to 5V!** `R1` is only `5.1 Ω` directly to the backlight LEDs (unregulated). |

### Installed Toolchain & Libraries (Verified on This Machine)
- **Arduino CLI:** `C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`
- **ESP32 Core:** `esp32:esp32` `3.3.0`
- **Arduino Libraries:**
  - `Adafruit GFX Library` `2.0.1`
  - `Adafruit ST7735 and ST7789 Library` `1.12.0`
  - `Adafruit BusIO` `1.17.4`
  - `JPEGDEC` `1.8.5`
- **Python Environment:** Python 3 with OpenCV (`cv2`) installed.

### Project Folder Structure
```text
Project EvaBox/
├── VideoFile/                  <-- Drop raw input videos here (and this guide)
├── FormattedVideos/
│   ├── convert_video.py        <-- Video-to-MJPEG + index generator (--install updates VideoPlayer)
│   ├── <name>_128x128_15fps.mjpeg
│   └── <name>_128x128_15fps.h
├── VideoPlayer/                <-- Production ESP32 video player sketch
│   ├── VideoPlayer.ino
│   ├── video_data.h            <-- Auto-generated metadata + PROGMEM frame offset table
│   └── src/
│       ├── video.mjpeg         <-- Auto-copied raw concatenated baseline JPEG stream
│       └── video_blob.S        <-- Auto-generated GNU asm .incbin embedding video.mjpeg in .rodata
├── ledDisplay/                 <-- Working 8 MHz static test pattern sketch
├── ReadChipID/                 <-- Bit-banged bidirectional SDA chip-ID reader (confirmed 0x7C89F0)
├── PinTest/                    <-- Toggles CS/DC/RST/MOSI/SCK every 1.5s for multimeter checks
├── TabSweep/                   <-- Interactive tab/offset sweep diagnostic
└── DriverProbe/                <-- Tests ST7735S vs ST7789 via Serial prompts
```

---

## 3. How the Video Pipeline Works

1. **Why MJPEG instead of MP4/H.264?**
   An ESP32 cannot decode H.264/MP4 in real time, and raw RGB565 frames are 32 KB each (~1.4 s max in flash). Baseline MJPEG at 128×128 averages **~3.5 KB/frame**, fitting **~40 seconds at 15 fps (~600 frames)** directly inside the ESP32's internal 4 MB flash with zero external hardware.
2. **Fast compilation via `.incbin` (`src/video_blob.S`):**
   Embedding a 2.1 MB video as a C hex array (`const uint8_t[] = { 0xFF, ... }`) creates an ~11 MB header that makes `g++` crawl or hang. Instead, `video_blob.S` uses the assembler `.incbin` directive to place `video.mjpeg` directly into `.rodata` in flash in <1 second, while `video_data.h` only stores the `uint32_t video_frame_offsets[]` index table (~5 KB).
3. **Full-frame RAM buffer (`frameBuf[128 * 128]`):**
   In `VideoPlayer.ino`, `JPEGDEC` decodes each JPEG frame (`RGB565_LITTLE_ENDIAN`) via `jpegDrawCallback()` into a 32 KB RAM framebuffer (respecting `pDraw->iWidth` row stride vs `pDraw->iWidthUsed`), and then `tft.drawRGBBitmap(0, 0, frameBuf, 128, 128)` sends the entire frame over SPI in one clean burst at **8 MHz**.

### Quick Tweaks in `VideoPlayer/VideoPlayer.ino`
- **Change orientation:** Edit line 124 — `tft.setRotationKMR(2);` (`0`, `1`, `2`, or `3`; all 4 are mapped to exact `128×128` windows on `KMR1441_SPI V2`).
- **Fix inverted colors:** Uncomment line 125 — `tft.invertDisplay(true);`.
- **Disable Frame 0 debug spam:** Set `logCallbacks = false;` on line 86 (by default it only logs Frame 0 once on boot).

---

## 4. Problems We Came Across & How We Solved Them

### Problem 1 — Pure White Screen on Bring-Up (3 Separate Causes!)
- **Symptom:** Backlight lit up brightly, but the LCD stayed pure white regardless of what code ran.
- **Root Causes & Fixes:**
  1. **Adafruit's hidden 32 MHz SPI default:** `Adafruit_ST77xx.cpp` hardcodes `#define SPI_DEFAULT_FREQ 32000000` (32 MHz), and `initR()` takes no clock argument. The ST7735S is only rated to ~15 MHz; 32 MHz over jumper leads corrupts init commands so `DISPON` never latches.
     - **Fix:** Created the `SlowST7735` subclass overriding `void begin(uint32_t) override { Adafruit_ST7735::begin(hz_); }` with `TFT_SPI_HZ = 8000000UL` (**8 MHz**), and explicitly called `SPI.begin(18, -1, 23, -1)`.
  2. **Undervolted controller on `KMR1441_SPI V2`:** PCB inspection showed `U1 = 662K` (3.3V LDO) with jumper `J1` open, meaning feeding 3.3V into `VCC` drops below 3.3V after LDO dropout.
     - **Fix:** Moved `VCC` to **`VIN` (5V)** while keeping `LED` strictly on **`3V3`** (`R1` is only `5.1 Ω`).
  3. **Faulty first ESP32 board:** Even after fixing power and clock, the original ESP32 still failed to drive the panel (likely dead GPIO or weak onboard regulator).
     - **Fix:** Swapped to a different ESP32 DevKit V1 — the display immediately came alive!
- **Library Gotcha Noted:** In `Adafruit_ST7735.h`, `INITR_144GREENTAB` and `INITR_REDTAB` are **both `0x01`** — switching between them changes nothing on the wire.

### Problem 2 — Compiling a 2.12 MB C Header Stalled Arduino Build
- **Symptom:** Putting all 2.12 MB of JPEG bytes as comma-separated hex literals in a `.h` file produced an ~11 MB header that took minutes / hung `g++`.
- **Fix:** Switched to `VideoPlayer/src/video_blob.S` with GNU assembler `.incbin` + a tiny `video_data.h` offset table. Compile/link time dropped to a few seconds.

### Problem 3 — Sketch Too Large for Default ESP32 Flash Partition
- **Symptom:** Standard 1.2 MB app partition cannot hold a ~2.2 MB embedded video + firmware (~2.59 MB total).
- **Fix:** Always compile with `--fqbn esp32:esp32:esp32:PartitionScheme=huge_app` (3 MB APP / 1 MB SPIFFS). `convert_video.py` enforces `--max-kb 2200` by default to guarantee it fits comfortably (~82% of Huge APP flash).

### Problem 4 — Screen Still Showed the Old Static Test Pattern After Converting
- **Symptom:** Video was converted and compile-checked, yet the display still showed the old `ledDisplay.ino` test bars.
- **Root Cause:** Compile verification does not upload to the board — the ESP32 on `COM5` was still running `ledDisplay.ino`.
- **Fix:** Always run `arduino-cli compile --upload -p COM5 ...` and confirm the new startup banner on Serial Monitor (`115200` baud).

### Problem 5 — ~32-Pixel Rainbow Static Strip Along One Edge
- **Symptom:** A 32-pixel wide band of uninitialized rainbow noise stayed visible along one edge of the screen.
- **Root Cause:** `Adafruit_ST7735`'s `INITR_144GREENTAB` offsets left 32 rows of the ST7735S's `128×160` GRAM unwritten and visible.
- **Fix:** Added `tft.clearAllGRAM()` to wipe the full `128×160` GRAM black on startup, plus custom `setRotationKMR(r)` offsets tailored specifically to `KMR1441_SPI V2`.

### Problem 6 — SPI Glitching & Strip Tearing at 12 MHz
- **Symptom:** Pushing decoded MCU strips directly inside `JPEGDEC`'s callback with `setAddrWindow` at 12 MHz over jumper wires caused color/window corruption.
- **Fix:** Kept SPI at the proven **8 MHz** and decoded the entire frame into a 32 KB RAM buffer (`frameBuf[128 * 128]`) first, then pushed the whole frame in a single `tft.drawRGBBitmap(0, 0, frameBuf, 128, 128)` call.

### Problem 7 — 5 Horizontally Compressed / Diagonal Staircase Copies of the Video (`_xstart = 2` Bug)
- **Symptom:** Looked like an image formatting or aspect-ratio tiling issue — the animation repeated ~5 times compressed horizontally with a diagonal slant and a 2 px gap on the left edge.
- **Root Cause:** Zooming in on individual LCD pixels in a photo revealed every scanline stepped **exactly `+2` pixels to the right** per row. Reading the chip ID (`0x7C89F0`) confirmed the `ST7735S` panel is strapped for **`128×160` GRAM** (hardware column range **`0..127`**), NOT `132×162` (`2..129`). Setting `_xstart = 2` sent `CASET = 2..129`, which the ST7735S clamped to `2..127` (**126 pixels wide**). Pushing 128 pixels per row wrapped +2 px onto the next row every single line, creating the diagonal/multi-copy illusion!
- **Fix:** Set `_xstart = 0, _ystart = 0` in `setRotationKMR(2)` (and exact `0`/`32` offsets for all 4 rotations):
  ```cpp
  switch (r & 3) {
    case 0: _xstart = 0;  _ystart = 32; break;  // pins at bottom
    case 1: _xstart = 32; _ystart = 0;  break;
    case 2: _xstart = 0;  _ystart = 0;  break;  // pins at top (default)
    case 3: _xstart = 0;  _ystart = 0;  break;
  }
  ```
- **Takeaway for the future:** Never use `_xstart = 2` on this `KMR1441_SPI V2` panel! If a new video ever looks diagonally sheared or tiled, check `_xstart` / `CASET` width first before blaming the video file.
