# TotoroBuddy concurrency, watchdog, memory & safety audit

Wave 6 Drone 1 — Principal Embedded Reviewer.  
Scope: `TotoroBuddy.ino`, `board_pins.h`, `app_types.h`, `display_driver.h`, and every header under `motion/`, `audio/`, `gfx/`, `sim/`, `cli/`.  
Method: static review of dual-core ownership, FreeRTOS tasking, I2C/SPI transactions, numeric bounds, and the MAX98357A path. No firmware sources were modified.

Target: ESP32 DevKit V1, Arduino `loopTask` on Core 1, three Core 0 workers.

| Task | Core | Prio | Stack | Sync |
| --- | --- | --- | --- | --- |
| `totoro_audio` | 0 | 2 | 4096 B | I2S DMA write |
| `totoro_motion` | 0 | 1 | 6144 B | `portMUX` snapshot |
| `stripComp0` | 0 | 1 | 4096 B | binary job/ready semaphores |
| Arduino `loopTask` | 1 | 1 | default | SPI strip stream |

---

## What already holds

- **Motion snapshot.** `MotionEngine::getSnapshot` / `getLastRaw` / `getMetrics` copy under `portMUX` (`motion/motion_task.h` 106–110, 135–139, 180–184). Core 1 never reads `snapshot_` unlocked.
- **Audio SFX ring.** Single producer (Core 1 `play`) / single consumer (Core 0 `drainPlayQueue`) with acquire/release index publishes (`audio/audio_mixer.h` 126–145, 286–294). Melody opcode uses release/exchange (`148–163`, `297–310`).
- **Strip ping-pong handshake.** Core 1 publishes job fields, `Give`s `stripJobSem_`, waits on `stripReadySem_`; worker does the inverse (`gfx/strip_compositor.h` 300–310, 353–372). Ping-pong slots `s & 1` do not overlap: strip `s` finishes SPI before strip `s+2` reuses the same buffer.
- **Dirty hash on Core 1.** `pushStripIfDirty` hashes after the ready wait, so `DirtyStripTracker` never races the compositor (`strip_compositor.h` 307–309, 341–350). `invalidateAll` + `forceAll_` covers boot, `test`, `rot`, `inv`, `spi`, `hud`, `weather`, `dirty`.
- **SPI ownership.** Only Core 1 touches `DisplayDriver`. The async worker composites SRAM only. `runColorBarTest` runs from CLI poll at the top of `loop()`, before `presentFrame`, so it does not nest inside `startWrite`/`endWrite`.
- **Motion yield.** 100 Hz `vTaskDelayUntil` plus a forced extra tick (`motion/motion_task.h` 275–288) keeps `IDLE0` schedulable. I2C timeout is 15 ms (`motion/mpu6050_driver.h` 47).
- **Audio clip / DC path.** Per-voice clamp ±1.2, music-box ±1.0, EQ NaN guard and ±2 clamp, 175 Hz high-pass, cubic `softLimit` to ±0.95, 12 ms volume ramp (`sound_bank.h` 425–426, `speaker_eq.h` 58–79, `synth_osc.h` 84–90, `audio_mixer.h` 207–237).
- **snprintf truncation.** `clampSnprintf` always NUL-terminates (`cli/telemetry_formatter.h` 63–70). HUD FPS uses `snprintf(buf, sizeof(buf), …)` with `buf[8]` (`gfx/hud_overlay.h` 354–358).

---

## P0 — critical bug / race

### P0-1. `cal` runs MPU I2C on Core 1 while the motion task owns the bus

**Files:** `TotoroBuddy.ino` 198–202, 439–441; `motion/motion_task.h` 112–121, 232–237; `motion/mpu6050_driver.h` 152–187, 83–101, 399–411.

`cbCalibrate` → `MotionEngine::recalibrate()` → `Mpu6050Driver::calibrate(120)` executes on Core 1 (`loopTask`). After `startTask()`, Core 0 `totoro_motion` is already calling `driver_.readSample()` every 10 ms. Arduino `Wire` is not thread-safe.

`calibrate` also:

- zeros then rewrites `biasAx_…biasGz_` with no lock (158–165, 204–219);
- blocks ~600 ms (`delay(5)` × 120) on Core 1;
- can overlap `softRecover()` (`Wire.begin` + `configureChip`) on Core 0.

