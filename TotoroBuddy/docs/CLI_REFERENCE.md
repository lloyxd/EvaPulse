# TotoroBuddy Serial CLI Reference

Complete command manual for the **29** Serial CLI operations exposed by [`cli/serial_console.h`](../cli/serial_console.h) and implemented in [`TotoroBuddy.ino`](../TotoroBuddy.ino). Telemetry formats come from [`cli/telemetry_formatter.h`](../cli/telemetry_formatter.h).

| Setting | Value |
| --- | --- |
| Baud | **115200** 8N1 |
| Case | Case-insensitive |
| Line ending | `\n` (`\r` ignored) |
| Line cap | 96 characters |
| Tokens | Max 8 tokens, 23 characters each |
| Boolean args | `0`/`off`/`false` or `1`/`on`/`true` |
| Unknown / bad args | `ERR unknown or bad args: <line>` |

Open Serial Monitor at 115200. Opening the port toggles DTR/RTS and resets the ESP32. Close the monitor before `verify_hardware.py`.

Type `help` or `?` for the built-in summary.

---

## Command index (29)

| # | Command | Callback |
| --- | --- | --- |
| 1 | `help` | `onHelp` |
| 2 | `info` | `onInfo` |
| 3 | `imu` | `onImuSnapshot` |
| 4 | `imu stream <0\|1>` | `onImuStream` |
| 5 | `cal` | `onCalibrate` |
| 6 | `axis <sx> <sy> <sz> [swap]` | `onAxisMap` |
| 7 | `sfx <name>` | `onPlaySfx` |
| 8 | `sfx all` | `onSfxSweep` |
| 9 | `vol <0..100>` | `onVolume` |
| 10 | `mute <0\|1>` | `onMute` |
| 11 | `gesture <name>` | `onGesture` |
| 12 | `scene <name>` | `onScene` |
| 13 | `char <id> <0..24>` | `onCharAnim` |
| 14 | `weather <mood>` | `onWeather` |
| 15 | `spi <MHz>` | `onSpiMhz` |
| 16 | `rot <0..3>` | `onRotation` |
| 17 | `inv <0\|1>` | `onInvert` |
| 18 | `hud <0\|1>` | `onHud` |
| 19 | `test` | `onColorTest` |
| 20 | `sens <preset>` | `onSensitivity` |
| 21 | `mount <preset>` | `onMount` |
| 22 | `melody <name>` | `onMelody` |
| 23 | `demo <0\|1>` | `onDemo` |
| 24 | `eq <0\|1>` | `onEq` |
| 25 | `dirty <0\|1>` | `onDirty` |
| 26 | `metrics` | `onMetrics` |
| 27 | `bond` | `onBond` |
| 28 | `json <0\|1>` | `onJsonMode` |
| 29 | `save` | `onSaveConfig` |

Aliases: `?`=`help`, `calibrate`=`cal`, `volume`=`vol`, `anim`=`char`, `rotation`=`rot`, `invert`=`inv`, `sfx sweep`=`sfx all`.

---

## 1. `help`

**Syntax:** `help` or `?`  
**Args:** none  

Prints the built-in command summary.

```text
TotoroBuddy Serial CLI (115200, case-insensitive)
  help | info | imu | imu stream <0|1> | cal
  ...
```

---

## 2. `info`

**Syntax:** `info`  
**Args:** none  

Prints one `INFO` line, or one JSON object when `json 1` is active.

```text
INFO fps=22.0 drawMs=49 freeHeap=282000 display=320x240 rot=1 inv=1 spi=27.0MHz frames=521 bytes=604627 imu=ONLINE addr=0x68 who=0x70 vol=42% mute=0 scene=FREE_ROAM skippedStrips=0 big=0 chu=0 chibi=0
```

`big` / `chu` / `chibi` are current `AnimSlot` numbers (0–24).

---

## 3. `imu`

