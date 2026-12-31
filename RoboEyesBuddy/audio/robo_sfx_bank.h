/*
  EvaPulse RoboEyesBuddy — zero-heap Wall-E / Vector / R2-D2 vocalization bank.
  Fast 256-entry LUT sine, formant / FM / whistle oscillators, 175 Hz HPF,
  1.2 kHz presence EQ, and NaN-safe cubic softLimit. Portable C++17.
*/
#pragma once

#include "../eyes_types.h"

#include <cmath>
#include <cstdint>

namespace roboeyes {

inline constexpr float kRoboPi = 3.14159265358979323846f;
inline constexpr float kRoboTwoPi = 6.28318530717958647692f;
inline constexpr uint32_t kSineLutSize = 256;
inline constexpr float kHpfHz = 175.0f;
inline constexpr float kPresenceHz = 1200.0f;
inline constexpr float kPresenceDb = 5.0f;
inline constexpr float kPresenceQ = 0.85f;

struct RoboVoice {
  RoboSfx id;
  bool active;
  float gain;
  float pitchScale;
  uint32_t sampleHz;
  uint32_t t;
  uint32_t dur;
  float dt;
  float ph0;
  float ph1;
  float ph2;
  float ph3;
  float lfoPh;
  float modPh;
  uint32_t rng;
  float hpfA;
  float hpfX;
  float hpfY;
  float eqB0;
  float eqB1;
  float eqB2;
  float eqA1;
  float eqA2;
  float eqZ1;
  float eqZ2;
};

inline float clampf(float x, float lo, float hi) {
  if (x < lo) {
    return lo;
  }
  if (x > hi) {
    return hi;
  }
  return x;
}

inline float wrap01(float p) {
  if (!std::isfinite(p)) {
    return 0.0f;
  }
  p -= std::floor(p);
  if (p < 0.0f) {
    p += 1.0f;
  }
  if (p >= 1.0f) {
    p -= 1.0f;
  }
  return p;
}

inline float sanitizeFinite(float x, float fallback) {
  return std::isfinite(x) ? x : fallback;
}

// NaN-safe cubic limiter: f(±1.5) = ±1, f'(±1.5) = 0.
inline float softLimit(float x) {
  if (!std::isfinite(x)) {
    return 0.0f;
  }
  constexpr float kKnee = 1.5f;
  if (x >= kKnee) {
    return 1.0f;
  }
  if (x <= -kKnee) {
    return -1.0f;
  }
  return x - (4.0f / 27.0f) * x * x * x;
}

inline const float *sineLut() {
  static float table[kSineLutSize + 1u];
  static bool ready = false;
  if (!ready) {
    for (uint32_t i = 0; i <= kSineLutSize; ++i) {
      table[i] = std::sin(kRoboTwoPi * static_cast<float>(i) /
                          static_cast<float>(kSineLutSize));
    }
    ready = true;
  }
  return table;
}

inline float lutSin(float turns) {
  const float x = wrap01(turns) * static_cast<float>(kSineLutSize);
  const int i = static_cast<int>(x);
  const float frac = x - static_cast<float>(i);
  const float *tbl = sineLut();
  const int i0 = i & static_cast<int>(kSineLutSize - 1u);
  return tbl[i0] + (tbl[i0 + 1] - tbl[i0]) * frac;
}

inline float lutCos(float turns) { return lutSin(turns + 0.25f); }

inline void advancePhase(float &ph, float hz, float dt) {
  ph = wrap01(ph + hz * dt);
}

inline float formantOsc(float ph) {
  return 0.60f * lutSin(ph) + 0.26f * lutSin(ph * 2.0f) +
         0.12f * lutSin(ph * 3.0f) + 0.05f * lutSin(ph * 4.0f);
}

inline float whistleOsc(float ph) {
  return 0.92f * lutSin(ph) + 0.08f * lutSin(ph * 2.0f);
}

inline float buzzOsc(float ph) {
  return 0.42f * lutSin(ph) + 0.38f * lutSin(ph * 2.0f) +
         0.34f * lutSin(ph * 3.0f);
}

inline float fmOsc(float carPh, float modPh, float indexRad) {
  const float mod = lutSin(modPh);
  return lutSin(carPh + (indexRad * mod) / kRoboTwoPi);
}

inline float expGlide(float f0, float f1, float t01) {
  t01 = clampf(t01, 0.0f, 1.0f);
  if (f0 <= 1.0f) {
    f0 = 1.0f;
  }
  if (f1 <= 1.0f) {
    f1 = 1.0f;
  }
  return f0 * std::pow(f1 / f0, t01);
}

inline float smoothstep01(float t) {
  t = clampf(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

inline float envAR(uint32_t t, uint32_t dur, uint32_t atk, uint32_t rel) {
  if (dur == 0u || t >= dur) {
    return 0.0f;
  }
  float e = 1.0f;
  if (atk > 0u && t < atk) {
    e = static_cast<float>(t) / static_cast<float>(atk);
  }
  const uint32_t relStart = (dur > rel) ? (dur - rel) : 0u;
  if (rel > 0u && t >= relStart) {
    const uint32_t span = dur - relStart;
    e *= (span > 0u) ? (static_cast<float>(dur - t) / static_cast<float>(span))
                     : 0.0f;
  }
  return e;
}

inline float envBell(uint32_t t, uint32_t atk, uint32_t decay) {
  if (t < atk) {
    return (atk > 0u) ? (static_cast<float>(t) / static_cast<float>(atk)) : 1.0f;
  }
  if (decay == 0u) {
    return 0.0f;
  }
  const uint32_t d = t - atk;
  if (d >= decay) {
    return 0.0f;
  }
  const float u = 1.0f - static_cast<float>(d) / static_cast<float>(decay);
  return u * u;
}

inline float nextNoise(RoboVoice &v) {
  v.rng = v.rng * 1664525u + 1013904223u;
  const uint32_t bits = (v.rng >> 8) & 0xFFFFu;
  return (static_cast<float>(bits) / 32768.0f) - 1.0f;
}

inline uint32_t msToSamples(float seconds, uint32_t sampleHz) {
  if (sampleHz == 0u) {
    sampleHz = 22050u;
  }
  const float n = seconds * static_cast<float>(sampleHz) + 0.5f;
  if (n < 1.0f) {
    return 1u;
  }
  return static_cast<uint32_t>(n);
}

inline float sfxDurationSec(RoboSfx id) {
  switch (id) {
    case SFX_BOOT:
      return 0.50f;
    case SFX_PICKUP:
      return 0.32f;
    case SFX_PUTDOWN:
      return 0.25f;
    case SFX_TAP_BOOP:
      return 0.14f;
    case SFX_HAPPY_GIGGLE:
      return 0.48f;
    case SFX_CONFUSED_WARBLE:
      return 0.38f;
    case SFX_DIZZY_SWIRL:
      return 0.65f;
    case SFX_ANGRY_GRUMBLE:
      return 0.42f;
    case SFX_SCARED_TRILL:
      return 0.45f;
    case SFX_LOVE_PURR:
      return 0.60f;
    case SFX_SLEEP_SIGH:
      return 0.55f;
    case SFX_FREEFALL_WHEE:
      return 0.42f;
    default:
      return 0.0f;
  }
}

inline void prepareVoiceFilters(RoboVoice &v) {
  const float fs = static_cast<float>(v.sampleHz == 0u ? 22050u : v.sampleHz);
  const float dt = 1.0f / fs;
  const float rc = 1.0f / (kRoboTwoPi * kHpfHz);
  v.hpfA = rc / (rc + dt);
  v.hpfX = 0.0f;
  v.hpfY = 0.0f;

  const float A = std::pow(10.0f, kPresenceDb / 40.0f);
  const float w0 = kRoboTwoPi * kPresenceHz / fs;
  const float cosw = std::cos(w0);
  const float sinw = std::sin(w0);
  const float alpha = sinw / (2.0f * kPresenceQ);
  const float b0 = 1.0f + alpha * A;
  const float b1 = -2.0f * cosw;
  const float b2 = 1.0f - alpha * A;
  const float a0 = 1.0f + alpha / A;
  const float a1 = -2.0f * cosw;
  const float a2 = 1.0f - alpha / A;
  v.eqB0 = b0 / a0;
  v.eqB1 = b1 / a0;
  v.eqB2 = b2 / a0;
  v.eqA1 = a1 / a0;
  v.eqA2 = a2 / a0;
  v.eqZ1 = 0.0f;
  v.eqZ2 = 0.0f;
}

inline float processHpf(RoboVoice &v, float x) {
  const float y = v.hpfA * (v.hpfY + x - v.hpfX);
  v.hpfX = x;
  v.hpfY = y;
  return y;
}

inline float processPresence(RoboVoice &v, float x) {
  const float y = v.eqB0 * x + v.eqZ1;
  v.eqZ1 = v.eqB1 * x - v.eqA1 * y + v.eqZ2;
  v.eqZ2 = v.eqB2 * x - v.eqA2 * y;
  return y;
}

inline void startRoboVoice(RoboVoice &v, RoboSfx id, float gain,
                           uint32_t sampleHz, float pitchScale = 1.0f) {
  v = RoboVoice{};
  v.id = id;
  v.gain = clampf(sanitizeFinite(gain, 1.0f), 0.0f, 2.0f);
  v.pitchScale = sanitizeFinite(pitchScale, 1.0f);
  if (v.pitchScale <= 0.0f) {
    v.pitchScale = 1.0f;
  }
  v.pitchScale = clampf(v.pitchScale, 0.25f, 4.0f);
  v.sampleHz = (sampleHz == 0u) ? 22050u : sampleHz;
  v.dt = 1.0f / static_cast<float>(v.sampleHz);
  v.rng = 0xA341316Cu ^ (static_cast<uint32_t>(id) * 2654435761u);
  const float durSec = sfxDurationSec(id);
  v.dur = (durSec > 0.0f) ? msToSamples(durSec, v.sampleHz) : 0u;
  v.active = (id != SFX_NONE && id < SFX_COUNT && v.dur > 0u && v.gain > 0.0f);
  prepareVoiceFilters(v);
}

inline float renderBoot(RoboVoice &v) {
  static constexpr float kNotes[4] = {523.251f, 783.991f, 1046.502f, 1318.510f};
  const uint32_t noteDur = (v.dur / 4u) == 0u ? 1u : (v.dur / 4u);
  uint32_t note = v.t / noteDur;
  if (note > 3u) {
    note = 3u;
  }
  const uint32_t local = v.t - note * noteDur;
  const float hz = kNotes[note] * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  const uint32_t atk = msToSamples(0.010f, v.sampleHz);
  const uint32_t rel = msToSamples(0.028f, v.sampleHz);
  const float env = envAR(local, noteDur, atk, rel);
  const float sparkle = 0.10f * lutSin(v.ph0 * 5.0f);
  return (formantOsc(v.ph0) + sparkle) * env * 0.78f;
}

inline float renderPickup(RoboVoice &v) {
  const float sec = static_cast<float>(v.t) * v.dt;
  float hz = 480.0f;
  float env = 0.0f;
  if (sec < 0.145f) {
    const float u = sec / 0.145f;
    hz = expGlide(480.0f, 860.0f, smoothstep01(u));
    env = envAR(v.t, msToSamples(0.145f, v.sampleHz),
                msToSamples(0.012f, v.sampleHz),
                msToSamples(0.030f, v.sampleHz));
  } else if (sec < 0.168f) {
    return 0.0f;
  } else {
    const float u = (sec - 0.168f) / 0.152f;
    hz = expGlide(820.0f, 1120.0f, smoothstep01(u));
    hz += 28.0f * lutSin(v.lfoPh) * u;
    advancePhase(v.lfoPh, 11.0f, v.dt);
    const uint32_t t2 = v.t - msToSamples(0.168f, v.sampleHz);
    const uint32_t d2 = v.dur - msToSamples(0.168f, v.sampleHz);
    env = envAR(t2, d2, msToSamples(0.008f, v.sampleHz),
                msToSamples(0.040f, v.sampleHz));
  }
  hz *= v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  return (0.72f * whistleOsc(v.ph0) + 0.28f * formantOsc(v.ph0)) * env * 0.80f;
}

inline float renderPutdown(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  const float hz = expGlide(760.0f, 440.0f, smoothstep01(u)) * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  advancePhase(v.ph1, hz * 0.5f, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.014f, v.sampleHz),
                          msToSamples(0.070f, v.sampleHz));
  const float mm = 0.22f * lutSin(v.ph1) * (1.0f - u);
  return (formantOsc(v.ph0) * 0.82f + mm) * env * 0.76f;
}

inline float renderTapBoop(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  const float hz = expGlide(680.0f, 920.0f, u) * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.003f, v.sampleHz),
                          msToSamples(0.055f, v.sampleHz));
  const float click = 0.12f * lutSin(v.ph0 * 3.0f) * (1.0f - u);
  return (whistleOsc(v.ph0) + click) * env * 0.88f;
}

