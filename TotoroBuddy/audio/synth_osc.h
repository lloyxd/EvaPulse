/*
  EvaPulse TotoroBuddy — portable C++17 DSP primitives for the 22.05 kHz
  MAX98357A synth loop. Zero heap, LUT sine, click-free envelopes, cubic limiter.
  Compiles on ESP32 Arduino and on host g++ (no ARDUINO / I2S / FreeRTOS).
*/
#pragma once

#include <stdint.h>
#include <math.h>
#include <cmath>

namespace totoro {

inline float dspAbs(float x) {
  return x < 0.0f ? -x : x;
}

inline float dspClamp(float x, float lo, float hi) {
  if (x < lo) return lo;
  if (x > hi) return hi;
  return x;
}

inline float dspLerp(float a, float b, float t) {
  return a + (b - a) * t;
}

inline float wrapPhase01(float phase01) {
  // Keep the oscillator phase inside [0, 1) without a libm floor in the hot path
  // for the common case of a small positive increment.
  if (phase01 >= 1.0f || phase01 < 0.0f) {
    phase01 = phase01 - floorf(phase01);
    if (phase01 < 0.0f) phase01 += 1.0f;
  }
  return phase01;
}

inline void advancePhase01(float &phase01, float freqHz, float sampleHz) {
  if (sampleHz <= 0.0f) return;
  phase01 += freqHz / sampleHz;
  if (phase01 >= 1.0f) {
    phase01 -= (float)((int)phase01);
    if (phase01 >= 1.0f) phase01 -= 1.0f;
  } else if (phase01 < 0.0f) {
    phase01 = wrapPhase01(phase01);
  }
}

// 256-entry sine LUT with linear interpolation. Built once; audio loop is trig-free.
inline const float *sineLut257() {
  static float lut[257];
  static bool ready = false;
  if (!ready) {
    const float kTwoPi = 6.28318530717958647692f;
    for (int i = 0; i <= 256; ++i) {
      lut[i] = sinf(kTwoPi * ((float)i / 256.0f));
    }
    ready = true;
  }
  return lut;
}

inline float fastSin(float phase01) {
  const float p = wrapPhase01(phase01);
  const float x = p * 256.0f;
  int i = (int)x;
  if (i < 0) i = 0;
  if (i > 255) i = 255;
  const float frac = x - (float)i;
  const float *lut = sineLut257();
  return lut[i] + (lut[i + 1] - lut[i]) * frac;
}

inline float fastCos(float phase01) {
  return fastSin(phase01 + 0.25f);
}

inline float triWave(float phase01) {
  const float p = wrapPhase01(phase01);
  return (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
}

// Soft-clipping cubic limiter. Maps safely into [-0.95, +0.95] so the 0.5 W
// speaker and USB 5 V rail never see harsh digital clipping.
inline float softLimit(float x) {
  if (!std::isfinite(x)) return 0.0f;
  float z = x;
  if (z > 1.5f) z = 1.5f;
  if (z < -1.5f) z = -1.5f;
  // y = z - z^3 / 6.75  =>  y(±1.5) = ±1, then scale into ±0.95
  const float y = z - (z * z * z) * (1.0f / 6.75f);
  return dspClamp(y * 0.95f, -0.95f, 0.95f);
}

// Soft-clipped square / woodwind: driven sine through the cubic limiter.
inline float softSquare(float phase01) {
  return softLimit(fastSin(phase01) * 2.6f);
}

inline float woodwindWave(float phase01) {
  const float sq = softSquare(phase01);
  const float tr = triWave(phase01);
  return 0.62f * sq + 0.38f * tr;
}

// Warm ocarina: fundamental + 2nd harmonic + gentle breath noise.
inline float ocarinaWave(float phase01, float breathNoise) {
  const float fund = fastSin(phase01);
  const float h2 = fastSin(phase01 * 2.0f);
  return 0.74f * fund + 0.20f * h2 + 0.06f * breathNoise;
}

inline float bellWave(float phase01) {
  return 0.68f * fastSin(phase01)
       + 0.22f * fastSin(phase01 * 2.003f)
       + 0.10f * fastSin(phase01 * 2.76f);
}

struct XorShift32 {
  uint32_t state;

  void seed(uint32_t s) {
    state = s ? s : 0xA341316Cu;
  }

  uint32_t nextU32() {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x ? x : 0xA341316Cu;
    return state;
  }

  // Uniform in [0, 1)
  float nextUni() {
    return (float)(nextU32() >> 8) * (1.0f / 16777216.0f);
  }

  // Uniform in [-1, 1)
  float nextBi() {
    return nextUni() * 2.0f - 1.0f;
  }
};

inline float whiteNoise(XorShift32 &rng) {
  return rng.nextBi();
}

// Cheap exponential-ish decay without libm in the inner loop.
inline float fastDecay(float tSec, float rate) {
  const float x = tSec * rate;
  if (x <= 0.0f) return 1.0f;
  if (x > 12.0f) return 0.0f;
  return 1.0f / (1.0f + x + 0.5f * x * x);
}

// 1-pole resonant state-variable filter (Chamberlin). f ≈ 2*sin(pi*fc/fs).
struct ResonantSvf {
  float lp;
  float bp;
  float f;
  float q;  // damping; smaller = more resonance (typical 0.3 .. 1.4)

  void reset() {
    lp = 0.0f;
    bp = 0.0f;
  }

  void setCutoff(float cutoffHz, float sampleHz, float damping) {
    if (sampleHz < 1.0f) sampleHz = 22050.0f;
    float fc = cutoffHz;
    if (fc < 20.0f) fc = 20.0f;
    const float ny = sampleHz * 0.45f;
    if (fc > ny) fc = ny;
    // 2*sin(pi*fc/fs) ≈ 2*pi*fc/fs for modest fc
    f = 2.0f * 3.14159265f * fc / sampleHz;
    if (f > 0.95f) f = 0.95f;
    q = damping;
    if (q < 0.15f) q = 0.15f;
    if (q > 1.8f) q = 1.8f;
  }

  float process(float x, float *bpOut, float *hpOut) {
    lp += f * bp;
    const float hp = x - lp - q * bp;
    bp += f * hp;
    // Gentle sanitise against runaway resonance
    lp = dspClamp(lp, -4.0f, 4.0f);
    bp = dspClamp(bp, -4.0f, 4.0f);
    if (bpOut) *bpOut = bp;
    if (hpOut) *hpOut = hp;
    return lp;
  }

  float lowpass(float x) {
    return process(x, nullptr, nullptr);
  }

  float bandpass(float x) {
    float bpv = 0.0f;
    process(x, &bpv, nullptr);
    return bpv;
  }
};

// Classic ADSR with short linear ramps (click-free note start/end).
struct AdsrEnv {
  float attackS;
  float decayS;
  float sustain;
  float releaseS;
  float level;
  float timeS;
  float releaseFrom;
  float releaseTimeS;
  bool gate;
  bool active;

  void reset() {
    attackS = 0.008f;
    decayS = 0.040f;
    sustain = 0.70f;
    releaseS = 0.030f;
    level = 0.0f;
    timeS = 0.0f;
    releaseFrom = 0.0f;
    releaseTimeS = 0.0f;
    gate = false;
    active = false;
  }

  void start(float attack, float decay, float sus, float release) {
    attackS = attack > 0.0005f ? attack : 0.0005f;
    decayS = decay > 0.0005f ? decay : 0.0005f;
    sustain = dspClamp(sus, 0.0f, 1.0f);
    releaseS = release > 0.0005f ? release : 0.0005f;
    level = 0.0f;
    timeS = 0.0f;
    releaseFrom = 0.0f;
    releaseTimeS = 0.0f;
    gate = true;
    active = true;
  }

  void noteOff() {
    if (!gate) return;
    gate = false;
    releaseFrom = level;
    releaseTimeS = 0.0f;
  }

  float next(float dt) {
    if (!active) return 0.0f;
    if (gate) {
      timeS += dt;
      if (timeS < attackS) {
        level = timeS / attackS;
      } else if (timeS < attackS + decayS) {
        const float u = (timeS - attackS) / decayS;
        level = dspLerp(1.0f, sustain, u);
      } else {
        level = sustain;
      }
    } else {
      releaseTimeS += dt;
      const float u = releaseTimeS / releaseS;
      if (u >= 1.0f) {
        level = 0.0f;
        active = false;
      } else {
        level = releaseFrom * (1.0f - u);
      }
    }
    return level;
  }
};

// Smooth exponential attack-decay envelope. Attack rises toward 1, then decays.
struct ExpAdEnv {
  float value;
  float attackCoef;
  float decayCoef;
  float attackTarget;
  bool attacking;
  bool active;

  void reset() {
    value = 0.0f;
    attackCoef = 0.0f;
    decayCoef = 0.0f;
    attackTarget = 1.0f;
    attacking = false;
    active = false;
  }

  static float coefFromTime(float seconds, float sampleHz) {
    if (sampleHz < 1.0f) sampleHz = 22050.0f;
    if (seconds < 0.0004f) seconds = 0.0004f;
    // One-pole coefficient so the envelope reaches ~63% in `seconds`.
    const float n = seconds * sampleHz;
    return 1.0f - (1.0f / (1.0f + n * 0.35f));
  }

  void trigger(float attackSec, float decaySec, float sampleHz, float peak) {
    attackCoef = coefFromTime(attackSec, sampleHz);
    decayCoef = coefFromTime(decaySec, sampleHz);
    attackTarget = peak;
    value = 0.0f;
    attacking = true;
    active = true;
  }

  float next() {
    if (!active) return 0.0f;
    if (attacking) {
      value += (attackTarget - value) * (1.0f - attackCoef);
      if (value >= attackTarget * 0.98f) {
        value = attackTarget;
        attacking = false;
      }
    } else {
      value *= decayCoef;
      if (value < 0.0004f) {
        value = 0.0f;
        active = false;
      }
    }
    return value;
  }
};

}  // namespace totoro
