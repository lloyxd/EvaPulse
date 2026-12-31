# TotoroBuddy Hardware Bring-up

Verified on a live **ESP32 DevKit V1** session, Serial **`COM5`**, Huge APP partition. Firmware banner:

```text
=== EvaPulse TotoroBuddy (LinkClick Trio + MPU-6050 + MAX98357A) ===
```

Keep display SPI and IMU I2C on **separate buses**. Both modules print `SDA`/`SCL` on the silkscreen; they are different wires.

---

## 1. Power rails

| Rail | Connect |
| --- | --- |
| **VIN (5 V)** | ST7789V `VCC` + MAX98357A `VIN` |
| **3V3** | MPU `VCC` first (move to `VIN` only if I2C scan misses `0x68`) |
| **GND** | ESP32 + display + amp + MPU (common ground; jumper breadboard rail splits) |

USB `VIN` around **5.07 V** is in spec for the amp (2.5–5.5 V) and the display LDO.

---

## 2. MPU-6050 / MPU-6500 (GY-521) — COM5 result

### Detection

Live boot on `COM5` reported:

```text
[MPU] detected addr=0x68 WHO_AM_I=0x70
MPU-6050 init: ONLINE (addr=0x68 who=0x70)
IMU online=1 addr=0x68 who=0x70 ... |a|=0.998g
```

The GY-521 clone on this desk is an **MPU-6500-compatible** die (`WHO_AM_I=0x70`) sitting at the MPU-6050 address **`0x68`**. Firmware accepts `0x68`, `0x69`, `0x70`–`0x73`, and `0x98`.

| MPU pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `VCC` | `3V3` first | Onboard 3.3 V LDO |
| `GND` | `GND` | Common ground |
| `SDA` | `GPIO 21` | I2C data |
| `SCL` | `GPIO 22` | I2C clock |
| `INT` | optional `GPIO 33` | Firmware polls; IRQ is unused in the 100 Hz task |
| `AD0` | GND / floating | Address `0x68` (`AD0` high → `0x69`) |

### 100 kHz breadboard I2C, zero-NACK tuning

The first COM5 flash used **400 kHz** I2C plus a high-priority Core 0 poller. Breadboard jumpers NACKed, and Core 0 hit the task watchdog.

The verified fix, now in firmware:

| Knob | Value | Why |
| --- | --- | --- |
| `MPU_I2C_HZ` | **100000** (100 kHz) | Breadboard capacitance; 400 kHz edges were marginal |
| `Wire.setTimeOut` | **15 ms** | Fail fast, then recover |
| Sample rate | **100 Hz** (`SMPLRT_DIV=9`, 44 Hz DLPF) | Matches the motion task period |
| Motion task | Core 0, **priority 1**, 10 ms `vTaskDelayUntil` | Always yields ≥ 1 tick so `IDLE0` runs |
| Recover | After 8 consecutive read fails, `Wire.begin` + reconfigure | Soft I2C recovery |

After this tuning, live `verify_hardware.py` on `COM5` logged **zero task-watchdog warnings** and a clean Serial stream (`13/14` checks; the leftover boot-temp print is a setup-order issue, not an I2C NACK).