inline float renderHappyGiggle(RoboVoice &v) {
  static constexpr float kNotes[4] = {783.991f, 987.767f, 1174.659f, 1318.510f};
  static constexpr float kOn[4] = {0.00f, 0.11f, 0.22f, 0.33f};
  const float sec = static_cast<float>(v.t) * v.dt;
  float mix = 0.0f;
  for (int n = 0; n < 4; ++n) {
    const float local = sec - kOn[n];
    if (local < 0.0f || local > 0.095f) {
      continue;
    }
    const float bounce = 1.0f + 0.06f * lutSin(local * 18.0f);
    const float hz = kNotes[n] * bounce * v.pitchScale;
    float *ph = (n == 0) ? &v.ph0 : (n == 1) ? &v.ph1 : (n == 2) ? &v.ph2 : &v.ph3;
    advancePhase(*ph, hz, v.dt);
    const uint32_t lt = static_cast<uint32_t>(local * static_cast<float>(v.sampleHz));
    const uint32_t nd = msToSamples(0.095f, v.sampleHz);
    const float env = envAR(lt, nd, msToSamples(0.006f, v.sampleHz),
                            msToSamples(0.040f, v.sampleHz));
    mix += formantOsc(*ph) * env;
  }
  return mix * 0.62f;
}

inline float renderConfusedWarble(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  float car = 380.0f + 140.0f * u;
  if (u > 0.62f) {
    car += 90.0f * smoothstep01((u - 0.62f) / 0.38f);
  }
  car *= v.pitchScale;
  const float modHz = (7.0f + 6.0f * u) * v.pitchScale;
  const float index = 1.4f + 2.2f * u;
  advancePhase(v.modPh, modHz, v.dt);
  advancePhase(v.ph0, car, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.016f, v.sampleHz),
                          msToSamples(0.055f, v.sampleHz));
  const float body = fmOsc(v.ph0, v.modPh, index);
  const float warm = 0.22f * formantOsc(v.ph0);
  return (body + warm) * env * 0.74f;
}

