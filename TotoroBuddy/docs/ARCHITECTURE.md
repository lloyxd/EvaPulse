# TotoroBuddy Architecture

EvaPulse TotoroBuddy is a dual-core ESP32 desk buddy: three LinkClick Totoro cels (Big, Chu, Chibi) react to an MPU-6050 / MPU-6500 IMU, a 2.0" ST7789V panel, and a MAX98357A loudspeaker. Firmware lives under `TotoroBuddy/` and compiles with `PartitionScheme=huge_app`.

Pin maps: [`board_pins.h`](../board_pins.h). Shared contracts: [`app_types.h`](../app_types.h).

---

## 1. Dual-core FreeRTOS task map

Arduino `loop()` runs on **Core 1**. Three pinned workers run on **Core 0**.

```text
                    ESP32 DevKit V1
        +-----------------------------------+
        | Core 0                            |
        |  totoro_audio   prio 2  4096 B    |  AudioMixer + I2S DMA
        |  totoro_motion  prio 1  6144 B    |  MotionEngine 100 Hz
        |  stripComp0     prio 1  4096 B    |  Async strip compositor
        +-----------------------------------+
        | Core 1                            |
        |  loopTask       Arduino default   |  Physics + InteractionDirector
        |                                   |  SPI 27 MHz strip streamer
        |                                   |  Serial CLI + BOOT button
        +-----------------------------------+
```

| Task | Core | Priority | Stack | Period / trigger | Source |
| --- | --- | --- | --- | --- | --- |
| `totoro_audio` | 0 | **2** | 4096 B | Continuous I2S write of 256-frame stereo blocks | [`audio/audio_mixer.h`](../audio/audio_mixer.h) |
| `totoro_motion` | 0 | **1** | 6144 B | **100 Hz** (`vTaskDelayUntil` 10 ms, always yields ≥ 1 tick) | [`motion/motion_task.h`](../motion/motion_task.h) |
| `stripComp0` | 0 | **1** | 4096 B | Binary semaphore per 16 px strip | [`gfx/strip_compositor.h`](../gfx/strip_compositor.h) |
| Arduino `loopTask` | 1 | 1 (Arduino) | default | Frame loop: CLI, physics, director, SPI | [`TotoroBuddy.ino`](../TotoroBuddy.ino) |

Audio sits at priority 2 so I2S DMA stays fed while motion and the compositor share priority 1. Motion always yields so `IDLE0` can run and the task watchdog stays quiet.

### Core 1 frame loop

Each `loop()` iteration:

1. `SerialConsole::poll()` — Serial CLI
2. BOOT (`GPIO 0`) debounce — short press cycles showcase scenes; hold steps volume
3. Snapshot `MotionState` from the Core 0 motion task (spinlock)
4. `InteractionDirector::tick()` — gestures, scenes, 2D physics, animation
5. Queue SFX into the lock-free mixer (`play()` is Core-1 safe)
6. Ping-pong strip pipeline: Core 0 composites strip *N+1* while Core 1 streams strip *N* at **27 MHz** SPI

### Cross-core data

| Producer | Consumer | Payload | Sync |
| --- | --- | --- | --- |
| MotionEngine (Core 0) | Director (Core 1) | `MotionState` snapshot | `portMUX` |
| Director (Core 1) | AudioMixer (Core 0) | `SfxId` + gain + pitch | lock-free ring (`writeIdx_` / `readIdx_`) |
| Compositor worker (Core 0) | SPI streamer (Core 1) | 320×16 RGB565-BE strip | `stripJobSem_` / `stripReadySem_` |

---

## 2. Dataflow

