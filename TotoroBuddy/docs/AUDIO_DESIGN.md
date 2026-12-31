# TotoroBuddy Audio Design

Acoustic specification for the MAX98357A I2S path. Sources: [`board_pins.h`](../board_pins.h), [`audio/i2s_audio_out.h`](../audio/i2s_audio_out.h), [`audio/audio_mixer.h`](../audio/audio_mixer.h), [`audio/sound_bank.h`](../audio/sound_bank.h), [`audio/music_box.h`](../audio/music_box.h), [`audio/speaker_eq.h`](../audio/speaker_eq.h), [`audio/synth_osc.h`](../audio/synth_osc.h), and [`audio/voice_profiles.h`](../audio/voice_profiles.h).

All synthesis is procedural. The firmware stores no PCM sample banks.

---

## 1. MAX98357A I2S pipeline (22,050 Hz)

| Parameter | Value |
| --- | --- |
| Sample rate | **`AUDIO_SAMPLE_HZ = 22050`** |
| Format | 16-bit Philips I2S, stereo slots |
| Content | Mono mix duplicated to L and R |
| Driver | ESP-IDF 5.x `i2s_std`, `I2S_NUM_0`, master TX |
| DMA | **6 descriptors × 256 frames** (~11.6 ms per chunk) |
| Render block | **256 frames** |
| Task | `totoro_audio` on Core 0, priority 2, 4096 B stack |
| Write timeout | 40 ms |
| MCLK | unused |

Pin maps live in [`BOARD_PORTING.md`](BOARD_PORTING.md). Default DevKit V1 wiring: `BCLK=26`, `LRC=27`, `DIN=25`.

When `AMP_SD_PIN >= 0`, `begin()` drives SD high (amp enabled) and `end()` drives SD low (hardware mute). DevKit V1 ships with `AMP_SD_PIN = -1` until GPIO 32 is wired.

### Mix order per sample

```text
SFX voices (≤4)  +  music-box sample
        │
        ▼
 SmallSpeakerEq   (optional, default on)
        │
        ▼
 volume ramp      (~12 ms full-scale)
        │
        ▼
 cubic softLimit  → ±0.95
        │
        ▼
 int16 PCM        → I2S DMA
```

`play()` and `playMelody()` are Core-1 safe. A 16-deep lock-free ring carries SFX commands. The same `SfxId` is ignored for **45 ms** (`kDupGuardMs`) to stop double-triggers.

Pitch scale on `play()` is clamped to **0.65–1.55**. Gesture intensity maps into that range.

---

## 2. Four-voice polyphony

`AudioMixer::kVoices = 4`. Each voice is a `VoiceState` with four oscillator phases, a resonant SVF, and a deterministic `XorShift32` seed (`0xC0FFEE ^ id * 2654435761`).

Voice allocation:

1. First inactive slot.
2. If all four are busy, steal the quietest voice (`|last|`), then the oldest.

Each SFX body ends with a **5 ms** release (`sampleHz / 200`) and shuts down on a near-zero sample, a zero crossing, or the release cap. Edge fades: **~2.5 ms** in, **~12.5 ms** out.

The music box is a fifth mix source with its own **2-voice** celesta pool. It is mixed after the four SFX voices and before EQ.

---

## 3. Nineteen procedural SFX recipes

`SfxId` values 1–19. CLI names match `sfxName()`. Durations are `sfxDurationSec()`.