inline float renderDizzySwirl(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  advancePhase(v.lfoPh, 6.5f + 3.5f * u, v.dt);
  const float wobble = lutSin(v.lfoPh);
  const float base = expGlide(720.0f, 280.0f, u);
  const float hz = (base + (70.0f + 90.0f * u) * wobble) * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  advancePhase(v.ph1, hz * 1.5f, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.018f, v.sampleHz),
                          msToSamples(0.080f, v.sampleHz));
  const float am = 0.72f + 0.28f * lutSin(v.lfoPh + 0.25f);
  return (0.70f * formantOsc(v.ph0) + 0.22f * whistleOsc(v.ph1)) * env * am * 0.78f;
}

inline float renderAngryGrumble(RoboVoice &v) {
  const float sec = static_cast<float>(v.t) * v.dt;
  float gate = 0.0f;
  float local = 0.0f;
  float span = 0.18f;
  if (sec < 0.18f) {
    gate = 1.0f;
    local = sec;
    span = 0.18f;
  } else if (sec >= 0.22f) {
    gate = 1.0f;
    local = sec - 0.22f;
    span = 0.20f;
  }
  if (gate <= 0.0f) {
    return 0.0f;
  }
  const float u = clampf(local / span, 0.0f, 1.0f);
  advancePhase(v.lfoPh, 18.0f, v.dt);
  const float growl = 180.0f + 110.0f * u + 18.0f * lutSin(v.lfoPh);
  const float hz = growl * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  const uint32_t lt = static_cast<uint32_t>(local * static_cast<float>(v.sampleHz));
  const uint32_t nd = msToSamples(span, v.sampleHz);
  const float env = envAR(lt, nd, msToSamples(0.008f, v.sampleHz),
                          msToSamples(0.035f, v.sampleHz));
  return buzzOsc(v.ph0) * env * 0.82f;
}