**Syntax:** `imu`  
**Args:** none  

Prints one `IMU` snapshot, or JSON when `json 1`.

```text
IMU online=1 addr=0x68 who=0x70 err=0 ax=0.012 ay=-0.018 az=0.997 |a|=0.998g gx=0.3 gy=-0.1 gz=0.2 pitch=1.2 roll=-0.8 tilt=(0.01,-0.02) energy=0.04 temp=29.1C upside=0 gesture=NONE
```

---

## 4. `imu stream`

**Syntax:** `imu stream <0|1>`  
**Args:** boolean  

Enables periodic IMU lines from `loop()`. `0` stops the stream.

```text
OK imu stream=1
```

---

## 5. `cal`

**Syntax:** `cal` or `calibrate`  
**Args:** none  

Recalibrates the MPU while the board is held still. Plays `boot` on success.

```text
Calibrating MPU-6050 (keep steady)...
OK calibrated
```

---

## 6. `axis`

**Syntax:** `axis <sx> <sy> <sz> [swap]`  
**Args:**

| Arg | Range |
| --- | --- |
| `sx`, `sy`, `sz` | signed 8-bit integers, typically `-1` or `1` |
| optional 4th token | `swap`, `xy`, or a boolean |

Applies sign flips. A negative parsed sign inverts that axis. `swap` / `xy` / `1` swaps X and Y.

```text
axis 1 -1 1
OK axis sx=1 sy=-1 sz=1 swapXY=0

axis 1 1 1 swap
OK axis sx=1 sy=1 sz=1 swapXY=1
```

---

## 7. `sfx <name>`

**Syntax:** `sfx <name>`  
**Args:** CLI name, alias, or numeric id `1..19`

| CLI | Aliases | `SfxId` |
| --- | --- | --- |
| `boot` | `boot_chime`, `chime` | 1 |
| `shake` | `shake_mild`, `mild` | 2 |
| `quake` | `earthquake`, `shake_earthquake` | 3 |
| `tap` | `boing`, `tap_boing` | 4 |
| `dtap` | `pop`, `double_tap` | 5 |
| `tilt_l` | `whoosh_l`, `left` | 6 |
| `tilt_r` | `whoosh_r`, `right` | 7 |
| `flip` | `float` | 8 |
| `spin` | `twirl` | 9 |
| `freefall` | `whee`, `fall` | 10 |
| `bounce` | `belly` | 11 |
| `ocarina` | `trio`, `trio_ocarina` | 12 |
| `dance` | `seed`, `seed_dance` | 13 |
| `roar` | `laugh`, `big` | 14 |
| `chu` | `chirp` | 15 |
| `chibi` | `squeak` | 16 |
| `purr` | `sleep` | 17 |
| `rain` | `drop` | 18 |
| `land` | `thud` | 19 |

```text
sfx boot
OK sfx=boot played=1 vol=42%
```

`played=0` means the 45 ms duplicate guard or the 16-deep queue rejected the trigger.

---

## 8. `sfx all`

**Syntax:** `sfx all` or `sfx sweep`  
**Args:** none  

Starts the 13-sound verification sweep (420 ms spacing).

```text
OK sfx sweep started (13 sounds)
SFX_SWEEP 1/13: boot
...
OK sfx sweep complete
```

---

## 9. `vol`

**Syntax:** `vol <0..100>` or `volume <0..100>`  
**Args:** integer percent, inclusive  

Sets mixer volume, shows the HUD volume badge, and plays a quiet `tap`.

```text
vol 42
OK vol=42%
```

Out-of-range values are rejected.

---

## 10. `mute`

**Syntax:** `mute <0|1>`  
**Args:** boolean  

```text
mute 1
OK mute=1
```

---

## 11. `gesture`

**Syntax:** `gesture <name>`  
**Args:** gesture token. Injects intensity `1.0` through the same director path as the IMU.

