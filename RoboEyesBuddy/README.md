# EvaPulse RoboEyesBuddy

Animated robot eyes for the **ESP32 DevKit V1** that watch, blink, and react when you pick the board up, shake it, or flip it. The sketch drives three live peripherals:

1. **2.0" 240×320 ST7789V** SPI IPS TFT — full-color 320×240 landscape eyes
2. **MAX98357A** I2S Class-D amplifier + loud speaker — Wall-E / Vector style robot voices
3. **MPU-6050 / MPU-6500 (GY-521)** 6-axis IMU — pickup, put-down, shake, tap, tilt, flip, spin, freefall, rock, and sleep

Firmware lives in this folder. Pin maps are modular in [`board_pins.h`](board_pins.h) so the same sketch can move to ESP32-S3 or ESP32-C3. Shared moods, events, and SFX IDs live in [`eyes_types.h`](eyes_types.h).

The animation model follows [FluxGarage RoboEyes](https://github.com/FluxGarage/RoboEyes): smooth tweened rounded-rectangle eyes, moods, blink, laugh, confused, idle glances, cyclops, curiosity, sweat, and H/V flicker. RoboEyesBuddy keeps that feature set and adds IPS full-color rendering plus live IMU reactions.

---

## 1. FluxGarage RoboEyes parity + IPS enhancements

| FluxGarage RoboEyes | RoboEyesBuddy |
| --- | --- |
| `DEFAULT` / `HAPPY` / `ANGRY` / `TIRED` moods | Same four, plus `SURPRISED`, `LOVE`, `DIZZY`, `SCARED`, `CURIOUS`, `SLEEPY` |
| `setPosition()` N / NE / E / SE / S / SW / W / NW | Same 8-way gaze, plus continuous analog gaze from IMU tilt |
| Autoblinker with interval + variation | Same, running by default on the idle face |
| Idle mode random glances | Same, plus curiosity while the board is held |
| `anim_laugh()` vertical bounce | Same, triggered by double-tap |
| `anim_confused()` horizontal shake | Same, triggered by a mild shake |
| `blink()` / one-eye blink | Same, plus wink from the Serial CLI |
| Cyclops (single centered eye) | Same (`cyclops 0\|1`) |
| Curiosity (outer eye grows when looking far left/right) | Same |
| Sweat drops on the forehead | Same, used on pickup, shake, and scare |
| Horizontal / vertical flicker | Same, used on pickup, dizzy, and upside-down |
| Configurable width, height, radius, spacing | Scaled for 320×240: ~88×96 px eyes, 22 px radius, 28 px gap |
| Monochrome OLED via Adafruit GFX | Full-color ST7789V IPS: mood glow, specular glint, hearts, dizzy spirals, Zzz, corner HUD |
| Manual mood / animation calls | Instant mood + robot-voice SFX from pickup, put-down, shake, tap, flip, and the rest of the motion matrix |

OLED-style jet-black canvas, dirty-strip skipping, and 27 MHz SPI keep the face in the **35–55 FPS** range on the verified DevKit wiring.

---

## 2. Wiring (ESP32 DevKit V1 — verified 3-peripheral map)

Keep **display SPI** and **MPU I2C** on separate buses. Both modules label pins `SDA`/`SCL`; they are not the same wires.

### Power rails

| Rail | Connect |
| --- | --- |
| **VIN (5V)** | Display `VCC` + MAX98357A `VIN` |
| **3V3** | MPU-6050 / MPU-6500 `VCC` (move to `VIN` only if I2C scan misses `0x68`) |
| **GND** | ESP32 + display + amp + MPU (common ground; jumper breadboard rail splits) |

USB `VIN` around **5.07 V** is in spec for the amp (`2.5–5.5 V`) and the display LDO.

### 2.0" ST7789V

| Display pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `CS` | `GPIO 5` | Chip select |
| `DC` | `GPIO 2` | Data / command |
| `RST` | `GPIO 4` | Hardware reset |
| `SDA` (MOSI) | `GPIO 23` | VSPI MOSI — **display only**, not MPU SDA |
| `SCL` (SCLK) | `GPIO 18` | VSPI clock — **display only**, not MPU SCL |
| `VCC` | `VIN` (5V) | Onboard LDO + level shifters |
| `GND` | `GND` | Backlight is hard-wired on the 7-pin header |

Default firmware: **27 MHz** SPI after an 8 MHz init, rotation `1` → **320×240 landscape**, invert **on**.

### MAX98357A I2S amplifier

| MAX98357A pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `BCLK` | `GPIO 26` | I2S bit clock |
| `LRC` | `GPIO 27` | I2S word select |
| `DIN` | `GPIO 25` | I2S data |
| `VIN` | `VIN` (5V) | Power the speaker from `VIN`, not `3V3` |
| `GND` | `GND` | Common ground |
| `SD` | floating | Floating = enabled (`AMP_SD_PIN = -1`) |
| `GAIN` | floating (9 dB) | Tie to `VIN` for 6 dB if a 0.5 W speaker distorts |
| `+` / `-` | Speaker | Firmware default volume **42%** |

I2S format: **22050 Hz**, 16-bit stereo Philips.

### MPU-6050 / MPU-6500 GY-521

| MPU pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `VCC` | `3V3` first | Onboard 3.3 V LDO; `VIN` (5V) is safe if the clone LDO drops out |
| `GND` | `GND` | Common ground |
| `SDA` | `GPIO 21` | Default ESP32 I2C data |
| `SCL` | `GPIO 22` | Default ESP32 I2C clock |
| `AD0` | `GND` | Address **`0x68`** (pull `AD0` high for `0x69`) |
| `INT` | unused | Firmware polls in the Core-1 SPI-quiet inter-frame window |
| `XDA` / `XCL` | unused | Aux I2C |

I2C runs at **100 kHz** so breadboard jumpers stay reliable. Onboard **BOOT** (`GPIO 0`) is reserved.

### ESP32-S3 and ESP32-C3

`board_pins.h` selects the map from `CONFIG_IDF_TARGET_ESP32S3` / `ESP32C3`. Avoid S3 USB (`GPIO 19/20`), strapping pins, and octal flash/PSRAM (`GPIO 26–37`).

| Signal | ESP32-S3 DevKitC-1 | ESP32-C3 SuperMini-style |
| --- | --- | --- |
| TFT SCLK / MOSI / CS / DC / RST | 12 / 11 / 10 / 9 / 8 | 4 / 6 / 7 / 5 / 10 |
| I2S BCLK / LRC / DIN / SD | 15 / 16 / 17 / 18 | 2 / 3 / 8 / (none) |
| MPU SDA / SCL | 21 / 47 | 0 / 1 |
| BOOT | `GPIO 0` | `GPIO 9` |

S3 FQBN example: `esp32:esp32:esp32s3`. C3: `esp32:esp32:esp32c3`. Recheck `VCC` on each TFT module.

---

## 3. Motion / Pickup / Shake → Eye Mood → Robot Voice SFX

Every MPU event fires immediately (target under 35 ms). Serial `event <name>` injects the same path for bench tests.

| Motion / pickup / shake | Eye mood + animation | Banner | Robot voice SFX |
| --- | --- | --- | --- |
| Boot | Default idle eyes, autoblink | — | `boot` rising C5–G5–C6–E6 triad |
| **Picked up** (`pickup`) | Instant `SURPRISED` + startled pop + vertical flicker + sweat; after ~0.9 s `CURIOUS` with live tilt gaze | `PICKED UP!` | `pickup` rising “ooooh-wheep?!” |
| **Put down** (`putdown`) | Soft `HAPPY` + blink, then settle to `DEFAULT` idle glances | `COZY!` | `putdown` downward “mm-boop” |
| Mild shake (`shake`) | `CURIOUS` + confused horizontal shake + flicker + sweat | `WHOA?` | `confused` FM warble |
| Hard shake (`hard`) | `DIZZY` + spinning spirals + sweat; a second shake while dizzy escalates to `ANGRY` | `DIZZY!` / `HEY!` | `dizzy` swirl, then `angry` grumble |
| Tap (`tap`) | `SURPRISED` + startled pop | `BOOP!` | `boop` digital chirp |
| Double-tap (`dtap`) | `HAPPY` + laugh bounce | `HEHE!` | `giggle` 4-note arpeggio |
| Tilt left / right / fwd / back | Continuous analog gaze; curiosity grows the outer eye | — | eyes follow; no dedicated cue |
| Flip upside-down (`flip`) | `SCARED` + rapid vertical flicker + sweat | `UH-OH!` | `scared` shivering trill |
| Freefall (`freefall`) | `SURPRISED` + startled + vertical flicker | `WHEEE!` | `whee` rising whistle |
| Spin (`spin`) | `DIZZY` + dizzy animation | `SPIN!` | `dizzy` swirl |
| Gentle rock (`rock`) | `LOVE` + hearts / blush; clears irritation | `LOVE` | `love` purr + major-3rd bell |
| Still ~20 s on desk (`sleep`) | `TIRED` then `SLEEPY` + floating Zzz | `ZZZ` | `sleep` descending sigh |
| Held and tilted | Analog gaze `[-1..+1]` + inertial lag so the eyes feel seated in the glass | — | — |
| Idle on desk | Autoblink + idle glances in `DEFAULT` | — | — |

Speaker names for `sfx <name\|all>`:

```text
boot pickup putdown boop giggle confused dizzy angry scared love sleep whee
```

CLI mood names:

```text
default happy angry tired surprised love dizzy scared curious sleepy
```

---

## 4. Compile, flash, Serial CLI

**Partition scheme: Huge APP (3 MB).** Eyes firmware is small, but the same FQBN as the rest of EvaPulse keeps the upload recipe consistent.

```powershell
arduino-cli compile --upload -p COM5 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app RoboEyesBuddy
```

From the EvaBox repo root. If `arduino-cli` is not on `PATH`:

```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli board list
& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\RoboEyesBuddy"
```

Arduino IDE: **ESP32 Dev Module**, **Huge APP (3MB No OTA/1MB SPIFFS)**, open `RoboEyesBuddy.ino`, Upload.

Serial Monitor: **115200** baud. Commands are case-insensitive.

```text
help | info | imu | imu stream <0|1> | cal
mood <default|happy|angry|tired|surprised|love|dizzy|scared|curious|sleepy>
anim <blink|wink|laugh|confused|dizzy|startled>
pos <c|n|ne|e|se|s|sw|w|nw>
theme <cyan|emerald|amber|sakura|violet|white>
cyclops <0|1> | sweat <0|1> | curious <0|1>
event <pickup|putdown|shake|hard|tap|dtap|left|right|flip|spin|freefall|rock|sleep>
sfx <boot|pickup|putdown|boop|giggle|confused|dizzy|angry|scared|love|sleep|whee|all>
vol <0..100> | mute <0|1>
hud <0|1> | spi <MHz> | rot <0..3> | inv <0|1>
```

Parser: [`cli/robo_cli.h`](cli/robo_cli.h). Firmware fills `RoboCliCallbacks` with function pointers + `void *ctx`.

Expected telemetry (key=value is fine):

```text
INFO fps=36.2 heap=168420 screen=320x240 spi=27.0MHz
IMU online=1 addr=0x68 |a|=0.99g gx=0.3 gy=-0.1 gz=0.2 temp=29.1C err=0
```

### Live hardware verification

```powershell
python -m pip install pyserial
python "C:\Users\const\Documents\Arduino\Project EvaBox\RoboEyesBuddy\tools\verify_roboeyes.py" --port COM5 --baud 115200
python "...\verify_roboeyes.py" --port COM5 --no-reset
python "...\verify_roboeyes.py" --port COM5 --sweep
python "...\verify_roboeyes.py" --port COM5 --monitor 20
python "...\verify_roboeyes.py" --list-ports
```

The script resets the ESP32 (DTR/RTS) unless `--no-reset` is set, waits for a `roboeyesbuddy` / `roboeyes` boot banner, then checks:

- `info` — FPS ≥ 18, heap ≥ 20 KB, `320x240`, SPI MHz
- `imu` — `addr=0x68` or `0x69`, `|a|` in `0.7..1.3g`, gyro XYZ, temp `5..70C`, `err=0`
- speaker — `sfx boot`, `sfx pickup`, `sfx dizzy`, `sfx giggle` (or `--sweep` → `sfx all`)
- synthetic events — `event pickup|shake|hard|dtap|flip|putdown` with instant mood + SFX
- zero `guru meditation` / `task watchdog` / `brownout` / `panic` markers
- `--monitor SEC` — `imu stream 1` and live shake / pickup / tilt lines

Exit code **0** = pass. The script prints a PASS/FAIL table.

### Host mood gallery

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\RoboEyesBuddy\tools\export_eyes_gallery.py"
```

The exporter compiles a temporary C++17 renderer against [`eyes/robo_eyes_engine.h`](eyes/robo_eyes_engine.h) and [`gfx/eyes_renderer.h`](gfx/eyes_renderer.h), draws eight 320×240 frames, checks they are non-blank and distinct, and writes [`preview_out/roboeyes_gallery.png`](preview_out/roboeyes_gallery.png) as a labeled 4×2 sheet:

`DEFAULT` · `HAPPY / LAUGH` · `ANGRY` · `TIRED / SLEEPY` · `SURPRISED / PICKED UP` · `DIZZY / SHAKEN` · `LOVE / ROCKED` · `SCARED / UPSIDE DOWN`

`preview_out/` is gitignored. Needs `g++` (C++17) on `PATH`.

Host syntax checks:

```powershell
python -m py_compile RoboEyesBuddy/tools/verify_roboeyes.py RoboEyesBuddy/tools/export_eyes_gallery.py
g++ -std=c++17 -Wall -Wextra -fsyntax-only -I RoboEyesBuddy RoboEyesBuddy/cli/robo_cli.h
```

---

## 5. Troubleshooting

### MPU-6050 / MPU-6500 `3V3` vs `VIN`

Start with **`VCC` → `3V3`**. GY-521 clones regulate to 3.3 V and pull I2C up to that rail. If `imu` reports offline or an I2C scan misses `0x68`/`0x69`, move **`VCC` → `VIN` (5V)** — the onboard LDO still keeps SDA/SCL at 3.3 V. Confirm `AD0` is tied to GND for `0x68`. Common clone `WHO_AM_I` values (`0x68/0x69/0x70–0x73/0x98`) are accepted. `cal` recalibrates gyro bias while the board sits still. `|a|` should sit near **1.00 g** at rest; `err` should stay **0**.

### Pickup / shake never fires

The classifier arms pickup after the board has been still on the desk for ~800 ms. Set the DevKit down, wait a second, then lift. Mild shake needs alternating motion; a single bump is a tap. If axes feel mirrored, check breadboard orientation — display SPI (`GPIO 23/18`) must stay off the MPU I2C pins (`GPIO 21/22`).

### USB brownout / volume headroom

MAX98357A current spikes on loud transients can brown-out a USB-powered DevKit (`Brownout detector`). Keep `vol` near **42**, add **100–470 µF** across amp `VIN`–`GND`, and power the amp from `VIN` rather than `3V3`. If the speaker crackles, drop `GAIN` (tie `GAIN` to `VIN` for 6 dB) or lower `vol`. `mute 1` should silence I2S.

### Display grey / blank / sheared

A lit grey panel means backlight power but no valid SPI init. Check the five TFT wires, press `EN`, and confirm display `SDA`/`SCL` are **GPIO 23/18**, not the MPU’s 21/22. If the image is shifted or colors invert, use `rot 0..3` and `inv 0|1`. If jumper wires glitch at 27 MHz, try `spi 16` or `spi 8`. `hud 1` shows FPS / mood / tilt.

### Sketch too big / wrong firmware

Compile with `PartitionScheme=huge_app`. After upload, the boot banner must mention **RoboEyesBuddy** / **roboeyes**, and `info` must report `320x240`. If the old TotoroBuddy or VideoPlayer banner appears, the wrong sketch is on the chip.

### Serial port

`COM5` is the usual DevKit V1 UART. Ignore Bluetooth COM ports. Close Arduino Serial Monitor before `verify_roboeyes.py` — only one process can own the port. Use `--no-reset` if another tool already opened the port and you only want to attach.

### Gallery export fails

`export_eyes_gallery.py` needs `g++` and the engine/renderer headers. A blank-frame error means the host renderer produced a near-empty canvas; a distinct-frame error means two moods drew the same pixels. Re-run after the firmware headers compile cleanly on the host.

---

## Folder map

```text
RoboEyesBuddy/
  board_pins.h              modular TFT / I2S / I2C / BOOT pins
  eyes_types.h              moods, gaze, themes, motion events, SFX IDs
  RoboEyesBuddy.ino         dual-core firmware sketch
  display_driver.h          ST7789V 320x240 strip driver
  eyes/robo_eyes_engine.h   FluxGarage-style tweened eye engine
  gfx/eyes_renderer.h       RGB565 strip renderer + HUD
  motion/                   MPU driver, pickup/shake classifier, engine
  audio/                    robot voice bank + I2S mixer
  sim/eyes_behavior.h       motion → mood / anim / SFX brain
  cli/robo_cli.h            Serial CLI parser
  tools/verify_roboeyes.py  live COM5 hardware verifier
  tools/export_eyes_gallery.py
  preview_out/              generated gallery PNG (gitignored)
```
