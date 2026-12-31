# TotoroBuddy Board Porting Guide

Pin-by-pin map for the three targets selected by [`board_pins.h`](../board_pins.h):

| Target | Macro | Typical module |
| --- | --- | --- |
| ESP32 | default `#else` branch | **ESP32 DevKit V1** (verified) |
| ESP32-S3 | `CONFIG_IDF_TARGET_ESP32S3` | **ESP32-S3-DevKitC-1 `N16R8`** |
| ESP32-C3 | `CONFIG_IDF_TARGET_ESP32C3` | **ESP32-C3 SuperMini** |

Shared peripherals on every target:

- 2.0" ST7789V SPI TFT, native 240×320, firmware landscape **320×240**
- MAX98357A I2S Class-D amp + speaker
- MPU-6050 / MPU-6500 I2C IMU
- BOOT button for scene cycle / volume

Keep **display SPI** and **IMU I2C** on separate buses. Both modules print `SDA`/`SCL` on the silkscreen; they are different wires.

---

## 1. Shared firmware constants

| Macro | Value | Role |
| --- | --- | --- |
| `TFT_PANEL_W` / `TFT_PANEL_H` | 240 / 320 | Native panel |
| `SCREEN_W` / `SCREEN_H` | 320 / 240 | Landscape framebuffer |
| `TFT_INIT_ROT` | 1 | Landscape |
| `TFT_INIT_INV` | true | Color invert on |
| `TFT_SPI_HZ` | 27,000,000 | Pixel clock after 8 MHz init |
| `MPU_I2C_HZ` | 100,000 | Breadboard-safe I2C |
| `MPU_ADDR_PRIMARY` / `ALT` | `0x68` / `0x69` | AD0 low / high |
| `AUDIO_SAMPLE_HZ` | 22,050 | I2S rate |
| `AUDIO_INIT_VOL` | 42 | USB-safe default |
| `AUDIO_MAX_VOL` | 100 | CLI `vol` ceiling |

A pin value of **`-1`** means the firmware leaves that GPIO unused.

---

## 2. ESP32 DevKit V1 — verified wiring

Arduino board: **ESP32 Dev Module**.  
FQBN: `esp32:esp32:esp32:PartitionScheme=huge_app`

### SPI — ST7789V (VSPI)

| TFT pin | GPIO | ESP32 function |
| --- | --- | --- |
| `SCLK` / `SCL` | **18** | VSPI clock |
| `MOSI` / `SDA` | **23** | VSPI MOSI |
| `CS` | **5** | Chip select |
| `DC` | **2** | Data / command |
| `RST` | **4** | Hardware reset |
| `VCC` | VIN (5 V) | Module LDO + level shifters |
| `GND` | GND | Common ground |

Backlight is hard-wired on the 7-pin `M200T-RGB-7-V1.0` header.

### I2S — MAX98357A