| ID | CLI | Duration | Recipe |
| --- | --- | --- | --- |
| 1 | `boot` | 0.65 s | Four staggered bells: **C5 523.25**, **E5 659.25**, **G5 783.99**, **D6 1174.66**. Note spacing 0.13 s, gate 0.28 s, decay 4.2, mix × 0.42 |
| 2 | `shake` | 0.28 s | Band-passed rattle, cutoff `2400 + 1800·sin(18t)` Hz, plus a rising chirp **620 → 1180 Hz** |
| 3 | `quake` | 0.75 s | Low rumble **70 → 45 Hz**, 2nd-harmonic body, bouncing spring **180–400 Hz**, light wind |
| 4 | `tap` | 0.24 s | 18 ms wood knock (noise + 1800 Hz woodwind), spring **240 → 620 → 360 Hz** |
| 5 | `dtap` | 0.35 s | Two pops at 0.00 s and 0.11 s (**980 → 280 Hz**), then bell triad **C6 1046.50 / E6 1318.51 / G6 1567.98** |
| 6 | `tilt_l` | 0.30 s | Falling whoosh: band-pass **1800 → 520 Hz**, glide **440 → 290 Hz** |
| 7 | `tilt_r` | 0.30 s | Rising whoosh: band-pass **700 → 2400 Hz**, glide **390 → 580 Hz** |
| 8 | `flip` | 0.55 s | Fluttering ocarina **880 → 520 Hz**, vibrato 7.2 Hz, flutter 13 Hz |
| 9 | `spin` | 0.45 s | Six-note harp run: **C6, D6, E6, G6, A6, C7** (1046.50 … 2093.00 Hz) |
| 10 | `freefall` | 0.45 s | Ocarina “whee” **420 → 960 → 680 Hz** with light vibrato |
| 11 | `bounce` | 0.32 s | Belly drum **155 → 65 Hz** plus 2nd harmonic; chirp **520 → 780 Hz** after 0.10 s |
| 12 | `ocarina` | 0.95 s | Six-note ocarina: **G5, A5, C6, D6, C6, A5** with breath band-pass at 3200 Hz |
| 13 | `dance` | 0.85 s | Five-note marimba + ocarina fifth: **C5, E5, G5, A5, C6** |
| 14 | `roar` | 0.70 s | Soft-square growl **130 → 210 → 95 Hz**, formant 420–780 Hz, 2nd-harmonic chest, three chuckles at 0.28 / 0.40 / 0.52 s |
| 15 | `chu` | 0.22 s | Two ocarina chirps at 0.00 s and 0.09 s, **640 → 840 Hz** |
| 16 | `chibi` | 0.18 s | High giggle **1100 → 1580 → 1280 Hz**, 28 Hz amplitude flutter |
| 17 | `purr` | 0.80 s | 160 Hz hum, 48 Hz AM, 280 Hz low-pass warmth, E5 bell after 0.18 s |
| 18 | `rain` | 0.14 s | Water-drop plink **900 → 1650 Hz** plus 2.4× partial, decay 22 |
| 19 | `land` | 0.12 s | Soft thud **120 → 55 Hz**, 380 Hz low-pass, 2nd-harmonic body |

`sfx all` / `sfx sweep` plays the 13-entry verification list at 420 ms spacing: boot, tap, shake, bounce, tilt_l, tilt_r, flip, spin, ocarina, roar, chu, chibi, quake.

### Character voice profiles

[`voice_profiles.h`](../audio/voice_profiles.h) stores harmonic weights used by character chirps and related voices:

| Character | Base | Harmonic 2 / 3 | Breath | Attack | Decay |
| --- | --- | --- | --- | --- | --- |
| Big | **D3 146.83 Hz** | 0.46 / 0.22 | 0.07 | 22 ms | 240 ms |
| Chu | **G4 392.00 Hz** | 0.24 / 0.09 | 0.18 | 12 ms | 155 ms |
| Chibi | **D6 1174.66 Hz** | 0.30 / 0.18 | 0.035 | 4 ms | 85 ms |

---

## 4. Five pentatonic music-box melodies

`MusicBoxSequencer` plays original C-major pentatonic phrases (C D E G A and octaves). Each note is **0.54 bell + 0.38 ocarina + 0.08 shimmer** at `2.003×` the fundamental. Two overlapping voices steal the oldest note. High notes (> 900 Hz) use a 4.5 ms attack and faster decay (5.6); lower notes use 7.5 ms / 3.8. After the last step the sequencer rings for up to **1 s**, then stops.