inline float renderScaredTrill(RoboVoice &v) {
  const float sec = static_cast<float>(v.t) * v.dt;
  float hz = 980.0f;
  float env = 0.0f;
  if (sec < 0.19f) {
    hz = 980.0f + 40.0f * (sec / 0.19f);
    env = envAR(v.t, msToSamples(0.19f, v.sampleHz),
                msToSamples(0.008f, v.sampleHz),
                msToSamples(0.030f, v.sampleHz));
  } else if (sec < 0.215f) {
    return 0.0f;
  } else {
    const float u = (sec - 0.215f) / 0.235f;
    hz = 1120.0f + 160.0f * u;
    const uint32_t t2 = v.t - msToSamples(0.215f, v.sampleHz);
    const uint32_t d2 = v.dur - msToSamples(0.215f, v.sampleHz);
    env = envAR(t2, d2, msToSamples(0.006f, v.sampleHz),
                msToSamples(0.050f, v.sampleHz));
  }
  advancePhase(v.lfoPh, 20.0f, v.dt);
  hz = (hz + 55.0f * lutSin(v.lfoPh)) * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  return whistleOsc(v.ph0) * env * 0.80f;
}

inline float renderLovePurr(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  advancePhase(v.lfoPh, 21.0f, v.dt);
  const float purrHz = (236.0f + 18.0f * lutSin(v.lfoPh * 0.25f)) * v.pitchScale;
  advancePhase(v.ph0, purrHz, v.dt);
  const float am = 0.52f + 0.48f * (0.5f + 0.5f * lutSin(v.lfoPh));
  const float purrEnv = envAR(v.t, v.dur, msToSamples(0.030f, v.sampleHz),
                              msToSamples(0.090f, v.sampleHz));
  const float purr = formantOsc(v.ph0) * am * purrEnv * 0.55f;

  const float bellOn = 0.18f;
  float bell = 0.0f;
  if (u >= bellOn) {
    const float bsec = static_cast<float>(v.t) * v.dt - bellOn;
    const float bHz = ((bsec < 0.18f) ? 1046.502f : 1318.510f) * v.pitchScale;
    advancePhase(v.ph1, bHz, v.dt);
    const uint32_t bt = static_cast<uint32_t>(bsec * static_cast<float>(v.sampleHz));
    const float benv = envBell(bt, msToSamples(0.008f, v.sampleHz),
                               msToSamples(0.34f, v.sampleHz));
    bell = whistleOsc(v.ph1) * benv * 0.42f;
  }
  return purr + bell;
}