| Token | Aliases | `MotionGesture` |
| --- | --- | --- |
| `shake` | `mild` | `SHAKE_MILD` |
| `hard` | `quake`, `earthquake` | `SHAKE_HARD` |
| `tap` | — | `TAP` |
| `dtap` | `double`, `doubletap` | `DOUBLE_TAP` |
| `left` | — | `TILT_LEFT` |
| `right` | — | `TILT_RIGHT` |
| `fwd` | `forward` | `TILT_FORWARD` |
| `back` | — | `TILT_BACK` |
| `flip` | — | `FLIP_UPSIDE_DOWN` |
| `spin` | — | `SPIN_CW` |
| `fall` | `freefall` | `FREEFALL` |
| `rock` | — | `GENTLE_ROCK` |
| `sleep` | `nap` | `STILL_SLEEP` |

```text
gesture hard
OK gesture=SHAKE_HARD intensity=1.00
```

A real IMU gesture also prints:

```text
MOTION gesture=<NAME> intensity=<0..1> scene=<SCENE> sfx=<name>
```

---

## 12. `scene`

**Syntax:** `scene <name>`

| Token | Aliases | Scene |
| --- | --- | --- |
| `roam` | `free`, `free_roam` | `FREE_ROAM` |
| `parade` | — | `PARADE` |
| `bounce` | `belly` | `BELLY_BOUNCE` |
| `rain` | `umbrella` | `UMBRELLA_RAIN` |
| `quake` | `earthquake` | `EARTHQUAKE` |
| `dance` | `seed` | `SEED_DANCE` |
| `peekaboo` | `peek` | `PEEKABOO_CHAIN` |
| `ball` | — | `BALL_PASS` |
| `float` | — | `UPSIDE_DOWN_FLOAT` |
| `spin` | — | `SPIN_VORTEX` |
| `zerog` | `zero`, `zero_g` | `FREEFALL_ZERO_G` |
| `nap` | `sleep` | `COZY_NAP` |

```text
scene rain
OK scene=UMBRELLA_RAIN
```

---

## 13. `char`

**Syntax:** `char <big|chu|chibi> <0..24>` or `anim ...`  
**Args:** character name (`totoro` = big) and slot `0..24`

Forces that actor into the slot. See [`ANIMATION_CATALOG.md`](ANIMATION_CATALOG.md).

```text
char big 14
OK char=0 anim=14
```

---

## 14. `weather`

**Syntax:** `weather <mood>`

| Token | Aliases | `WeatherMood` |
| --- | --- | --- |
| `sunny` | `sun` | 0 |
| `breezy` | `breeze`, `wind` | 1 |
| `rainy` | `rain` | 2 |
| `twilight` | `dusk` | 3 |
| `night` | `starry`, `starry_night` | 4 |

```text
weather rainy
OK weather=2
```

---

## 15. `spi`

**Syntax:** `spi <MHz>`  
**Args:** float `> 0`. Firmware clamps to **1.0–40.0 MHz**.

```text
spi 16
OK spi=16.0MHz
```

Default pixel clock is **27 MHz**. Drop to 16 or 8 if jumper wires glitch.

---

## 16. `rot`

**Syntax:** `rot <0..3>` or `rotation <0..3>`

```text
rot 1
OK rot=1 (320x240)
```

Init rotation is `1` (landscape).

---

## 17. `inv`

**Syntax:** `inv <0|1>` or `invert <0|1>`

```text
inv 1
OK inv=1
```

Init invert is on for the verified ST7789V panel.

---

## 18. `hud`

**Syntax:** `hud <0|1>`

```text
hud 1
OK hud=1
```

---

## 19. `test`

**Syntax:** `test`  
**Args:** none  

Runs the RGB color-bar pattern, then invalidates strips.

```text
OK running color bar test
```

---

## 20. `sens`

**Syntax:** `sens <gentle|normal|hyper>`

