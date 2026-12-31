/*
  EvaPulse TotoroBuddy — host/firmware audio diagnostics.
  Block RMS / peak / DC / zero-crossing / clip analysis plus a clean
  C5-E5-G5-C6 speaker-check cadence. Zero heap, portable C++17.
*/
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <math.h>

#include "../board_pins.h"
#include "synth_osc.h"

namespace totoro {

struct AudioSignalStats {
  float rms;
  float peak;
  float dcOffset;
  float zeroCrossRate;
  uint32_t clipCount;
  uint32_t samples;
};

class AudioDiagnostics {
public:
  static constexpr float kC5Hz = 523.25f;
  static constexpr float kE5Hz = 659.25f;
  static constexpr float kG5Hz = 783.99f;
  static constexpr float kC6Hz = 1046.50f;
  static constexpr float kDefaultClipAbs = 0.99f;

  AudioDiagnostics() { reset((uint32_t)AUDIO_SAMPLE_HZ); }

  void reset(uint32_t sampleHz = AUDIO_SAMPLE_HZ) {
    sampleHz_ = sampleHz ? sampleHz : (uint32_t)AUDIO_SAMPLE_HZ;
    stopCadence();
    last_.rms = 0.0f;
    last_.peak = 0.0f;
    last_.dcOffset = 0.0f;
    last_.zeroCrossRate = 0.0f;
    last_.clipCount = 0;
    last_.samples = 0;
  }

  static AudioSignalStats analyzeBlock(const float *samples, size_t count,
                                       float clipAbs = kDefaultClipAbs) {
    AudioSignalStats s;
    s.rms = 0.0f;
    s.peak = 0.0f;
    s.dcOffset = 0.0f;
    s.zeroCrossRate = 0.0f;
    s.clipCount = 0;
    s.samples = 0;
    if (samples == nullptr || count == 0) return s;
    if (!(clipAbs > 0.0f) || clipAbs != clipAbs) clipAbs = kDefaultClipAbs;

    double sum = 0.0;
    double sumSq = 0.0;
    float peak = 0.0f;
    uint32_t clips = 0;
    uint32_t crossings = 0;
    float prev = samples[0];
    if (prev != prev) prev = 0.0f;

    for (size_t i = 0; i < count; ++i) {
      float x = samples[i];
      if (x != x) x = 0.0f;
      const float a = dspAbs(x);
      if (a > peak) peak = a;
      if (a >= clipAbs) ++clips;
      sum += (double)x;
      sumSq += (double)x * (double)x;
      if (i > 0) {
        const bool prevNeg = prev < 0.0f;
        const bool curNeg = x < 0.0f;
        if (prevNeg != curNeg) ++crossings;
      }
      prev = x;
    }

    const double n = (double)count;
    s.samples = (uint32_t)count;
    s.dcOffset = (float)(sum / n);
    s.rms = (float)sqrt(sumSq / n);
    s.peak = peak;
    s.clipCount = clips;
    s.zeroCrossRate = (count > 1) ? ((float)crossings / (float)(count - 1u)) : 0.0f;
    if (s.rms != s.rms) s.rms = 0.0f;
    if (s.dcOffset != s.dcOffset) s.dcOffset = 0.0f;
    return s;
  }

  AudioSignalStats analyze(const float *samples, size_t count,
                           float clipAbs = kDefaultClipAbs) {
    last_ = analyzeBlock(samples, count, clipAbs);
    return last_;
  }

  const AudioSignalStats &lastStats() const { return last_; }

  void startCadence(float gain = 0.42f, uint32_t sampleHz = 0) {
    if (sampleHz) sampleHz_ = sampleHz;
    if (!sampleHz_) sampleHz_ = (uint32_t)AUDIO_SAMPLE_HZ;
    if (!(gain > 0.0f) || gain != gain) gain = 0.42f;
    cadenceGain_ = dspClamp(gain, 0.0f, 1.0f);
    cadenceOn_ = true;
    toneIndex_ = 0;
    sampleInTone_ = 0;
    phase_ = 0.0f;
    gap_ = false;
    toneSamples_ = msToSamples(180);
    gapSamples_ = msToSamples(40);
  }

  void startSpeakerCheck(float gain = 0.42f) { startCadence(gain, sampleHz_); }

  void stopCadence() {
    cadenceOn_ = false;
    toneIndex_ = 0;
    sampleInTone_ = 0;
    phase_ = 0.0f;
    gap_ = false;
    cadenceGain_ = 0.0f;
    toneSamples_ = 0;
    gapSamples_ = 0;
  }

  bool cadencePlaying() const { return cadenceOn_; }
  bool isSpeakerCheckPlaying() const { return cadenceOn_; }

  float nextCadenceSample() {
    if (!cadenceOn_) return 0.0f;
    if (toneIndex_ >= 4u) {
      stopCadence();
      return 0.0f;
    }

    float y = 0.0f;
    if (!gap_) {
      const float hz = cadenceHz(toneIndex_);
      advancePhase01(phase_, hz, (float)sampleHz_);
      float env = 1.0f;
      const uint32_t fade = sampleHz_ / 200u;  // 5 ms
      if (fade > 0u && sampleInTone_ < fade) {
        env *= (float)sampleInTone_ / (float)fade;
      }
      if (fade > 0u && sampleInTone_ + fade > toneSamples_) {
        const uint32_t remain = (sampleInTone_ < toneSamples_)
                                    ? (toneSamples_ - sampleInTone_)
                                    : 0u;
        env *= (float)remain / (float)fade;
      }
      // Clean verification tone: fundamental + quiet 2nd harmonic for small speakers.
      y = (0.88f * fastSin(phase_) + 0.12f * fastSin(phase_ * 2.0f)) * env * cadenceGain_;
      ++sampleInTone_;
      if (sampleInTone_ >= toneSamples_) {
        gap_ = true;
        sampleInTone_ = 0;
        phase_ = 0.0f;
      }
    } else {
      ++sampleInTone_;
      if (sampleInTone_ >= gapSamples_) {
        gap_ = false;
        sampleInTone_ = 0;
        ++toneIndex_;
        if (toneIndex_ >= 4u) {
          stopCadence();
          return 0.0f;
        }
      }
    }

    if (y != y) y = 0.0f;
    return dspClamp(y, -1.0f, 1.0f);
  }

  float nextSpeakerCheckSample() { return nextCadenceSample(); }

private:
  static float cadenceHz(uint8_t index) {
    switch (index) {
      case 0: return kC5Hz;
      case 1: return kE5Hz;
      case 2: return kG5Hz;
      case 3: return kC6Hz;
      default: return 0.0f;
    }
  }

  uint32_t msToSamples(uint32_t ms) const {
    uint32_t n = (ms * sampleHz_ + 500u) / 1000u;
    if (n < 8u) n = 8u;
    return n;
  }

  uint32_t sampleHz_;
  AudioSignalStats last_;
  bool cadenceOn_;
  bool gap_;
  uint8_t toneIndex_;
  uint32_t sampleInTone_;
  uint32_t toneSamples_;
  uint32_t gapSamples_;
  float phase_;
  float cadenceGain_;
};

}  // namespace totoro