**Failure mode:** torn I2C transactions, stuck SDA/SCL, bogus WHO_AM_I / sample bursts, or a Core 0 hang that starves `IDLE0` and trips the task watchdog. Boot calibration is safe only because it runs *before* `startTask()` (`TotoroBuddy.ino` 603–610).

**Fix:** never touch `Wire` from Core 1 after the motion task starts. Post a “recalibrate” flag under the existing mux; run `calibrate()` inside `stepOnce()` on Core 0. Hold the mux only around bias/filter reset, not around `delay()`.

---

## P1 — recommended hardening

### P1-1. Core 1 reads live MPU / mixer fields without synchronization

| Reader (Core 1) | Writer (Core 0) | Location |
| --- | --- | --- |
| `motionEngine.driver().i2cAddress/whoAmI/errorCount/isOnline` | `readSample`, `softRecover` | `TotoroBuddy.ino` 126–128, 145–148; `mpu6050_driver.h` 95–101, 260–263, 407–410 |
| `motionEngine.sensitivity()` | `setSensitivity` under mux, detector update under mux | `TotoroBuddy.ino` 370, 383; `motion_task.h` 160–167 |
| `audioMixer.peakLevel()` | `peak_ = peak` in `renderBlock` | `TotoroBuddy.ino` 564; `audio_mixer.h` 242, 259 |
| `audioMixer.isPlaying()` → `voices_[i].active`, `musicBox_.isPlaying()` | `renderBlock` / `startOnFreeVoice` | `audio_mixer.h` 196–198, 247–252; `music_box.h` 65 |
| `setVolumePercent` / `setMuted` write `volTarget_`, `volPct_`, `muted_` | `renderBlock` reads `volTarget_` | `audio_mixer.h` 180–193, 222–227 |

ESP32 32-bit aligned loads are often atomic in practice, but these are C++ data races. `isPlaying()` can observe a torn `VoiceState`. HUD audio activity is therefore not a coherent snapshot.

**Fix:** publish `peak_`, active-voice count, and IMU identity/error counters as atomics (or copy them into the mux-protected snapshot). Make `volTarget_` / `muted_` atomic, or apply volume only on the audio task via a command slot like melody.

### P1-2. Axis-map writes race `readSample`

`setAxisMap` / `setMountPreset` / CLI `axis` mutate `mapSrc_[]` / `mapSign_[]` on Core 1 (`motion_task.h` 149–176, 192–211; `mpu6050_driver.h` 235–257, 329–333). Core 0 `applyAxisMap` reads those arrays during `readSample` with no mux. A torn map swaps axes for one sample and can fire a false tilt/flip.

**Fix:** update the map only on the motion task, or take the existing mux around both `setAxisMap` and `applyAxisMap`.

### P1-3. Motion critical section covers filter + gesture + metrics

`stepOnce` holds `portENTER_CRITICAL` across `filter_.update`, `detector_.update`, snapshot publish, and `metrics_.update` (`motion_task.h` 252–266). On ESP32 SMP that disables Core 0 IRQs and spins Core 1 in `getSnapshot`. Audio also lives on Core 0; a long IRQ-off window risks I2S ISR latency.

**Fix:** run filter/detector unlocked on Core 0; take the mux only to publish `snapshot_`, `lastRaw_`, and metrics.

### P1-4. I2C recovery does not clock a stuck slave off the bus

`softRecover` only re-`Wire.begin`s and reconfigures (`mpu6050_driver.h` 399–411). If SDA is held low, `Wire.begin` does not emit the 9 SCL pulses + STOP that the I2C spec requires. Bring-up already saw breadboard NACKs (`docs/HARDWARE_BRINGUP.md` 50–61).

**Fix:** bit-bang 9 SCL clocks with SDA released, then STOP, then `Wire.begin`. Keep recovery on Core 0 only (see P0-1).

### P1-5. JSON telemetry can overflow `telemetryBuf[384]`

`TotoroBuddy.ino` 91, 169–175, 180–186 formats JSON into 384 bytes. Host tests use `char buf[512]` (`tests/test_choreography.cpp` 322). Measured `formatJsonTelemetry` lengths:

| Case | Length | Fits 384? |
| --- | --- | --- |
| Idle typical (`FREE_ROAM`, `gesture=NONE`, `err=0`) | 363 | yes |
| Busy (`UMBRELLA_RAIN`, `DOUBLE_TAP`, signed IMU, `err=1234`) | **385** | **no** |
| Hot (`drawMs=471`, large gyro/accel, `err=99999`) | **396** | **no** |
| Pathological uint32 maxima | 421 | no |

`clampSnprintf` prevents a smash, but `json 1` then prints a truncated object (often missing the closing `}`). INFO (≤222) and IMU (≤220) fit.

**Fix:** raise `telemetryBuf` to 512, matching the unit-test buffer, or shrink the JSON schema.

### P1-6. `spi nan` bypasses the MHz clamp

`parseFloat` accepts `nan` (`cli/serial_console.h` 104–110). `cbSpiMhz` does `if (mhz < 1.0f) mhz = 1.0f; if (mhz > 40.0f) mhz = 40.0f;` (`TotoroBuddy.ino` 256–259). Both compares are false for NaN, so `setSpiHz((uint32_t)(NaN * 1e6))` is undefined and can program a garbage SPI clock.

**Fix:** reject non-finite `mhz` in the parser or callback (`mhz != mhz` or `!isfinite`).

### P1-7. RLE decoder walks the blob with no end pointer

`blitRleSpriteToStrip` / `blitRleRowToStrip` (`gfx/rle_sprite.h` 107–188, 225–243):

- `blob + frame.data_offset` is unchecked against `SPRITES_TOTAL_BYTES`;
- `readU16LE(rowTable + srcRow * 2)` is unchecked;
- `*row++` in skip/solid/literal paths is unchecked.

Host tests prove the generated pack is in-bounds (`tests/test_rle_codec.cpp` 266–279), but a truncated flash image or bad `PackedFrameDesc` reads off the end of `.rodata`. Literal/solid runs also `continue` without a remaining-byte check.

**Fix:** pass `blobBytes` (or `sprites_rle_blob_end`) into the blitter; abort the row if `row` would pass the end; reject `data_offset` / `rowOff` outside the blob.

### P1-8. Audio task stack is tight; no high-water check

`totoro_audio` stack is 4096 B (`audio_mixer.h` 122). `taskLoop` places `int16_t block[512]` (1024 B) on stack (`413`); `recordBlockStats` places `float mono[256]` (1024 B) (`319`). That is already ~2 KB before `renderVoiceSample`, EQ, and FreeRTOS frame. A stack overflow here is a silent Core 0 crash.

Compositor 4096 B (`strip_compositor.h` 258–259) and motion 6144 B are plausible but unmeasured. Firmware never calls `uxTaskGetStackHighWaterMark`.

**Fix:** move `block` and `mono` to static/DRAM BSS (audio is single-threaded on that buffer), bump audio stack to 6144–8192, and log high-water marks once after boot.

### P1-9. Audio task yields only on silence or I2S failure

`taskLoop` (`audio_mixer.h` 411–430) calls `vTaskDelay(1)` when `writeStereoBlock` fails, or after 16 silent blocks. During playback it relies entirely on `i2s_channel_write` blocking (`i2s_audio_out.h` 91–100). Priority 2 on Core 0 will starve `totoro_motion`, `stripComp0`, and `IDLE0` if writes return immediately (DMA not yet full, or a driver change). Bring-up already hit a Core 0 TWDT with a tight poller (`HARDWARE_BRINGUP.md` 52–59).

**Fix:** after each block, `taskYIELD()` or a 1-tick delay when the write did not block; keep I2S timeout ≤ one DMA period × a small margin.

### P1-10. `presentFrame` waits forever on the compositor

`xSemaphoreTake(stripReadySem_, portMAX_DELAY)` (`strip_compositor.h` 302). If `stripComp0` dies or a job `Give` is lost, Core 1 hangs in `loop()`. `IDLE1` still runs, but the UI, CLI, and BOOT button freeze with no recovery.

**Fix:** take with a timeout (e.g. 50–100 ms); on timeout, `invalidateAllStrips`, fall back to the synchronous path, and log.

### P1-11. USB 5 V brownout at high volume / stacked voices

Hardware: MAX98357A on `VIN`, 0.5 W speaker, `AMP_SD_PIN = -1` so the amp never hardware-mutes (`board_pins.h` 68, `i2s_audio_out.h` 40–43). Default 42% is the documented USB-safe point (`board_pins.h` 92; `HARDWARE_BRINGUP.md` 124–137). Firmware still allows:

- CLI `vol 100` (`serial_console.h` 471–476);
- BOOT steps including **82%** (`TotoroBuddy.ino` 100, 466–472);
- four SFX voices (each ±1.2) plus music box, then EQ presence boost.

`softLimit` stops digital clip; it does not cap analog current. Earthquake + roar + melody at ≥82% on USB is a brownout (`rst:0x1`) risk. `mute 1` only ramps PCM to zero; the Class-D amp stays enabled.

**Fix:** cap USB volume at 42–62% unless a “powered” flag is set; default `AMP_SD_PIN` to 32 when the SD line is wired; add a short attack mute on boot until I2S is primed.

### P1-12. `play()` stores unsanitized SFX gain

`playMelody` rejects NaN/non-positive gain and clamps to `[0, 1]` (`audio_mixer.h` 148–152). `play()` writes `gain` straight into the ring (`140`) with no NaN/Inf/negative check. Current callers pass 0.85–1.0, but a future caller can inject NaN; the voice NaN guard then zeros the sample (`sound_bank.h` 425) and the SFX disappears.

**Fix:** same sanitizer as melody: non-finite → 1.0, clamp `[0, 1]`.

### P1-13. `Serial.printf` from the motion task vs Core 1 Serial

`softRecover` and `calibrate` print from Core 0 (`mpu6050_driver.h` 196–197, 222–227, 400–402) while Core 1 prints CLI/telemetry. On ESP32 Arduino this is a known interleaving / lock hazard.

**Fix:** set an atomic error flag; let Core 1 print recovery messages.

### P1-14. Async compositor job uses a binary semaphore without a generation count

The job/ready pair is correct for the current 1:1 loop. A spurious `Give`, a timeout path (P1-10), or a future second producer would collapse two jobs into one binary token (`strip_compositor.h` 244–245, 360, 365–371). Pipeline pointers (`pipelineActors_`) alias a **stack** array in `loop()` (`TotoroBuddy.ino` 668–672). That is safe only while the handshake stays strictly paired: after the last `Take`, the worker is idle before `presentFrame` returns.

**Fix:** use a counting semaphore or a strip index published with release semantics; keep actor/state buffers in static storage for the duration of `presentFrame`.

---

## P2 — minor polish

| ID | Issue | Location |
| --- | --- | --- |
| P2-1 | FNV-1a 32-bit dirty hash can theoretically skip a changed strip (stuck tile until `invalidateAll`). | `gfx/dirty_strip_tracker.h` 92–107 |
| P2-2 | `seqNoteHz` divides by `noteDur` with no zero guard. Current callers use non-zero durations. | `audio/sound_bank.h` 93–94 |
| P2-3 | `softLimit(NaN)` stays NaN; PCM cast is undefined. Upstream voices/EQ already scrub NaN. | `audio/synth_osc.h` 84–90; `audio_mixer.h` 230–236 |
| P2-4 | `gfxRoundToI16(NaN)` is undefined; physics is finite today. | `gfx/rle_sprite.h` 66–68 |
| P2-5 | `GestureDetector::reset` does not clear `lastFreefallSampleMs_` / `lastSpinSampleMs_`. | `motion/gesture_detector.h` 33–88, 548, 556 |
| P2-6 | Serial line overflow drops the tail, then dispatches the truncated token. | `cli/serial_console.h` 652–658 |
| P2-7 | `startTask` ignores `xTaskCreatePinnedToCore` failure. | `audio/audio_mixer.h` 122 |
| P2-8 | `recordBlockStats` runs every 11.6 ms on the audio core (diagnostics, not needed for playback). | `audio/audio_mixer.h` 244, 318–376 |
| P2-9 | `Wire.begin` in recovery without `Wire.end`; 15 ms I2C timeout can exceed the 10 ms sample period. | `mpu6050_driver.h` 47, 404–406 |
| P2-10 | `imuOnline()` reads `driver_.isOnline()` without the mux (bool; lower risk than P1-1). | `motion/motion_task.h` 146 |
| P2-11 | `cbAxisMap` discards axis *indices* and keeps only signs (`sx < 0`, …). Functional bug, not a crash. | `TotoroBuddy.ino` 205–207 |
| P2-12 | Color-bar `delay(600)` freezes animation; acceptable for a bench command. | `display_driver.h` 88–97 |
| P2-13 | `Adafruit` `startWrite` nesting is assumed safe across skipped dirty strips; not re-validated here. | `display_driver.h` 100–118; `strip_compositor.h` 341–350 |
| P2-14 | `loop()` FPS uses unclamped `rawDtSec`; a sub-millisecond frame inflates `smoothedFps`. | `TotoroBuddy.ino` 634–638, 698–699 |
| P2-15 | Palette length is trusted from `PackedCharDesc`; generated tables currently end at `SPRITES_PALETTE_TOTAL` (323). | `gfx/strip_compositor.h` 48–51; `sprites_meta.h` 16, 48–52 |

