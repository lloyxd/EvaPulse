# EvaPulse TotoroBuddy

Interactive desk buddy for the **ESP32 DevKit V1** with three live peripherals:

1. **2.0" 240×320 ST7789V** SPI TFT (`Unvision M200T-RGB-7-V1.0`) — Big, Chu, and Chibi Totoro from LinkClick cel strips
2. **MAX98357A** I2S Class-D amplifier + loud speaker — distinct verification SFX for every motion
3. **MPU-6050 (GY-521)** 6-axis IMU — shake, tap, tilt, flip, spin, freefall, rock, and sleep

Firmware lives in this folder. Pin maps are modular in [`board_pins.h`](board_pins.h) so the same sketch can move to ESP32-S3 or ESP32-C3.

### Documentation

| Doc | Contents |
| --- | --- |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | Dual-core task map, dataflow, sprite pipeline |
| [`docs/MOTION_SOUND_GUIDE.md`](docs/MOTION_SOUND_GUIDE.md) | Gesture → scene → SFX mapping |
| [`docs/ANIMATION_CATALOG.md`](docs/ANIMATION_CATALOG.md) | 25 `AnimSlot` strips for Big / Chu / Chibi |
| [`docs/AUDIO_DESIGN.md`](docs/AUDIO_DESIGN.md) | Synth, EQ, mixer, MAX98357A path |
| [`docs/CLI_REFERENCE.md`](docs/CLI_REFERENCE.md) | Serial command manual |
| [`docs/BOARD_PORTING.md`](docs/BOARD_PORTING.md) | ESP32 DevKit / S3 / C3 pin maps |
| [`docs/HARDWARE_BRINGUP.md`](docs/HARDWARE_BRINGUP.md) | COM5 wiring, SPI→I2C crosstalk fix, Wave 7 audit closure |
| [`docs/AUDIT_CONCURRENCY_SAFETY.md`](docs/AUDIT_CONCURRENCY_SAFETY.md) | Dual-core, watchdog, memory, and safety review |

### Host tools