```mermaid
flowchart LR
  MPU["MPU-6050 / MPU-6500<br/>I2C 0x68 @ 100 kHz"] --> DRV["Mpu6050Driver<br/>±8 g / ±1000 dps"]
  DRV --> FILT["ImuFilter<br/>gravity + linear accel"]
  FILT --> GEST["GestureDetector<br/>tap / shake / tilt / flip / spin"]
  GEST --> DIR["InteractionDirector<br/>scenes + trio choreography"]
  DIR --> PHYS["PhysicsWorld<br/>tilt gravity + collisions"]
  PHYS --> DIR
  DIR --> MIX["AudioMixer<br/>4-voice synth"]
  MIX --> AMP["MAX98357A<br/>I2S BCLK=26 LRC=27 DIN=25"]
  DIR --> COMP["StripCompositor<br/>RLE blit + particles + HUD"]
  COMP --> TFT["ST7789V 320x240<br/>SPI 27 MHz"]
```

Pipeline in words:

1. **MPU-6050** samples at 100 Hz on Core 0.
2. **ImuFilter** separates gravity from linear acceleration and publishes tilt, shake energy, and stillness.
3. **GestureDetector** latches a `MotionGesture` with a sequence number.
4. **InteractionDirector** maps that gesture onto a `TrioScene`, character `AnimSlot`s, particles, weather, and an SFX queue.
5. **AudioMixer** renders the queue to the **MAX98357A**.
6. **StripCompositor** blits RLE cels onto ping-pong strips and the **ST7789V** path streams them.

Serial `gesture <name>` injects the same director path for bench tests.

---

## 3. Packed RLE binary layout (`sprites.rle`)

The exporter [`tools/export_linkclick_sprites.py`](../tools/export_linkclick_sprites.py) writes:

| Artifact | Role |
| --- | --- |
| [`sprites_meta.h`](../sprites_meta.h) | Palettes, `PackedCharDesc` / `PackedAnimDesc` / `PackedFrameDesc` |
| [`src/sprites.rle`](../src/sprites.rle) | Packed blob (keep large binaries out of Git) |
| [`src/sprites_blob.S`](../src/sprites_blob.S) | `.incbin` of `sprites.rle` into `.rodata` |

Current pack: **521 frames**, **604,627 bytes**, **323** palette entries.

Canonical canvases: Big **116×116**, Chu **88×88**, Chibi **68×68**. Each character has its own palette; index `0` is transparent.

### 3.1 Global blob

`sprites.rle` is a concatenation of packed frames. Frame *i* begins at `sprites_frames[i].data_offset`. Palette colors live in `sprites_palette[]` as **big-endian RGB565**.

`PackedFrameDesc` (from [`app_types.h`](../app_types.h)):

```text
offset  size  field
0       4     data_offset     byte offset of this frame in sprites.rle
4       2     row_table_off   relative offset of the row table (0 = starts at data_offset)
6       1     bbox_x          tight opaque left inside the canonical canvas
7       1     bbox_y          tight opaque top
8       1     bbox_w          tight width
9       1     bbox_h          tight height
```

Empty frames use `bbox_w = bbox_h = 0` and share a dummy `data_offset`.

### 3.2 Per-frame layout

```text
blob + data_offset
  +0                 row-offset table: bbox_h little-endian uint16_t
                     each entry is relative to data_offset
  + bbox_h * 2       RLE row payloads, in bbox row order
```

The decoder ([`gfx/rle_sprite.h`](../gfx/rle_sprite.h)) does:

```text
rowTable = blob + data_offset + row_table_off
rowOff   = uint16_le(rowTable + srcRow * 2)
rowPtr   = blob + data_offset + rowOff
```

Row offsets are **16-bit**, so one packed frame must stay under 65,536 bytes. The exporter raises if a frame would exceed that.

### 3.3 Four row opcodes

Each bbox row is a stream of opcodes. Trailing transparent pixels are omitted. Every row ends with `0x00`.

| Opcode | Meaning | Payload |
| --- | --- | --- |
| `0x00` | End of row | none |
| `0x01` … `0x7F` | Skip `op` transparent pixels | none |
| `0x80` … `0xBF` | Solid run of `(op - 0x80) + 1` pixels (1…64) | 1 palette index (`> 0`) |
| `0xC0` … `0xFF` | Literal run of `(op - 0xC0) + 1` pixels (1…64) | that many palette indices (`0` = skip pixel) |