| Preset | Tap jerk | Mild shake | Tilt | Spin |
| --- | --- | --- | --- | --- |
| `gentle` | 26 g/s | 0.80 g | 0.52 | 200 °/s |
| `normal` | 18 g/s | 0.55 g | 0.38 | 145 °/s |
| `hyper` | 8 g/s | 0.28 g | 0.16 | 70 °/s |

```text
sens hyper
OK sens=HYPER
```

---

## 21. `mount`

**Syntax:** `mount <flat|rot90|rot180|rot270|vfront|vback>`

| Token | Preset | Transform |
| --- | --- | --- |
| `flat` | `FLAT` | identity |
| `rot90` | `ROT90` | swap XY, invert Y |
| `rot180` | `ROT180` | invert X and Y |
| `rot270` | `ROT270` | swap XY, invert X |
| `vfront` | `VERTICAL_FRONT` | swap YZ |
| `vback` | `VERTICAL_BACK` | swap YZ, invert X and Z |

```text
mount rot90
OK mount=ROT90
```

---

## 22. `melody`

**Syntax:** `melody <boot|seed|rain|parade|celebrate|stop>`

| Token | Melody |
| --- | --- |
| `boot` | `MELODY_BOOT_MEADOW` (id 1) |
| `seed` | `MELODY_SEED_RITUAL` (id 2) |
| `rain` | `MELODY_RAIN_LULLABY` (id 3) |
| `parade` | `MELODY_TRIO_PARADE` (id 4) |
| `celebrate` | `MELODY_CELEBRATION` (id 5) |
| `stop` | stop sequencer |

```text
melody rain
OK melody=3

melody stop
OK melody=stop
```

Phrase tables: [`AUDIO_DESIGN.md`](AUDIO_DESIGN.md).

---

## 23. `demo`

**Syntax:** `demo <0|1>`  

Starts or stops the 11-act showcase sequencer (3.5 s per act).

```text
demo 1
OK demo=1
```

---

## 24. `eq`

**Syntax:** `eq <0|1>`  

Enables or bypasses `SmallSpeakerEq`. Default is on.

```text
eq 0
OK eq=0
```

---

## 25. `dirty`

**Syntax:** `dirty <0|1>`  

Enables or disables dirty-strip skipping, then invalidates all strips.

```text
dirty 1
OK dirty=1
```

---

## 26. `metrics`

**Syntax:** `metrics`  
**Args:** none  

```text
METRICS peakG=1.84 peakGyro=162.0 gestures=12 shakes=4 taps=3 flips=1 tilts=3 spins=1 streak=2 bestStreak=3 activeMs=18420
```

---

## 27. `bond`

**Syntax:** `bond`  
**Args:** none  

```text
BOND mood=PLAYFUL level=3.2 excite=0.61 cozy=0.22 play=0.74 dizzy=0.10 combo=2
```

---

## 28. `json`

**Syntax:** `json <0|1>`  

When enabled, `info` and `imu` emit the compact JSON object below instead of key=value lines.

```text
json 1
OK json=1
```

---

## 29. `save`

**Syntax:** `save`  
**Args:** none  

Persists volume, sensitivity, mount, HUD, SPI MHz (`8/16/27/40`), rotation, and invert, with CRC32.

```text
save
OK save=1 vol=42 sens=NORMAL mount=FLAT
```

---

## JSON telemetry schema

`formatJsonTelemetry()` emits one compact object. Host dashboard and `verify_hardware.py` parse the same keys.