If `imu` still reports offline: reseat SDA/SCL, confirm `AD0`, try `VCC` on `VIN` (the clone LDO still keeps the bus at 3.3 V). Remaining NACKs and false 8 g spikes after this 100 kHz tuning were breadboard SPI→I2C crosstalk; see [§4](#4-breadboard-spii2c-crosstalk-root-cause--spi-quiet-window-fix).

### Temperature formula: `0x68` vs `0x70`

The raw temperature word is the same register burst (`0x3B`, 14 bytes). The scale is **not**:

| `WHO_AM_I` | Die | Formula in firmware |
| --- | --- | --- |
| `0x68` (and other MPU-6050 IDs) | MPU-6050 | `temp_c = raw / 340.0 + 36.53` |
| `0x70` … `0x73` | MPU-6500 family | `temp_c = raw / 333.87 + 21.0` |

Using the 6050 formula on the COM5 `0x70` part reports a nonsense die temperature. After the 6500 formula, `imu` temperature is a plausible room-adjacent reading. Accel/gyro scales stay **4096 LSB/g** (±8 g) and **32.8 LSB/dps** (±1000 dps) for both IDs.

Calibration (`cal` or boot): 120 samples, gyro bias only plus gravity-magnitude restore so a tilted desk still reads ~1 g.

---

## 3. 2.0" ST7789V (`M200T-RGB-7-V1.0`)

| Display pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `CS` | `GPIO 5` | Chip select |
| `DC` | `GPIO 2` | Data / command |
| `RST` | `GPIO 4` | Hardware reset |
| `SDA` (MOSI) | `GPIO 23` | VSPI MOSI — **not** MPU SDA |
| `SCL` (SCLK) | `GPIO 18` | VSPI clock — **not** MPU SCL |
| `VCC` | `VIN` (5 V) | Onboard LDO + level shifters |
| `GND` | `GND` | Backlight is hard-wired on the 7-pin header |

Firmware: init at ≤ **8 MHz**, then pixel clock **27 MHz**, rotation `1` → **320×240 landscape**, invert **on**. Palettes and strip buffers are **RGB565 big-endian**, so `writePixels(..., true, true)` streams with no byte swap.

### COM5 display bring-up

First live frame: panel up at 320×240, 27 MHz SPI, ~282 KB free heap reported by the sketch.

**Bottleneck:** `drawMs = 471 ms` because the meadow background evaluated per-pixel trig across 76,800 pixels (~2 FPS).

**Fix:** integer LUTs in [`gfx/scene_bg.h`](../gfx/scene_bg.h) — per-frame sky gradient, hill ridges, grass sway, and a 256-entry sine table. Scanlines no longer call `sinf` / `cosf` / `sqrtf`. Combined with the dual-core 16 px strip pipeline, frame time dropped from **471 ms → ~49 ms** (~20–22 FPS). Post-Wave-3 `COM5` `info` reported `fps=22.0`, `spi=27.0MHz`, `frames=521`.

If jumper wires glitch at 27 MHz, drop to `spi 16` or `spi 8`. `test` draws RGB color bars. `rot 0..3` and `inv 0|1` fix orientation/color. A lit grey panel means backlight power with no valid SPI init — check the five TFT wires and confirm MOSI/SCLK are **23/18**.

---

## 4. Breadboard SPI→I2C Crosstalk Root Cause & SPI-Quiet-Window Fix

On the **ESP32 DevKit V1**, `GPIO 23` (SPI MOSI @ **27 MHz**) sits physically adjacent to `GPIO 22` (I2C SCL) and `GPIO 21` (I2C SDA). Breadboard jumpers couple those edges into the MPU bus.

Polling the MPU-6050/6500 from **Core 0** concurrently with 27 MHz SPI bursts produced:

- I2C **NACKs** (`err` climbing, `imu` dropping offline)
- false **8 g** accel spikes
- nonsense die temperature from corrupted `0x3B` bursts

The verified firmware fix keeps the same wiring:

| Knob | Value | Why |
| --- | --- | --- |
| I2C sample window | Core 1 **inter-frame + mid-frame SPI-quiet window** | MPU reads run only while MOSI is idle |
| Bus recovery | **9 SCL clocks** with SDA released, then STOP, then `Wire.begin` | Clocks a slave that is holding SDA low |
| Sample guard | Reject `0x00` / `0xFF` outlier bursts | Crosstalk fills the 14-byte read with stuck-low or stuck-high bytes |

After this change, live `COM5` IMU telemetry stayed at **`err=0`** with an accurate **`~35.6°C`** die temperature. The display still streams at 27 MHz. No jumper was moved.

---

## 5. MAX98357A I2S + 0.5 W speaker

| MAX98357A pin | ESP32 DevKit V1 | Notes |
| --- | --- | --- |
| `BCLK` | **`GPIO 26`** | I2S bit clock |
| `LRC` | **`GPIO 27`** | I2S word select |
| `DIN` | **`GPIO 25`** | I2S data |
| `VIN` | `VIN` (5 V) | Power the amp from 5 V |
| `GND` | `GND` | Common ground |
| `SD` | floating, or `GPIO 32` | Floating = enabled. `AMP_SD_PIN` is `-1` until SD is wired |
| `GAIN` | floating (9 dB) | Tie to `VIN` for 6 dB if the 0.5 W speaker distorts |
| `+` / `-` | 0.5 W speaker | Keep volume modest on USB |

I2S: native `i2s_std`, 22,050 Hz, 16-bit stereo (mono duplicated), DMA 6 × 256 frames. Audio task: Core 0, priority 2.

COM5: `MAX98357A init: OK`. Spot checks `sfx boot|shake|bounce|ocarina` played on the loudspeaker.

### USB power safety (0.5 W speaker)

MAX98357A current spikes on loud transients can brown-out a USB-powered DevKit (`rst:0x1` / `Brownout detector was triggered`).

| Practice | Setting |
| --- | --- |
| Default volume | **`AUDIO_INIT_VOL = 42`** |
| Soft clip | Cubic `softLimit` into ±0.95 |
| Amp rail | `VIN` 5 V, never `3V3` |
| Bulk cap | **100–470 µF** across amp `VIN`–`GND` if USB sags |
| Distortion | Lower `vol`, or `GAIN` to 6 dB |
| Silence | `mute 1`; wire `SD` to `GPIO 32` for hardware shutdown |

BOOT hold cycles volume steps `{25, 42, 62, 82, 15}`. Stay at 42% on USB; use a powered hub or 5 V supply before chasing 82%.

---

## 6. Flash / Serial checklist

```powershell
$cli = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
& $cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy"
```

Partition **must** be Huge APP (3 MB). Default 1.2 MB partitions cannot hold the RLE blob.

Serial Monitor **115200**. Close it before `verify_hardware.py` — only one process can own `COM5`. Ignore Bluetooth COM ports. Opening `COM5` toggles DTR/RTS and resets the ESP32.

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\verify_hardware.py" --port COM5
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\analyze_memory.py"
```

Healthy `info` / `imu` lines look like:

```text
INFO fps=22.0 ... display=320x240 ... spi=27.0MHz frames=521 ... imu=ONLINE addr=0x68 who=0x70
IMU online=1 addr=0x68 who=0x70 ... |a|=0.998g ... temp=...C
```

---

## 7. Pin conflict reminders

| Bus | Pins | Peripheral |
| --- | --- | --- |
| VSPI | 18 / 23 / 5 / 2 / 4 | ST7789V |
| I2S | 26 / 27 / 25 | MAX98357A |
| I2C | 21 / 22 | MPU-6500 @ 0x68 |
| BOOT | 0 | Scene cycle / volume |

`board_pins.h` also carries ESP32-S3 and ESP32-C3 maps. Recheck TFT `VCC` on those modules; many want 3V3 logic and a separate backlight pin.

---

## 8. Wave 7 closure of concurrency / safety findings

[`AUDIT_CONCURRENCY_SAFETY.md`](AUDIT_CONCURRENCY_SAFETY.md) listed one P0 and fourteen P1 items. Wave 7 closed every one of them in firmware:

| ID | Finding | Closed by |
| --- | --- | --- |
| **P0-1** | `cal` ran MPU I2C on Core 1 while the motion task owned `Wire` | Recalibration is posted to the Core 0 motion task; Core 1 never touches `Wire` after `startTask()` |
| **P1-1** | Core 1 read live MPU / mixer fields without synchronization | IMU identity/error counters, mixer peak, active-voice count, volume, and mute are published as atomics or mux-protected snapshots |
| **P1-2** | Axis-map writes raced `readSample` | Axis map updates run on the motion task (or under the existing mux) |
| **P1-3** | Motion critical section covered filter + gesture + metrics | Filter/detector run unlocked on Core 0; the mux covers snapshot / raw / metrics publish only |
| **P1-4** | I2C recovery did not clock a stuck slave off the bus | 9-SCL + STOP recovery, Core 0 only |
| **P1-5** | JSON telemetry could overflow `telemetryBuf[384]` | Buffer raised to 512 bytes |
| **P1-6** | `spi nan` bypassed the MHz clamp | Non-finite `spi` values are rejected |
| **P1-7** | RLE decoder walked the blob with no end pointer | Blitter receives blob length and aborts out-of-range rows / offsets |
| **P1-8** | Audio task stack was tight; no high-water check | PCM scratch moved to BSS, audio stack raised, high-water logged after boot |
| **P1-9** | Audio task yielded only on silence or I2S failure | Explicit yield after each block so `IDLE0` stays schedulable |
| **P1-10** | `presentFrame` waited forever on the compositor | Ready wait uses a timeout, then invalidates strips and falls back to the synchronous path |
| **P1-11** | USB 5 V brownout at high volume / stacked voices | USB volume cap unless a powered-rail flag is set; amp stays on the documented 42% default |
| **P1-12** | `play()` stored unsanitized SFX gain | Same sanitizer as melody: non-finite → 1.0, clamp `[0, 1]` |
| **P1-13** | `Serial.printf` from the motion task vs Core 1 Serial | Recovery/calibration set an atomic flag; Core 1 prints the message |
| **P1-14** | Async compositor job used a binary semaphore without a generation count | Job/ready handshake carries a strip generation; actor/state buffers stay in static storage for `presentFrame` |

The SPI-quiet-window IMU path in [§4](#4-breadboard-spii2c-crosstalk-root-cause--spi-quiet-window-fix) is the live-hardware companion to P1-4: I2C stays off the 27 MHz MOSI bursts, and a stuck bus still gets 9 SCL clocks.

---

## 9. Final live `COM5` verification telemetry (`14/14 PASS`)

- **MPU-6500 (`0x68`, `WHO_AM_I=0x70`) warm-reset fix:** Issuing `PWR_MGMT_1=0x80` + `SIGNAL_PATH_RESET=0x07` + `PWR_MGMT_2=0x00` + `ACCEL_CONFIG` readback and switching `readRegs()` from repeated-START (`endTransmission(false)`) to clean STOP (`endTransmission(true)`) eliminated ESP-IDF 5.x stale-byte latching (`0xC0C0`).
- **Live verified readout:** `addr=0x68 |a|=0.973g gyro=(1.2,0.1,0.0) temp=34.0°C err=0`
- **Display smoothness:** **`28.4 FPS`** post-stress @ `27.0 MHz` SPI (`320×240`, `521` LinkClick cel frames, `276,120 B` free heap, zero heap drift).
- **Audio & stability:** All 14 checks passed with a clean Serial log and zero watchdog triggers.