Worked example for a 8-pixel bbox row `[0, 0, 5, 5, 5, 7, 8, 0]`:

```text
02          skip 2 transparent
82 05       solid 3 pixels of color 5
C1 07 08    literal 2 pixels: 7, 8
00          end of row  (trailing skip omitted)
```

### 3.4 Zero-swap RGB565-BE fast path

1. The exporter stores each palette entry as **big-endian RGB565** (`rgb888_to_rgb565_be`).
2. Strip buffers and the ST7789 GRAM path keep that same byte order.
3. `DisplayDriver::pushStrip()` calls `writePixels(..., true, true)` so the 27 MHz SPI burst needs **no per-pixel byte swap**.
4. Opaque unclipped solid runs fill the strip with a tight pointer loop (`*dstPtr++ = color`, or `--` when `facing_left`).
5. Alpha mode `1` (Chibi `invisible_pop`) dithers by skipping odd `(destX + destY)` pixels.

Blending (`blendBE`) temporarily swaps to native RGB565, lerps, then swaps back so the strip stays BE.

---

## 4. Graphics strip pipeline

- Screen: **320×240** landscape (`TFT_INIT_ROT = 1`, invert on).
- Strip height: **16 px** → **15 strips**.
- Ping-pong SRAM: `2 × 320 × 16 × 2 = 20,480` bytes.
- Background: integer LUTs in [`gfx/scene_bg.h`](../gfx/scene_bg.h) (sky gradient, hill ridges, grass sway, 256-entry sine).
- Particles: 40-slot pool in [`gfx/particles.h`](../gfx/particles.h).
- HUD: 5×7 bitmap font drawn into the strip ([`gfx/hud_overlay.h`](../gfx/hud_overlay.h)).

SPI init runs at ≤ 8 MHz for command latching, then pixel streaming jumps to `TFT_SPI_HZ` (27 MHz on the verified DevKit wiring).

---

## 5. Audio path

- Sample rate: **22,050 Hz**, stereo duplicate of a mono mix.
- I2S DMA: **6** descriptors × **256** frames × 2 ch × 2 bytes = **6,144** bytes.
- Mixer: 4 voices, 16-slot play queue, 45 ms duplicate-trigger guard.
- Procedural SFX in [`audio/sound_bank.h`](../audio/sound_bank.h); cubic `softLimit` keeps the 0.5 W speaker inside ±0.95.
- Default volume **42%** (`AUDIO_INIT_VOL`) for USB-powered desk use.

---

## 6. Motion path

- I2C: `SDA=21`, `SCL=22`, **100 kHz**, address `0x68` (alt `0x69`), clean STOP `endTransmission(true)`.
- Accepted `WHO_AM_I`: `0x68`, `0x69`, `0x70`–`0x73`, `0x98` (MPU-6050 and MPU-6500 clones).
- Chip init: full `PWR_MGMT_1=0x80` device reset + `SIGNAL_PATH_RESET=0x07` + `PWR_MGMT_2=0x00` + `ACCEL_CONFIG` readback verify; 100 Hz DLPF (44 Hz BW), ±1000 dps, ±8 g.
- Sampling: **Core 1 inter-frame SPI-quiet window** (`motionEngine.pollQuiet()`), keeping I2C off adjacent `GPIO 23` 27 MHz MOSI bursts (`err=0`, `28.4 FPS` with dirty-strip skipping).
- Complementary filter τ ≈ 40 ms with NaN/Inf sanitization; gestures fire from [`motion/gesture_detector.h`](../motion/gesture_detector.h).

See [`MOTION_SOUND_GUIDE.md`](MOTION_SOUND_GUIDE.md) for the physical playbook and [`HARDWARE_BRINGUP.md`](HARDWARE_BRINGUP.md) for the COM5 bring-up log.

---

## 7. Memory

Huge APP budget: **3,145,728 B** flash / **327,680 B** SRAM.

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\analyze_memory.py"
```

The analyzer parses `sprites_meta.h`, estimates static SRAM (strip buffers, audio DMA, particle pool, task stacks), and prints the Flash / SRAM table.