inline float renderSleepSigh(RoboVoice &v) {
  const float u = (v.dur > 1u) ? static_cast<float>(v.t) / static_cast<float>(v.dur - 1u)
                               : 1.0f;
  const float hz = expGlide(520.0f, 220.0f, smoothstep01(u)) * v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.040f, v.sampleHz),
                          msToSamples(0.160f, v.sampleHz));
  const float breath = nextNoise(v) * 0.10f * env;
  return (0.70f * lutSin(v.ph0) + 0.12f * lutSin(v.ph0 * 2.0f) + breath) * env *
         0.62f;
}

inline float renderFreefallWhee(RoboVoice &v) {
  const float sec = static_cast<float>(v.t) * v.dt;
  float hz = 600.0f;
  if (sec < 0.18f) {
    hz = expGlide(600.0f, 1400.0f, smoothstep01(sec / 0.18f));
  } else {
    const float u = (sec - 0.18f) / 0.24f;
    hz = expGlide(1400.0f, 1100.0f, smoothstep01(u));
    advancePhase(v.lfoPh, 7.5f, v.dt);
    hz += 22.0f * lutSin(v.lfoPh);
  }
  hz *= v.pitchScale;
  advancePhase(v.ph0, hz, v.dt);
  const float env = envAR(v.t, v.dur, msToSamples(0.012f, v.sampleHz),
                          msToSamples(0.070f, v.sampleHz));
  return whistleOsc(v.ph0) * env * 0.84f;
}

inline float renderVoiceOsc(RoboVoice &v) {
  switch (v.id) {
    case SFX_BOOT:
      return renderBoot(v);
    case SFX_PICKUP:
      return renderPickup(v);
    case SFX_PUTDOWN:
      return renderPutdown(v);
    case SFX_TAP_BOOP:
      return renderTapBoop(v);
    case SFX_HAPPY_GIGGLE:
      return renderHappyGiggle(v);
    case SFX_CONFUSED_WARBLE:
      return renderConfusedWarble(v);
    case SFX_DIZZY_SWIRL:
      return renderDizzySwirl(v);
    case SFX_ANGRY_GRUMBLE:
      return renderAngryGrumble(v);
    case SFX_SCARED_TRILL:
      return renderScaredTrill(v);
    case SFX_LOVE_PURR:
      return renderLovePurr(v);
    case SFX_SLEEP_SIGH:
      return renderSleepSigh(v);
    case SFX_FREEFALL_WHEE:
      return renderFreefallWhee(v);
    default:
      return 0.0f;
  }
}

inline float renderRoboSample(RoboVoice &v) {
  if (!v.active) {
    return 0.0f;
  }
  if (v.t >= v.dur) {
    v.active = false;
    return 0.0f;
  }

  float s = renderVoiceOsc(v);
  s = sanitizeFinite(s, 0.0f);
  s = processHpf(v, s);
  s = processPresence(v, s);
  s *= v.gain;
  s = softLimit(s);

  ++v.t;
  if (v.t >= v.dur) {
    v.active = false;
  }
  return s;
}

}  // namespace roboeyes