---

## Numeric / bounds notes (non-P0)

- Divisors that can be zero are guarded: IMU `total` / `mag` (`imu_filter.h` 60–61, 89–90, 192–194), squash (`rle_sprite.h` 203–204, 228), ball collision (`ground_props.h` 189–196), `AUDIO_MAX_VOL` (`hud_overlay.h` 414), `cycleSec_` (`day_cycle.h` 63–64), audio `sampleHz` (`synth_osc.h` 38, 169).
- `GROUND_Y` (218) divides sky LUT (`scene_bg.h` 336) and is a compile-time constant.
- Integer shadow math uses `int32_t` products; radii come from `body_half_w` (≥8 after clamp) (`strip_compositor.h` 176–180; `rle_sprite.h` 277–278).
- `stillMs_` accumulation uses `uint32_t` (`imu_filter.h` 156); wrap is ~49 days, acceptable.

---

## Wave 7 closure status

All P0 and P1 items listed above have been closed and verified against `run_all_tests.py` (`6,090+` checks, 0 failures) and live ESP32 `COM5` hardware:

- **P0-1 / P1-2 / P1-3 / P1-13 [CLOSED]:** MPU-6050 polling moved to Core 1 SPI-quiet inter-frame window (`motionEngine.pollQuiet()`), making Core 1 sole `Wire` owner, eliminating SPI→I2C breadboard crosstalk, and adding deferred `recalPending_` / axis map staging for task mode.
- **P1-1 / P1-8 / P1-9 / P1-11 / P1-12 [CLOSED]:** `AudioMixer` upgraded with cross-core atomics, 6,144-byte task stack with member PCM buffers, guaranteed `IDLE0` yields, `0.85×` USB headroom scaling, and NaN/Inf gain/pitch sanitization.
- **P1-4 [CLOSED]:** `Mpu6050Driver::softRecover()` performs 9-SCL stuck-bus recovery, `configureChip()` executes `PWR_MGMT_1=0x80` device reset + `SIGNAL_PATH_RESET=0x07` + `PWR_MGMT_2=0x00` + `ACCEL_CONFIG` readback, and `readRegs()` uses clean STOP (`endTransmission(true)`).
- **P1-5 [CLOSED]:** `telemetryBuf` enlarged to `512` bytes.
- **P1-6 [CLOSED]:** `serial_console.h::parseFloat` and `cbSpiMhz` reject non-finite NaN/Inf floats (`3,715/3,715` CLI fuzz pass).
- **P1-7 / P1-10 / P1-14 [CLOSED]:** `blitRleSpriteToStrip` enforces `SPRITES_TOTAL_BYTES` bounds, `StripCompositor` copies `pipelineActors_` by value, and `stripReadySem_` uses a bounded 40 ms timeout with synchronous fallback.
- **P2-2 / P2-3 / P2-4 / P2-5 / P2-6 / P2-7 / P2-10 / P2-11 / P2-14 / P2-15 [CLOSED]:** Guarded `seqNoteHz` zero duration, `softLimit(NaN)`, `gfxRoundToI16(NaN)`, RLE `palette_len` bounds, `GestureDetector::reset()` timestamps, atomic `imuOnline()`, `SerialConsole` `LineCollector` overflow line drop, `AudioMixer::startTask()` bool return + `stackHighWaterBytes()`, full signed `cbAxisMap` indices, and sub-5 ms FPS spike clamp — all covered by dedicated P2 regression suites (`test_p2_*.cpp`).