| Amp pin | GPIO | Notes |
| --- | --- | --- |
| `BCLK` | **26** | Bit clock |
| `LRC` | **27** | Word select |
| `DIN` | **25** | Serial data |
| `SD` | floating, or **32** | See [optional wiring](#6-optional-amp_sd_pin--mpu_int_pin) |
| `VIN` | VIN (5 V) | Amp rail 2.5–5.5 V |
| `GND` | GND | Common ground |
| `GAIN` | floating (9 dB) | Tie to VIN for 6 dB if the 0.5 W speaker distorts |
| `+` / `-` | speaker | Keep volume near 42% on USB |

Default `AMP_SD_PIN = -1`. Floating SD leaves the amp enabled.

### I2C — MPU-6050 / MPU-6500

| MPU pin | GPIO | Notes |
| --- | --- | --- |
| `SDA` | **21** | Default ESP32 I2C data |
| `SCL` | **22** | Default ESP32 I2C clock |
| `INT` | **33** (optional) | Firmware polls at 100 Hz; IRQ is unused |
| `VCC` | 3V3 first | Move to VIN only if scan misses `0x68` |
| `GND` | GND | Common ground |
| `AD0` | GND / floating | Address `0x68` |

### BOOT

| Signal | GPIO |
| --- | --- |
| BOOT | **0** |

Short press cycles showcase scenes. Hold ≥ 700 ms steps volume `{25, 42, 62, 82, 15}`.

### Partition — DevKit V1

Typical DevKit V1 flash is **4 MB**.

| Scheme | App | Why |
| --- | --- | --- |
| **`huge_app`** (required) | 3 MB APP / 1 MB SPIFFS | Holds firmware + ~605 KB RLE blob |
| Default 1.2 MB APP | too small | Sprite blob does not fit with the sketch |

```powershell
arduino-cli compile --upload -p COM5 `
  --fqbn esp32:esp32:esp32:PartitionScheme=huge_app `
  "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy"
```

---

## 3. ESP32-S3-DevKitC-1 (`N16R8`)

Arduino board: **ESP32S3 Dev Module**.  
FQBN example: `esp32:esp32:esp32s3:PartitionScheme=huge_app`

`N16R8` means **16 MB flash** and **8 MB octal PSRAM**. Octal flash/PSRAM occupies **GPIO 26–37**. The TotoroBuddy map stays off those pins, off USB **GPIO 19/20**, and off strapping pins where practical.

### SPI — ST7789V (FSPI)

| TFT pin | GPIO | Notes |
| --- | --- | --- |
| `SCLK` | **12** | FSPI clock |
| `MOSI` | **11** | FSPI MOSI |
| `CS` | **10** | Chip select |
| `DC` | **9** | Data / command |
| `RST` | **8** | Hardware reset |

### I2S — MAX98357A

| Amp pin | GPIO |
| --- | --- |
| `BCLK` | **15** |
| `LRC` | **16** |
| `DIN` | **17** |
| `SD` | **18** (`AMP_SD_PIN`) |

S3 firmware drives SD by default. Wire MAX98357A `SD` to GPIO 18. Leave SD floating only if you also set `AMP_SD_PIN` to `-1`.

### I2C — MPU

| MPU pin | GPIO |
| --- | --- |
| `SDA` | **21** |
| `SCL` | **47** |
| `INT` | **14** (`MPU_INT_PIN`) |

GPIO 47 is a valid S3 GPIO. GPIO 22 is **not** used (classic ESP32 I2C clock).

### BOOT

| Signal | GPIO |
| --- | --- |
| BOOT | **0** |

### Power notes for S3

Many S3 TFT breakouts want **3V3 logic** and a separate backlight pin. Recheck the module datasheet before tying TFT `VCC` to 5 V. MAX98357A `VIN` still wants 5 V. MPU `VCC` stays 3V3.

### Partition — S3 N16R8

| Scheme | Flash use | Recommendation |
| --- | --- | --- |
| **`huge_app`** | 3 MB APP | Same layout as DevKit; simplest port |
| `default_16MB` | larger dual-OTA apps | Optional later; blob still fits |

The RLE blob is ~605 KB, so the 3 MB Huge APP slot remains the safe default.

Avoid GPIO **26–37** (octal PSRAM), **19/20** (USB), **0** except BOOT, and **45/46** strapping pins.

---

## 4. ESP32-C3 SuperMini

Arduino board: **ESP32C3 Dev Module**.  
FQBN example: `esp32:esp32:esp32c3:PartitionScheme=huge_app`

SuperMini breakouts expose a small GPIO set. The map uses GPIO 0–10.

### SPI — ST7789V

| TFT pin | GPIO |
| --- | --- |
| `SCLK` | **4** |
| `MOSI` | **6** |
| `CS` | **7** |
| `DC` | **5** |
| `RST` | **10** |

### I2S — MAX98357A

| Amp pin | GPIO | Notes |
| --- | --- | --- |
| `BCLK` | **2** | |
| `LRC` | **3** | |
| `DIN` | **8** | GPIO 8 is a C3 strapping pin; keep the amp DIN from holding it low at reset |
| `SD` | unused | `AMP_SD_PIN = -1` |

Leave MAX98357A `SD` floating (amp enabled).

### I2C — MPU

| MPU pin | GPIO | Notes |
| --- | --- | --- |
| `SDA` | **0** | |
| `SCL` | **1** | |
| `INT` | unused | `MPU_INT_PIN = -1` |

### BOOT

| Signal | GPIO |
| --- | --- |
| BOOT | **9** |

C3 BOOT is GPIO 9. GPIO 0 is I2C SDA on this map.

### Partition — C3 SuperMini

Most SuperMini boards ship **4 MB** flash. Use **`huge_app`** (3 MB APP). Default 1.2 MB partitions cannot hold the RLE blob.

C3 is single-core. The audio, motion, and compositor tasks that pin to Core 0 on ESP32 / S3 share the one C3 core; keep I2C at 100 kHz and SPI at 27 MHz unless the wiring is short and clean.

---

## 5. Cross-board pin table

| Signal | DevKit V1 | S3-DevKitC-1 N16R8 | C3 SuperMini |
| --- | --- | --- | --- |
| TFT SCLK | 18 | 12 | 4 |
| TFT MOSI | 23 | 11 | 6 |
| TFT CS | 5 | 10 | 7 |
| TFT DC | 2 | 9 | 5 |
| TFT RST | 4 | 8 | 10 |
| I2S BCLK | 26 | 15 | 2 |
| I2S LRC | 27 | 16 | 3 |
| I2S DIN | 25 | 17 | 8 |
| AMP SD | −1 (opt. 32) | 18 | −1 |
| MPU SDA | 21 | 21 | 0 |
| MPU SCL | 22 | 47 | 1 |
| MPU INT | 33 (optional) | 14 | −1 |
| BOOT | 0 | 0 | 9 |

### Peripheral assignment summary

| Bus | DevKit V1 | S3 N16R8 | C3 SuperMini |
| --- | --- | --- | --- |
| SPI | VSPI 18/23/5/2/4 | FSPI 12/11/10/9/8 | GPIO 4/6/7/5/10 |
| I2S | I2S0 26/27/25 | I2S0 15/16/17 | I2S0 2/3/8 |
| I2C | 21/22 @ 100 kHz | 21/47 @ 100 kHz | 0/1 @ 100 kHz |

---

## 6. Optional `AMP_SD_PIN` / `MPU_INT_PIN`

### `AMP_SD_PIN`

| Target | Default | Optional wire |
| --- | --- | --- |
| DevKit V1 | `-1` | GPIO **32** → MAX98357A `SD` |
| S3 N16R8 | **18** | Already assigned; wire SD to GPIO 18 |
| C3 SuperMini | `-1` | Leave SD floating |

Behavior when the pin is `>= 0`:

1. `I2sAudioOut::begin()` sets SD **HIGH** (amp on).
2. `I2sAudioOut::end()` sets SD **LOW** (hardware shutdown).

When the pin is `-1`, firmware never touches SD. A floating MAX98357A SD pin enables the amp.

Use hardware SD if USB brownouts persist after lowering `vol`, or if `mute 1` must cut the analog stage.

### `MPU_INT_PIN`

| Target | Default | Role today |
| --- | --- | --- |
| DevKit V1 | **33** | Optional; motion task polls |
| S3 N16R8 | **14** | Optional; motion task polls |
| C3 SuperMini | `-1` | No IRQ pin |

The 100 Hz motion task reads the IMU over I2C. Wiring INT is harmless and reserved for a future edge-triggered path. Leave INT unconnected if the GPIO is needed elsewhere; set the macro to `-1` if you reassign it.

---

## 7. Porting checklist

1. Select the Arduino board that matches the silicon so `CONFIG_IDF_TARGET_*` picks the right `#if` branch in `board_pins.h`.
2. Compile with **`PartitionScheme=huge_app`**.
3. Wire SPI, I2S, and I2C from the table for that board. Do not share TFT `SDA`/`SCL` with MPU `SDA`/`SCL`.
4. Power MAX98357A from **5 V**. Add 100–470 µF across amp VIN–GND on USB.
5. Power MPU from **3V3** first. Confirm `imu` reports `addr=0x68`.
6. Recheck TFT `VCC` (5 V on the verified DevKit panel; often 3V3 on S3/C3 modules).
7. Flash, open Serial **115200**, run `info`, `imu`, `sfx boot`, and `test`.
8. If axes are mirrored after a new mount: `mount <preset>` or `axis`, then `cal`.

Bring-up narrative for the verified DevKit: [`HARDWARE_BRINGUP.md`](HARDWARE_BRINGUP.md). Audio limits: [`AUDIO_DESIGN.md`](AUDIO_DESIGN.md).