CLI: `melody <boot|seed|rain|parade|celebrate|stop>`. Default CLI gain **0.45**; director cues use **0.42**.

### `MELODY_BOOT_MEADOW` (`boot`) — 2.96 s body

| Hz | Note | ms |
| --- | --- | --- |
| 523.25 | C5 | 220 |
| 659.25 | E5 | 220 |
| 783.99 | G5 | 240 |
| 880.00 | A5 | 260 |
| 783.99 | G5 | 220 |
| 659.25 | E5 | 220 |
| 587.33 | D5 | 240 |
| 523.25 | C5 | 420 |
| rest | — | 80 |
| 659.25 | E5 | 180 |
| 783.99 | G5 | 180 |
| 1046.50 | C6 | 480 |

### `MELODY_SEED_RITUAL` (`seed`) — 3.01 s body

| Hz | Note | ms |
| --- | --- | --- |
| 440.00 | A4 | 200 |
| 523.25 | C5 | 200 |
| 587.33 | D5 | 220 |
| 523.25 | C5 | 200 |
| 440.00 | A4 | 200 |
| 392.00 | G4 | 240 |
| 440.00 | A4 | 200 |
| 523.25 | C5 | 280 |
| rest | — | 90 |
| 587.33 | D5 | 200 |
| 523.25 | C5 | 200 |
| 440.00 | A4 | 360 |
| 392.00 | G4 | 420 |

Cued by `SCENE_SEED_DANCE` and the spin-vortex → seed-dance handoff.

### `MELODY_RAIN_LULLABY` (`rain`) — 4.42 s body

| Hz | Note | ms |
| --- | --- | --- |
| 783.99 | G5 | 340 |
| 659.25 | E5 | 340 |
| 587.33 | D5 | 360 |
| 523.25 | C5 | 380 |
| 440.00 | A4 | 360 |
| 392.00 | G4 | 380 |
| 329.63 | E4 | 400 |
| 261.63 | C4 | 560 |
| rest | — | 120 |
| 392.00 | G4 | 280 |
| 329.63 | E4 | 280 |
| 261.63 | C4 | 620 |

Cued by tilt-forward / `SCENE_UMBRELLA_RAIN`.

### `MELODY_TRIO_PARADE` (`parade`) — 2.52 s body

| Hz | Note | ms |
| --- | --- | --- |
| 523.25 | C5 | 140 |
| 523.25 | C5 | 140 |
| 783.99 | G5 | 140 |
| 783.99 | G5 | 140 |
| 880.00 | A5 | 140 |
| 783.99 | G5 | 160 |
| 659.25 | E5 | 140 |
| 587.33 | D5 | 140 |
| 523.25 | C5 | 160 |
| 659.25 | E5 | 140 |
| 783.99 | G5 | 140 |
| 1046.50 | C6 | 280 |
| rest | — | 60 |
| 880.00 | A5 | 140 |
| 783.99 | G5 | 140 |
| 659.25 | E5 | 140 |
| 523.25 | C5 | 320 |

Cued when `SCENE_PARADE` starts.

### `MELODY_CELEBRATION` (`celebrate`) — 2.27 s body

| Hz | Note | ms |
| --- | --- | --- |
| 523.25 | C5 | 120 |
| 659.25 | E5 | 120 |
| 783.99 | G5 | 120 |
| 1046.50 | C6 | 220 |
| 783.99 | G5 | 120 |
| 880.00 | A5 | 120 |
| 1046.50 | C6 | 240 |
| rest | — | 70 |
| 1046.50 | C6 | 140 |
| 880.00 | A5 | 140 |
| 783.99 | G5 | 140 |
| 659.25 | E5 | 140 |
| 783.99 | G5 | 160 |
| 1046.50 | C6 | 420 |

Cued by belly bounce, a 3-shake combo, and a friendship combo streak ≥ 5.

---

## 5. SmallSpeakerEq — 175 Hz HPF + 1.2 kHz shelf