| Tool | Role |
| --- | --- |
| [`tools/flash_and_verify.ps1`](tools/flash_and_verify.ps1) | Export, host tests, Huge APP flash, `verify_hardware.py` |
| [`tools/verify_hardware.py`](tools/verify_hardware.py) | Live Serial bring-up checks |
| [`tools/sound_test_cli.py`](tools/sound_test_cli.py) | Speaker / volume / EQ bench CLI |
| [`tools/motion_calibrator.py`](tools/motion_calibrator.py) | Guided IMU calibration and orientation |
| [`tools/fps_profiler.py`](tools/fps_profiler.py) | Display smoothness vs dirty-strip / SPI clock |
| [`tools/live_motion_dashboard.py`](tools/live_motion_dashboard.py) | Terminal IMU / scene dashboard |
| [`tools/export_scene_gallery.py`](tools/export_scene_gallery.py) | Host-rendered 4×2 scene gallery PNG |
| [`tests/run_all_tests.py`](tests/run_all_tests.py) | Unified C++ + Python host test runner |

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tests\run_all_tests.py"
.\TotoroBuddy\tools\flash_and_verify.ps1 -Port COM5
```

---

## 1. Wiring (ESP32 DevKit V1 — verified 3-peripheral map)

Keep **display SPI** and **MPU-6050 I2C** on separate buses. Both modules label pins `SDA`/`SCL`; they are not the same wires.

### Power rails

| Rail | Connect |
| --- | --- |
| **VIN (5V)** | Display `VCC` + MAX98357A `VIN` |
| **3V3** | MPU-6050 `VCC` (move to `VIN` only if I2C scan misses `0x68`) |
| **GND** | ESP32 + display + amp + MPU-6050 (common ground; jumper breadboard rail splits) |

USB `VIN` around **5.07 V** is in spec for the amp (`2.5–5.5 V`) and the display LDO.

### 2.0" ST7789V (`M200T-RGB-7-V1.0`)

| Display pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `CS` | `GPIO 5` | Chip select |
| `DC` | `GPIO 2` | Data / command |
| `RST` | `GPIO 4` | Hardware reset |
| `SDA` (MOSI) | `GPIO 23` | VSPI MOSI — **not** MPU SDA |
| `SCL` (SCLK) | `GPIO 18` | VSPI clock — **not** MPU SCL |
| `VCC` | `VIN` (5V) | Onboard LDO + level shifters; try `3V3` only if the module docs require it |
| `GND` | `GND` | Backlight is hard-wired on the 7-pin header |

Default firmware: **27 MHz** SPI after an 8 MHz init, rotation `1` → **320×240 landscape**, invert **on**.

### MAX98357A I2S amplifier

| MAX98357A pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `BCLK` | `GPIO 26` | I2S bit clock |
| `LRC` | `GPIO 27` | I2S word select |
| `DIN` | `GPIO 25` | I2S data |
| `VIN` | `VIN` (5V) | Do **not** power the speaker from `3V3` |
| `GND` | `GND` | Common ground |
| `SD` | floating, or `GPIO 32` | Floating = enabled. Wire `GPIO 32` and set `AMP_SD_PIN` to mute in software |
| `GAIN` | floating (9 dB) | Tie to `VIN` for 6 dB if a 0.5 W speaker distorts |
| `+` / `-` | Speaker | Keep volume modest on USB (firmware default **42%**) |

### MPU-6050 GY-521

| MPU-6050 pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `VCC` | `3V3` first | Onboard 3.3 V LDO; `VIN` (5V) is safe if the clone LDO drops out |
| `GND` | `GND` | Common ground |
| `SDA` | `GPIO 21` | Default ESP32 I2C data |
| `SCL` | `GPIO 22` | Default ESP32 I2C clock |
| `INT` | optional `GPIO 33` | Hardware motion IRQ; firmware also polls at 200 Hz |
| `AD0` | floating / GND | Address **`0x68`** (pull `AD0` high for `0x69`) |
| `XDA` / `XCL` | unused | Aux I2C |

Onboard **BOOT** (`GPIO 0`) is reserved for volume / demo interaction.

### ESP32-S3 and ESP32-C3

`board_pins.h` selects the map from `CONFIG_IDF_TARGET_ESP32S3` / `ESP32C3`. Avoid S3 USB (`GPIO 19/20`), strapping pins, and octal flash/PSRAM (`GPIO 26–37`).

| Signal | ESP32-S3 DevKitC-1 | ESP32-C3 SuperMini-style |
| --- | --- | --- |
| TFT SCLK / MOSI / CS / DC / RST | 12 / 11 / 10 / 9 / 8 | 4 / 6 / 7 / 5 / 10 |
| I2S BCLK / LRC / DIN / SD | 15 / 16 / 17 / 18 | 2 / 3 / 8 / (none) |
| MPU SDA / SCL / INT | 21 / 47 / 14 | 0 / 1 / (none) |
| BOOT | `GPIO 0` | `GPIO 9` |

S3 FQBN example: `esp32:esp32:esp32s3`. C3: `esp32:esp32:esp32c3`. Recheck `VCC` on each TFT module; many S3 breakouts want **3V3** logic and a separate backlight pin.

---

## 2. LinkClick sprite export & RLE compression

Source packs (256×256 cels):

- `C:\Users\const\Documents\GitProjects\LinkClick\characters\totoro_cel`
- `...\chu_totoro_cel`
- `...\chibi_totoro_cel`

Export (from the EvaBox repo root):

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\export_linkclick_sprites.py" `
  --source "C:\Users\const\Documents\GitProjects\LinkClick\characters"