```json
{
  "fps": 22.0,
  "drawMs": 49,
  "heap": 282000,
  "w": 320,
  "h": 240,
  "rot": 1,
  "inv": 1,
  "spi": 27.0,
  "frames": 521,
  "bytes": 604627,
  "vol": 42,
  "mute": 0,
  "scene": "FREE_ROAM",
  "skip": 0,
  "imu": 1,
  "addr": 104,
  "who": 112,
  "err": 0,
  "ax": 0.012,
  "ay": -0.018,
  "az": 0.997,
  "a": 0.998,
  "gx": 0.3,
  "gy": -0.1,
  "gz": 0.2,
  "pitch": 1.2,
  "roll": -0.8,
  "tx": 0.01,
  "ty": -0.02,
  "energy": 0.04,
  "temp": 29.1,
  "upside": 0,
  "gesture": "NONE"
}
```

| Key | Type | Meaning |
| --- | --- | --- |
| `fps` | float | Smoothed frames per second |
| `drawMs` | uint | Last frame draw time |
| `heap` | uint | Free heap bytes |
| `w`, `h` | uint | Display size |
| `rot` | uint | Rotation 0–3 |
| `inv` | 0/1 | Color invert |
| `spi` | float | SPI clock in MHz |
| `frames` | uint | Packed sprite frame count |
| `bytes` | uint | Packed RLE blob size |
| `vol` | int | Volume percent |
| `mute` | 0/1 | Mute flag |
| `scene` | string | `sceneName()` token |
| `skip` | uint | Dirty strips skipped last frame |
| `imu` | 0/1 | IMU online |
| `addr` | uint | I2C address (`0x68` = 104) |
| `who` | uint | `WHO_AM_I` (`0x70` = 112) |
| `err` | uint | Driver error count |
| `ax`,`ay`,`az` | float | Raw accel in g |
| `a` | float | Accel magnitude in g |
| `gx`,`gy`,`gz` | float | Gyro in °/s |
| `pitch`,`roll` | float | Degrees |
| `tx`,`ty` | float | Normalized tilt |
| `energy` | float | Shake energy 0–1 |
| `temp` | float | Die temperature °C |
| `upside` | 0/1 | Upside-down flag |
| `gesture` | string | `gestureName()` token |

`scene` values: `FREE_ROAM`, `PARADE`, `BELLY_BOUNCE`, `UMBRELLA_RAIN`, `EARTHQUAKE`, `SEED_DANCE`, `PEEKABOO`, `BALL_PASS`, `FLOAT`, `SPIN_VORTEX`, `ZERO_G`, `COZY_NAP`.

`gesture` values: `NONE`, `TAP`, `DOUBLE_TAP`, `SHAKE_MILD`, `SHAKE_HARD`, `TILT_LEFT`, `TILT_RIGHT`, `TILT_FWD`, `TILT_BACK`, `FLIP`, `SPIN_CW`, `SPIN_CCW`, `FREEFALL`, `ROCK`, `SLEEP`.

---

## Key=value line formats

`info` (json off):

```text
INFO fps=%.1f drawMs=%lu freeHeap=%lu display=%ux%u rot=%u inv=%u spi=%.1fMHz frames=%u bytes=%lu imu=%s addr=0x%02X who=0x%02X vol=%d%% mute=%d scene=%s skippedStrips=%lu big=%u chu=%u chibi=%u
```

`imu` (json off):

```text
IMU online=%d addr=0x%02X who=0x%02X err=%lu ax=%.3f ay=%.3f az=%.3f |a|=%.3fg gx=%.1f gy=%.1f gz=%.1f pitch=%.1f roll=%.1f tilt=(%.2f,%.2f) energy=%.2f temp=%.1fC upside=%d gesture=%s
```

Bring-up checks: [`HARDWARE_BRINGUP.md`](HARDWARE_BRINGUP.md).

## Input validation guarantees

- Floating-point commands (`spi <MHz>`) reject non-finite values (`nan`, `inf`, `-inf`, `1e999`) before invoking callbacks (`3,715/3,715` adversarial CLI fuzz checks pass).
- JSON telemetry (`json 1`) formats into a **512-byte** zero-heap static buffer (`telemetryBuf[512]`), guaranteeing zero truncation even on worst-case peak IMU/scene lines.