`SmallSpeakerEq` is a zero-heap 0.5 W desk-speaker EQ, enabled by default. CLI: `eq <0|1>`.

| Stage | Design |
| --- | --- |
| High-pass | 1-pole **175 Hz** DC / sub-bass blocker: `y[n] = α (y[n-1] + x[n] − x[n-1])` |
| Presence split | 1-pole low-pass at **1200 Hz** |
| High shelf | `y = hp + 0.32 · (hp − lp)` ≈ **+2.4 dB** above the shelf |
| Input clamp | ±8.0 before filtering |
| Output clamp | ±2.0 after the shelf |

The 175 Hz high-pass keeps cone travel and USB current spikes down. The 1.2 kHz shelf keeps chimes, chirps, and ocarina notes intelligible on a small speaker. Recipes that sit below the high-pass (quake rumble, land thud, belly bounce, roar) add a 2nd-harmonic body so the cue stays audible after the fundamental rolls off.

Toggling EQ clears the filter state.

---

## 6. Cubic soft limiter

After volume, every sample passes through `softLimit()` in [`synth_osc.h`](../audio/synth_osc.h):

```text
z  = clamp(x, -1.5, +1.5)
y  = z - z³ / 6.75          // y(±1.5) = ±1
out = clamp(y × 0.95, -0.95, +0.95)
```

The cubic curve rounds peaks before the 0.5 W speaker and the USB 5 V rail see a hard clip. PCM conversion then scales by 32767 and clamps to ±32767.

`softSquare()` drives a sine by 2.6 through the same limiter for woodwind / growl partials.

---

## 7. USB brownout prevention

MAX98357A current spikes on loud transients can trip the ESP32 brownout detector (`rst:0x1`) on a USB-powered DevKit.

| Guard | Setting |
| --- | --- |
| Default volume | **`AUDIO_INIT_VOL = 42`** (percent of `AUDIO_MAX_VOL = 100`) |
| Volume ramp | ~12 ms full-scale, avoids zipper clicks |
| Soft clip | Cubic limiter into ±0.95 |
| High-pass | 175 Hz, reduces cone / rail current |
| Amp rail | **VIN 5 V**, never 3V3 |
| Bulk capacitor | **100–470 µF** across amp VIN–GND if USB sags |
| Gain pin | Floating = 9 dB; tie `GAIN` to VIN for 6 dB if the speaker distorts |
| Silence | `mute 1`; optional SD GPIO for hardware shutdown |
| BOOT hold | Cycles `{25, 42, 62, 82, 15}` |

Stay at **42%** on USB. Use a powered hub or a 5 V supply before running 82%.

The Core 0 audio task runs with a **6,144-byte** stack, class-member PCM/diagnostics buffers, `0.85×` master USB headroom scaling before the cubic soft limiter, cross-core atomic telemetry, and explicit `vTaskDelay(1)` yields on silence, I2S errors, or every 8 blocks so `IDLE0` never starves.

---

## 8. Gesture → SFX map

| Event | Primary | Secondary |
| --- | --- | --- |
| Boot / `cal` / BOOT hold | `boot` | — |
| Mild shake | `shake` | `chu` |
| Hard shake | `quake` | `roar` |
| Tap | `tap` | delayed `chu` / `chibi` on the hop wave |
| Double-tap | `dtap` | `chibi` |
| Tilt left / right | `tilt_l` / `tilt_r` | — |
| Tilt forward | `rain` | rain lullaby |
| Tilt back | `chu` | — |
| Flip | `flip` | — |
| Spin | `spin` | later `ocarina` + `dance` |
| Freefall | `freefall` | `land` on catch |
| Rock / sleep | `purr` | — |
| Belly bounce | `bounce` | `chu` or `chibi` |
| Floor land | `land` | — |

Full operator playbook: [`MOTION_SOUND_GUIDE.md`](MOTION_SOUND_GUIDE.md). CLI syntax: [`CLI_REFERENCE.md`](CLI_REFERENCE.md).