python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\preview_packed_sprites.py"
python -m unittest TotoroBuddy/tests/test_exporter.py
```

Current packed blob: **521 frames**, **622,225 bytes** (~608 KB) of row-indexed RLE.

The exporter writes:

| Artifact | Role |
| --- | --- |
| `TotoroBuddy/sprites_meta.h` | Palettes, `PackedCharDesc` / `PackedAnimDesc` / `PackedFrameDesc` tables |
| `TotoroBuddy/src/sprites.rle` | Packed blob (keep large binaries out of Git) |
| `TotoroBuddy/src/sprites_blob.S` | `.incbin` of `sprites.rle` into `.rodata` |

### Pipeline

1. Premultiplied-alpha downsample to canonical sizes: **Big 116×116**, **Chu 88×88**, **Chibi 68×68**.
2. Threshold alpha ≥ 96, un-premultiply RGB, quantize each character to ≤ 200 colors (palette index `0` = transparent).
3. Store palette entries as **big-endian RGB565** so the ST7789 path can DMA without a byte swap.
4. Trim each frame to a tight opaque bbox (`bbox_x/y/w/h`).
5. Emit a row-offset table (`bbox_h` little-endian `uint16_t` offsets relative to `frame.data_offset`) plus per-row RLE:
   - `0x01..0x7F` — skip N transparent pixels
   - `0x80..0xBF` — solid run of `(op-0x80)+1` pixels + 1 palette index
   - `0xC0..0xFF` — literal run of `(op-0xC0)+1` palette indices
   - `0x00` — end of row (trailing skips omitted)
6. Map all **25** `AnimSlot` values for all 3 characters (reuse identical strips such as Big `spin_hover`). Target blob size **~0.5–1.2 MB**, hard cap **1.6 MB**, so `PartitionScheme=huge_app` (3 MB) still has headroom.

Logical slots vs LinkClick strips (unique per character): Big uses umbrella / `bus_stop_jump` / `roar_laugh`; Chu uses ball / `ocarina_jig` / `leaf_parachute`; Chibi uses `boing_hop` / `leaf_helicopter` / `invisible_pop`.

---

## 3. Motion → interaction → sound

Every MPU-6050 gesture fires immediately (target &lt; 30 ms). Serial `gesture <name>` injects the same path for bench tests.

| MPU-6050 gesture | Big / Chu / Chibi interaction | Speaker SFX |
| --- | --- | --- |
| Mild shake (`shake`) | Startled bounce: Big `react`, Chu jump, Chibi delayed leaf jump + leaves | `shake` + `chu` chirp |
| Hard shake (`hard`) | `SCENE_EARTHQUAKE`: all airborne; Big umbrella-wind → roar-laugh; Chu dizzy; Chibi leaf helicopter; screen shake + acorns | `quake` + `roar` |
| Tap (`tap`) | Big bus-stop jump, Chu ball toss, Chibi boing hop | `tap` boing |
| Double-tap (`dtap`) | `SCENE_PEEKABOO_CHAIN`: Chibi `invisible_pop`, Big umbrella peekaboo, Chu leaf hat + sparkles | `dtap` pop + `chibi` squeak |
| Tilt left / right | Trio faces downhill and slides/walks; continuous `tilt_x_norm` drives 2D gravity | `tilt_l` / `tilt_r` whoosh |
| Tilt forward (`fwd`) | `SCENE_UMBRELLA_RAIN`: rainy weather, Big opens umbrella, Chu & Chibi shelter under it | `rain` drop |
| Tilt back (`back`) | `SCENE_BALL_PASS`: Chu kick, Chibi boop → acorn juggle, Big inspects | `chu` chirp |
| Flip upside-down (`flip`) | `SCENE_UPSIDE_DOWN_FLOAT`: inverted gravity, umbrella spin / leaf parachute / leaf helicopter | `flip` float |
| Spin CW/CCW (`spin`) | `SCENE_SPIN_VORTEX` → `SCENE_SEED_DANCE`; Chu ocarina jig + notes | `spin` + `ocarina` |
| Freefall (`fall`) | `SCENE_FREEFALL_ZERO_G`: weightless fall / wind-float + sparkles | `freefall` whee |
| Gentle rock (`rock`) | Big belly-yawn → sit, Chu ocarina, Chibi sit | `purr` |
| Still ~22 s (`sleep`) | `SCENE_COZY_NAP`: twilight/night, trio curls up with Zzz | `purr` |
| Belly-bounce collision | Chu/Chibi hit Big → elastic launch, Big laugh | `bounce` + squeak/chirp |
| Chu ↔ Chibi bump | Face each other and play ball/acorn | `chu` chirp |
| Idle on desk | Autonomous parade / free roam / seed dance / rain / ball | scene-matched cues |

CLI scene shortcuts: `scene roam|parade|bounce|rain|quake|dance|peekaboo|ball|float|spin|zerog|nap`.

Speaker names for `sfx <name|all>`: `boot shake quake tap dtap tilt_l tilt_r flip spin freefall bounce ocarina dance roar chu chibi purr rain land`.

---

## 4. Compile, flash, Serial CLI

**Partition scheme must be Huge APP (3 MB).** Default 1.2 MB partitions cannot hold the RLE sprite blob.

```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli board list

& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy"
```

Arduino IDE: **ESP32 Dev Module**, **Huge APP (3MB No OTA/1MB SPIFFS)**, open `TotoroBuddy.ino`, Upload.

Serial Monitor: **115200** baud. Commands are case-insensitive.

```text
help | info | imu | imu stream <0|1> | cal
axis <sx> <sy> <sz> [swap]
sfx <name|all>
vol <0..100> | mute <0|1>
gesture <shake|hard|tap|dtap|left|right|fwd|back|flip|spin|fall|rock|sleep>
scene <roam|parade|bounce|rain|quake|dance|peekaboo|ball|float|spin|zerog|nap>
char <big|chu|chibi> <0..24>
weather <sunny|breezy|rainy|twilight|night>
spi <MHz> | rot <0..3> | inv <0|1> | hud <0|1> | test
```

Parser: [`cli/serial_console.h`](cli/serial_console.h) (`totoro::dispatchLine`). Firmware fills `ConsoleCallbacks` with function pointers + `void *ctx` (no `std::function`).

### Live hardware verification

```powershell
python -m pip install pyserial
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\verify_hardware.py" --port COM5
python "...\verify_hardware.py" --port COM5 --sweep
python "...\verify_hardware.py" --port COM5 --monitor 20
python "...\verify_hardware.py" --list-ports
```

The script resets the ESP32 (DTR/RTS), waits for the boot banner, then checks:

- `info` — FPS, free heap, 320×240, sprite frame count, SPI clock
- `imu` — online at `0x68`/`0x69`, ~1 g accel magnitude, gyro, temperature
- speaker — `sfx boot|shake|bounce|ocarina` (or `--sweep` → `sfx all`)
- `gesture hard`, `scene rain`, `scene dance`, `scene peekaboo` with no watchdog/crash and healthy FPS afterwards
- `--monitor <seconds>` — `imu stream 1` and live shake/tilt lines

Exit code **0** = pass. Firmware `info` / `imu` replies should include those fields (key=value is fine), for example:

```text
INFO fps=36.2 freeHeap=168420 screen=320x240 frames=521 spi=27.0MHz
IMU online=1 addr=0x68 ax=0.01 ay=-0.02 az=0.99 mag=0.99 gx=0.3 gy=-0.1 gz=0.2 temp=29.1
```

Host tests (all 16 C++ suites, Python unittests, tool `py_compile`, sprite benchmark, memory analyzer):

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tests\run_all_tests.py"
g++ -std=c++17 -Wall -Wextra -fsyntax-only -I TotoroBuddy TotoroBuddy/cli/serial_console.h
python -m py_compile TotoroBuddy/tools/verify_hardware.py
```

---

## 5. Troubleshooting

### MPU-6050 `3V3` vs `VIN`

