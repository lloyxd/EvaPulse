/*
  EvaPulse TotoroBuddy — Studio-Ghibli-inspired procedural SFX recipes.
  Every non-none SfxId renders a distinctive PCM voice with zero heap allocation.
*/
#pragma once

#include <stdint.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "synth_osc.h"

namespace totoro {

struct VoiceState {
  SfxId id;
  bool active;
  float gain;
  uint32_t sampleHz;
  uint32_t index;
  uint32_t duration;
  uint32_t release;
  float phase[4];
  float lp;
  float bp;
  float env;
  float last;
  float aux[4];
  XorShift32 rng;
  ResonantSvf filt;
  float pitchScale = 1.0f;
};

inline float voicePitch(const VoiceState &v) {
  const float p = v.pitchScale;
  if (!(p > 0.0f) || p != p) return 1.0f;
  return dspClamp(p, 0.65f, 1.55f);
}

inline float pitchedHz(const VoiceState &v, float hz) {
  return hz * voicePitch(v);
}

inline float sfxDurationSec(SfxId id) {
  switch (id) {
    case SFX_BOOT_CHIME:       return 0.65f;
    case SFX_SHAKE_MILD:       return 0.28f;
    case SFX_SHAKE_EARTHQUAKE: return 0.75f;
    case SFX_TAP_BOING:        return 0.24f;
    case SFX_DOUBLE_TAP_POP:   return 0.35f;
    case SFX_TILT_WHOOSH_L:    return 0.30f;
    case SFX_TILT_WHOOSH_R:    return 0.30f;
    case SFX_FLIP_FLOAT:       return 0.55f;
    case SFX_SPIN_TWIRL:       return 0.45f;
    case SFX_FREEFALL_WHEE:    return 0.45f;
    case SFX_BELLY_BOUNCE:     return 0.32f;
    case SFX_TRIO_OCARINA:     return 0.95f;
    case SFX_SEED_DANCE:       return 0.85f;
    case SFX_BIG_ROAR_LAUGH:   return 0.70f;
    case SFX_CHU_CHIRP:        return 0.22f;
    case SFX_CHIBI_SQUEAK:     return 0.18f;
    case SFX_COZY_PURR:        return 0.80f;
    case SFX_RAIN_DROP:        return 0.14f;
    case SFX_LAND_THUD:        return 0.12f;
    default:                   return 0.0f;
  }
}

inline float edgeFade(uint32_t index, uint32_t duration, uint32_t sampleHz) {
  const uint32_t fadeIn = sampleHz / 400u;   // ~2.5 ms
  const uint32_t fadeOut = sampleHz / 80u;   // ~12.5 ms
  float g = 1.0f;
  if (fadeIn > 0 && index < fadeIn) {
    g *= (float)index / (float)fadeIn;
  }
  if (duration > 0 && fadeOut > 0 && index + fadeOut > duration) {
    if (index >= duration) return 0.0f;
    g *= (float)(duration - index) / (float)fadeOut;
  }
  return g;
}

inline float noteGate(float t, float start, float dur, float attack, float release) {
  if (t < start || t >= start + dur) return 0.0f;
  const float u = t - start;
  float g = 1.0f;
  if (attack > 0.0f && u < attack) g *= u / attack;
  const float remain = start + dur - t;
  if (release > 0.0f && remain < release) g *= remain / release;
  return g;
}

inline float seqNoteHz(const float *hz, int count, float t, float noteDur, int *idxOut) {
  if (noteDur <= 0.0f) {
    if (idxOut) *idxOut = 0;
    return 0.0f;
  }
  int idx = (int)(t / noteDur);
  if (idx < 0) idx = 0;
  if (idx >= count) idx = count - 1;
  if (idxOut) *idxOut = idx;
  return hz[idx];
}

inline void startVoice(VoiceState &v, SfxId id, float gain, uint32_t sampleHz,
                       float pitchScale = 1.0f) {
  v.id = id;
  v.gain = gain;
  v.sampleHz = sampleHz ? sampleHz : (uint32_t)AUDIO_SAMPLE_HZ;
  v.pitchScale = pitchScale;
  if (!(v.pitchScale > 0.0f) || v.pitchScale != v.pitchScale) v.pitchScale = 1.0f;
  v.pitchScale = dspClamp(v.pitchScale, 0.65f, 1.55f);
  v.index = 0;
  v.lp = 0.0f;
  v.bp = 0.0f;
  v.env = 0.0f;
  v.last = 0.0f;
  for (int i = 0; i < 4; ++i) {
    v.phase[i] = 0.0f;
    v.aux[i] = 0.0f;
  }
  v.rng.seed(0xC0FFEEu ^ ((uint32_t)id * 2654435761u));
  v.filt.reset();
  v.filt.setCutoff(800.0f, (float)v.sampleHz, 0.7f);

  const float dur = sfxDurationSec(id);
  if (id == SFX_NONE || id >= SFX_COUNT || dur <= 0.0f) {
    v.active = false;
    v.duration = 0;
    v.release = 0;
    return;
  }
  v.duration = (uint32_t)(dur * (float)v.sampleHz + 0.5f);
  v.release = v.sampleHz / 200u;  // 5 ms tail for zero-crossing shutdown
  if (v.duration < 8u) v.duration = 8u;
  v.active = true;
}

inline float renderBootChime(VoiceState &v, float t) {
  static const float kHz[4] = {523.25f, 659.25f, 783.99f, 1174.66f};
  float mix = 0.0f;
  for (int n = 0; n < 4; ++n) {
    const float start = 0.13f * (float)n;
    const float g = noteGate(t, start, 0.28f, 0.008f, 0.10f);
    if (g <= 0.0f) continue;
    const float localT = t - start;
    advancePhase01(v.phase[n], pitchedHz(v, kHz[n]), (float)v.sampleHz);
    mix += g * fastDecay(localT, 4.2f) * bellWave(v.phase[n]);
  }
  return mix * 0.42f;
}

inline float renderShakeMild(VoiceState &v, float t) {
  const float n = whiteNoise(v.rng);
  v.filt.setCutoff(2400.0f + 1800.0f * fastSin(t * 18.0f), (float)v.sampleHz, 0.45f);
  const float rattle = v.filt.bandpass(n) * fastDecay(t, 9.0f);
  const float chirpHz = dspLerp(620.0f, 1180.0f, dspClamp(t / 0.22f, 0.0f, 1.0f));
  advancePhase01(v.phase[0], pitchedHz(v, chirpHz), (float)v.sampleHz);
  const float chirp = fastSin(v.phase[0]) * fastDecay(t, 7.5f) * 0.45f;
  return rattle * 0.32f + chirp;
}

inline float renderEarthquake(VoiceState &v, float t) {
  const float rumbleHz = dspLerp(70.0f, 45.0f, dspClamp(t / 0.75f, 0.0f, 1.0f));
  v.filt.setCutoff(rumbleHz * 2.4f, (float)v.sampleHz, 0.35f);
  const float rumble = v.filt.lowpass(whiteNoise(v.rng)) * 1.35f * fastDecay(t, 1.6f);
  // Playful bouncing spring boings
  const float bounce = dspAbs(fastSin(t * 7.5f));
  const float boingHz = 180.0f + 220.0f * bounce;
  advancePhase01(v.phase[0], pitchedHz(v, boingHz), (float)v.sampleHz);
  const float boing = fastSin(v.phase[0]) * bounce * fastDecay(t, 2.4f) * 0.34f;
  // Warm 2nd-harmonic body so the 45–70 Hz rumble stays punchy on a 0.5W speaker.
  advancePhase01(v.phase[1], pitchedHz(v, rumbleHz * 2.0f), (float)v.sampleHz);
  const float body2 = fastSin(v.phase[1]) * fastDecay(t, 1.7f) * 0.36f;
  advancePhase01(v.phase[2], pitchedHz(v, boingHz * 2.0f), (float)v.sampleHz);
  const float boing2 = fastSin(v.phase[2]) * bounce * fastDecay(t, 2.6f) * 0.16f;
  v.aux[0] += 0.012f;
  const float wind = whiteNoise(v.rng) * 0.10f * fastSin(t * 3.0f + 0.2f);
  return rumble * 0.62f + body2 + boing + boing2 + wind;
}

inline float renderTapBoing(VoiceState &v, float t) {
  float knock = 0.0f;
  if (t < 0.018f) {
    knock = whiteNoise(v.rng) * (1.0f - t / 0.018f) * 0.55f;
    knock += woodwindWave(t * pitchedHz(v, 1800.0f)) * (1.0f - t / 0.018f) * 0.35f;
  }
  float hz;
  if (t < 0.08f) hz = dspLerp(240.0f, 620.0f, t / 0.08f);
  else hz = dspLerp(620.0f, 360.0f, dspClamp((t - 0.08f) / 0.16f, 0.0f, 1.0f));
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float spring = fastSin(v.phase[0]) * fastDecay(t, 9.0f);
  return knock * 0.70f + spring * 0.62f;
}

inline float renderDoubleTapPop(VoiceState &v, float t) {
  float mix = 0.0f;
  const float pops[2] = {0.00f, 0.11f};
  for (int i = 0; i < 2; ++i) {
    const float u = t - pops[i];
    if (u >= 0.0f && u < 0.07f) {
      const float hz = dspLerp(980.0f, 280.0f, u / 0.07f);
      advancePhase01(v.phase[i], pitchedHz(v, hz), (float)v.sampleHz);
      mix += fastSin(v.phase[i]) * (1.0f - u / 0.07f) * 0.55f;
      mix += whiteNoise(v.rng) * (1.0f - u / 0.07f) * 0.12f;
    }
  }
  static const float kTriad[3] = {1046.50f, 1318.51f, 1567.98f};
  for (int n = 0; n < 3; ++n) {
    const float start = 0.16f + 0.035f * (float)n;
    const float g = noteGate(t, start, 0.16f, 0.006f, 0.06f);
    if (g <= 0.0f) continue;
    advancePhase01(v.phase[2 + (n & 1)], pitchedHz(v, kTriad[n]), (float)v.sampleHz);
    mix += g * bellWave(v.phase[2 + (n & 1)]) * 0.28f;
  }
  return mix;
}

inline float renderWhoosh(VoiceState &v, float t, bool left) {
  const float tn = dspClamp(t / 0.30f, 0.0f, 1.0f);
  const float cutoff = left ? dspLerp(1800.0f, 520.0f, tn) : dspLerp(700.0f, 2400.0f, tn);
  v.filt.setCutoff(cutoff, (float)v.sampleHz, left ? 0.85f : 0.55f);
  const float breeze = v.filt.bandpass(whiteNoise(v.rng));
  const float hz = left ? dspLerp(440.0f, 290.0f, tn) : dspLerp(390.0f, 580.0f, tn);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float glide = fastSin(v.phase[0]) * 0.28f;
  const float env = fastSin(tn * 0.5f);  // 0..1 hump
  return (breeze * 0.62f + glide) * env;
}

inline float renderFlipFloat(VoiceState &v, float t) {
  const float tn = dspClamp(t / 0.55f, 0.0f, 1.0f);
  const float vib = 1.0f + 0.035f * fastSin(t * 7.2f);
  const float flutter = 0.72f + 0.28f * fastSin(t * 13.0f);
  const float hz = dspLerp(880.0f, 520.0f, tn) * vib;
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float whistle = ocarinaWave(v.phase[0], whiteNoise(v.rng) * 0.4f);
  return whistle * flutter * fastDecay(t, 1.8f) * 0.55f;
}

inline float renderSpinTwirl(VoiceState &v, float t) {
  static const float kHz[6] = {1046.50f, 1174.66f, 1318.51f, 1567.98f, 1760.00f, 2093.00f};
  const float noteDur = 0.45f / 6.0f;
  int idx = 0;
  const float hz = seqNoteHz(kHz, 6, t, noteDur, &idx);
  const float localT = t - noteDur * (float)idx;
  const float g = noteGate(localT, 0.0f, noteDur, 0.006f, 0.018f);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  advancePhase01(v.phase[1], pitchedHz(v, hz * 2.0f), (float)v.sampleHz);
  const float harp = 0.70f * fastSin(v.phase[0]) + 0.22f * triWave(v.phase[0])
                   + 0.08f * fastSin(v.phase[1]);
  return harp * g * 0.62f;
}

inline float renderFreefallWhee(VoiceState &v, float t) {
  float hz;
  if (t < 0.22f) hz = dspLerp(420.0f, 960.0f, t / 0.22f);
  else hz = dspLerp(960.0f, 680.0f, dspClamp((t - 0.22f) / 0.23f, 0.0f, 1.0f));
  hz *= 1.0f + 0.02f * fastSin(t * 9.0f);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float whee = ocarinaWave(v.phase[0], whiteNoise(v.rng) * 0.25f);
  return whee * fastDecay(t, 1.5f) * 0.58f;
}

inline float renderBellyBounce(VoiceState &v, float t) {
  const float hz = dspLerp(155.0f, 65.0f, dspClamp(t / 0.18f, 0.0f, 1.0f));
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float drum = fastSin(v.phase[0]) * fastDecay(t, 11.0f);
  // 2nd harmonic keeps the bounce audible after the 0.5W speaker rolls off the fundamental.
  advancePhase01(v.phase[2], pitchedHz(v, hz * 2.0f), (float)v.sampleHz);
  const float body2 = fastSin(v.phase[2]) * fastDecay(t, 10.0f);
  float chirp = 0.0f;
  if (t > 0.10f) {
    const float u = t - 0.10f;
    const float chz = dspLerp(520.0f, 780.0f, dspClamp(u / 0.16f, 0.0f, 1.0f));
    advancePhase01(v.phase[1], pitchedHz(v, chz), (float)v.sampleHz);
    chirp = fastSin(v.phase[1]) * fastDecay(u, 10.0f) * 0.32f;
  }
  return drum * 0.62f + body2 * 0.42f + chirp;
}

inline float renderTrioOcarina(VoiceState &v, float t) {
  static const float kHz[6] = {783.99f, 880.00f, 1046.50f, 1174.66f, 1046.50f, 880.00f};
  const float noteDur = 0.95f / 6.0f;
  int idx = 0;
  const float hz = seqNoteHz(kHz, 6, t, noteDur, &idx);
  const float localT = t - noteDur * (float)idx;
  const float g = noteGate(localT, 0.0f, noteDur * 0.96f, 0.018f, 0.040f);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  const float breath = whiteNoise(v.rng);
  v.filt.setCutoff(3200.0f, (float)v.sampleHz, 1.1f);
  const float air = v.filt.bandpass(breath) * 0.35f;
  return ocarinaWave(v.phase[0], air) * g * 0.58f;
}

inline float renderSeedDance(VoiceState &v, float t) {
  static const float kHz[5] = {523.25f, 659.25f, 783.99f, 880.00f, 1046.50f};
  const float noteDur = 0.85f / 5.0f;
  int idx = 0;
  const float hz = seqNoteHz(kHz, 5, t, noteDur, &idx);
  const float localT = t - noteDur * (float)idx;
  const float gMar = noteGate(localT, 0.0f, noteDur * 0.70f, 0.004f, 0.05f);
  const float gOca = noteGate(localT, 0.02f, noteDur * 0.90f, 0.016f, 0.04f);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  advancePhase01(v.phase[1], pitchedHz(v, hz * 1.5f), (float)v.sampleHz);
  const float marimba = (0.75f * fastSin(v.phase[0]) + 0.25f * triWave(v.phase[0]))
                        * fastDecay(localT, 14.0f);
  const float oca = ocarinaWave(v.phase[1], whiteNoise(v.rng) * 0.2f);
  return (marimba * gMar * 0.55f) + (oca * gOca * 0.32f);
}

inline float renderBigRoarLaugh(VoiceState &v, float t) {
  float hz;
  if (t < 0.22f) hz = dspLerp(130.0f, 210.0f, t / 0.22f);
  else hz = dspLerp(210.0f, 95.0f, dspClamp((t - 0.22f) / 0.48f, 0.0f, 1.0f));
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  advancePhase01(v.phase[1], pitchedHz(v, hz * 2.15f), (float)v.sampleHz);
  const float growl = 0.55f * softSquare(v.phase[0]) + 0.25f * fastSin(v.phase[1])
                    + 0.20f * whiteNoise(v.rng);
  v.filt.setCutoff(dspLerp(420.0f, 780.0f, dspClamp(t / 0.25f, 0.0f, 1.0f)),
                   (float)v.sampleHz, 0.40f);
  const float formant = v.filt.bandpass(growl);
  // Warm 2nd-harmonic chest tone that survives a small desk speaker.
  advancePhase01(v.phase[3], pitchedHz(v, hz * 2.0f), (float)v.sampleHz);
  const float body2 = fastSin(v.phase[3]) * 0.34f;
  // Friendly chuckles: three short bursts
  float chuckle = 0.0f;
  const float cStarts[3] = {0.28f, 0.40f, 0.52f};
  for (int i = 0; i < 3; ++i) {
    const float u = t - cStarts[i];
    if (u >= 0.0f && u < 0.08f) {
      advancePhase01(v.phase[2], pitchedHz(v, 240.0f + 40.0f * (float)i), (float)v.sampleHz);
      chuckle += fastSin(v.phase[2]) * (1.0f - u / 0.08f) * 0.22f;
    }
  }
  return (formant * 0.82f + body2 + chuckle) * fastDecay(t, 1.7f);
}

inline float renderChuChirp(VoiceState &v, float t) {
  float mix = 0.0f;
  const float starts[2] = {0.00f, 0.09f};
  for (int i = 0; i < 2; ++i) {
    const float u = t - starts[i];
    if (u < 0.0f || u > 0.10f) continue;
    const float hz = dspLerp(640.0f, 840.0f, u / 0.10f);
    advancePhase01(v.phase[i], pitchedHz(v, hz), (float)v.sampleHz);
    mix += ocarinaWave(v.phase[i], whiteNoise(v.rng) * 0.2f) * (1.0f - u / 0.10f) * 0.55f;
  }
  return mix;
}

inline float renderChibiSqueak(VoiceState &v, float t) {
  float hz;
  if (t < 0.07f) hz = dspLerp(1100.0f, 1580.0f, t / 0.07f);
  else hz = dspLerp(1580.0f, 1280.0f, dspClamp((t - 0.07f) / 0.11f, 0.0f, 1.0f));
  const float giggle = 0.70f + 0.30f * fastSin(t * 28.0f);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  return fastSin(v.phase[0]) * giggle * fastDecay(t, 8.0f) * 0.50f;
}

inline float renderCozyPurr(VoiceState &v, float t) {
  advancePhase01(v.phase[0], pitchedHz(v, 160.0f), (float)v.sampleHz);
  advancePhase01(v.phase[1], pitchedHz(v, 48.0f), (float)v.sampleHz);
  const float am = 0.55f + 0.45f * (0.5f + 0.5f * fastSin(v.phase[1]));
  const float hum = fastSin(v.phase[0]) * am;
  v.filt.setCutoff(280.0f, (float)v.sampleHz, 0.9f);
  const float warm = v.filt.lowpass(hum + whiteNoise(v.rng) * 0.08f);
  float bell = 0.0f;
  if (t > 0.18f && t < 0.55f) {
    advancePhase01(v.phase[2], pitchedHz(v, 659.25f), (float)v.sampleHz);
    bell = bellWave(v.phase[2]) * fastDecay(t - 0.18f, 5.0f) * 0.18f;
  }
  return (warm * 0.70f + bell) * fastDecay(t, 1.4f);
}

inline float renderRainDrop(VoiceState &v, float t) {
  const float tn = dspClamp(t / 0.14f, 0.0f, 1.0f);
  const float hz = dspLerp(900.0f, 1650.0f, tn);
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  advancePhase01(v.phase[1], pitchedHz(v, hz * 2.4f), (float)v.sampleHz);
  const float plink = 0.78f * fastSin(v.phase[0]) + 0.22f * fastSin(v.phase[1]);
  return plink * fastDecay(t, 22.0f) * 0.62f;
}

inline float renderLandThud(VoiceState &v, float t) {
  const float hz = dspLerp(120.0f, 55.0f, dspClamp(t / 0.12f, 0.0f, 1.0f));
  advancePhase01(v.phase[0], pitchedHz(v, hz), (float)v.sampleHz);
  // Open the lowpass enough for the 2nd harmonic to reach a 0.5W speaker.
  v.filt.setCutoff(380.0f, (float)v.sampleHz, 0.85f);
  const float body = v.filt.lowpass(fastSin(v.phase[0]) + whiteNoise(v.rng) * 0.22f);
  advancePhase01(v.phase[1], pitchedHz(v, hz * 2.0f), (float)v.sampleHz);
  const float body2 = fastSin(v.phase[1]) * 0.48f;
  return (body * 0.70f + body2) * fastDecay(t, 18.0f) * 0.88f;
}

inline float renderVoiceRaw(VoiceState &v, float t) {
  switch (v.id) {
    case SFX_BOOT_CHIME:       return renderBootChime(v, t);
    case SFX_SHAKE_MILD:       return renderShakeMild(v, t);
    case SFX_SHAKE_EARTHQUAKE: return renderEarthquake(v, t);
    case SFX_TAP_BOING:        return renderTapBoing(v, t);
    case SFX_DOUBLE_TAP_POP:   return renderDoubleTapPop(v, t);
    case SFX_TILT_WHOOSH_L:    return renderWhoosh(v, t, true);
    case SFX_TILT_WHOOSH_R:    return renderWhoosh(v, t, false);
    case SFX_FLIP_FLOAT:       return renderFlipFloat(v, t);
    case SFX_SPIN_TWIRL:       return renderSpinTwirl(v, t);
    case SFX_FREEFALL_WHEE:    return renderFreefallWhee(v, t);
    case SFX_BELLY_BOUNCE:     return renderBellyBounce(v, t);
    case SFX_TRIO_OCARINA:     return renderTrioOcarina(v, t);
    case SFX_SEED_DANCE:       return renderSeedDance(v, t);
    case SFX_BIG_ROAR_LAUGH:   return renderBigRoarLaugh(v, t);
    case SFX_CHU_CHIRP:        return renderChuChirp(v, t);
    case SFX_CHIBI_SQUEAK:     return renderChibiSqueak(v, t);
    case SFX_COZY_PURR:        return renderCozyPurr(v, t);
    case SFX_RAIN_DROP:        return renderRainDrop(v, t);
    case SFX_LAND_THUD:        return renderLandThud(v, t);
    default:                   return 0.0f;
  }
}

inline float renderVoiceSample(VoiceState &v) {
  if (!v.active) return 0.0f;
  v.pitchScale = voicePitch(v);
  const float sr = (float)(v.sampleHz ? v.sampleHz : (uint32_t)AUDIO_SAMPLE_HZ);
  const float t = (float)v.index / sr;
  float s = renderVoiceRaw(v, t);
  s *= v.gain;
  s *= edgeFade(v.index, v.duration, v.sampleHz);
  if (s != s) s = 0.0f;  // NaN guard
  s = dspClamp(s, -1.2f, 1.2f);

  const bool pastBody = v.index >= v.duration;
  const bool nearZero = dspAbs(s) < 0.012f;
  const bool crossed = (v.last <= 0.0f && s >= 0.0f) || (v.last >= 0.0f && s <= 0.0f);
  v.last = s;
  v.index++;

  if (pastBody && (nearZero || crossed || v.index >= v.duration + v.release)) {
    v.active = false;
    return 0.0f;
  }
  if (v.index > v.duration + v.release + 4u) {
    v.active = false;
  }
  return s;
}

}  // namespace totoro