Start with **`VCC` → `3V3`**. GY-521 clones regulate to 3.3 V and pull I2C up to that rail. If `imu` reports offline or an I2C scan misses `0x68`/`0x69`, move **`VCC` → `VIN` (5V)** — the onboard LDO still keeps SDA/SCL at 3.3 V. Confirm `AD0` is not floating high (that selects `0x69`). Common clone `WHO_AM_I` values (`0x68/70/71/72/73/98`) are accepted.

If axes feel mirrored, remap without reflashing:

```text
axis 1 -1 1        # invert Y
axis -1 -1 1       # 180° yaw
axis 1 1 1 swap    # swap X/Y after a 90° breadboard rotate
cal                # hold still; gyro bias only, gravity magnitude preserved
```

### USB brownout / volume headroom

MAX98357A current spikes on loud transients can brown-out a USB-powered DevKit (`rst:0x1` / `Brownout detector`). Keep `vol` near **42**, add **100–470 µF** across amp `VIN`–`GND`, and power the amp from `VIN` rather than `3V3`. If the speaker crackles, drop `GAIN` (tie `GAIN` to `VIN` for 6 dB) or lower `vol`. `mute 1` should silence I2S; wire `SD` to `GPIO 32` if you need hardware shutdown.

### Display grey / blank / sheared

A lit grey panel means backlight power but no valid SPI init. Check the five TFT wires, press `EN`, and confirm display `SDA`/`SCL` are **GPIO 23/18**, not the MPU’s 21/22. If the image is shifted or colors invert, use `rot 0..3` and `inv 0|1`. If jumper wires glitch at 27 MHz, try `spi 16` or `spi 8`. `test` runs the RGB color-bar pattern. `hud 1` shows FPS / IMU / scene.

### Sketch too big / wrong firmware

Always compile with `PartitionScheme=huge_app`. After upload, `info` must report TotoroBuddy fields (sprite frames, IMU), not the old VideoPlayer banner. Re-run the exporter if `frames=0`.

### Serial port

`COM5` is the usual DevKit V1 UART. Ignore Bluetooth COM ports. Close Arduino Serial Monitor before `verify_hardware.py` — only one process can own the port.

---

## Folder map

```text
TotoroBuddy/
  board_pins.h          modular TFT / I2S / I2C / BOOT pins
  app_types.h           gestures, scenes, SFX, packed sprite descriptors
  cli/serial_console.h  host-testable CLI parser + Arduino poller
  docs/                 architecture, bring-up, CLI, audio, audit
  tools/verify_hardware.py
  tools/flash_and_verify.ps1
  tools/sound_test_cli.py
  tools/motion_calibrator.py
  tools/fps_profiler.py
  tools/live_motion_dashboard.py
  tools/export_scene_gallery.py
  tools/export_linkclick_sprites.py
  tests/run_all_tests.py
  motion/  audio/  gfx/  sim/
  sprites_meta.h + src/sprites.rle + src/sprites_blob.S
```

---

## Verified milestone snapshot (`COM5`)

- **Live hardware verification:** `14/14 PASS` (2.0" `ST7789V` `320×240` @ `27.0 MHz` SPI, `MPU-6500` `0x68` `WHO_AM_I=0x70` `temp=34.0°C` `err=0`, `MAX98357A` I2S 13-sound speaker sweep).
- **Smoothness & footprint:** **`28.4 FPS`** live post-stress, `521` LinkClick Studio Ghibli cel frames (`604.6 KB` RLE, `29.6×` RGBA compression), interactive **Soot Sprites (`Susuwatari`)** + rolling ball + sprouting seeds + emotion bubbles, **`1,068 KB` (`33%`)** of `Huge APP` flash, **`276 KB`** free SRAM.
- **Host verification:** `python TotoroBuddy\tests\run_all_tests.py` — **21 C++ suites + 3 Python test suites + 8 tools (`6,197` checks, `0` failures)** across `160` atomic TotoroBuddy commits (`180` total on `feat/display-st7789-2inch`).
