/*
  EvaPulse TotoroBuddy — non-blocking pentatonic celesta / ocarina music box.
  Produces one float sample per nextSample() call, rings warm bell+ocarina
  notes with click-free envelopes, and stops cleanly at phrase end.
*/
#pragma once

#include <stdint.h>

#include "../board_pins.h"
#include "synth_osc.h"

namespace totoro {

enum MelodyId : uint8_t {
  MELODY_NONE = 0,
  MELODY_BOOT_MEADOW,
  MELODY_SEED_RITUAL,
  MELODY_RAIN_LULLABY,
  MELODY_TRIO_PARADE,
  MELODY_CELEBRATION,
  MELODY_COUNT
};

class MusicBoxSequencer {
public:
  MusicBoxSequencer() { reset((uint32_t)AUDIO_SAMPLE_HZ); }

  void reset(uint32_t sampleHz = AUDIO_SAMPLE_HZ) {
    sampleHz_ = sampleHz ? sampleHz : (uint32_t)AUDIO_SAMPLE_HZ;
    rng_.seed(0xC31E57A1u);
    stop();
  }

  void start(MelodyId id, float gain = 0.45f) {
    if (id <= MELODY_NONE || id >= MELODY_COUNT) {
      stop();
      return;
    }
    if (!(gain > 0.0f) || gain != gain) gain = 0.45f;
    gain_ = dspClamp(gain, 0.0f, 1.0f);
    melody_ = id;
    playing_ = true;
    step_ = 0;
    sampleInStep_ = 0;
    tailSamples_ = 0;
    loadMelody(id);
    clearVoices();
    triggerCurrentStep();
  }

  void stop() {
    playing_ = false;
    melody_ = MELODY_NONE;
    gain_ = 0.0f;
    step_ = 0;
    stepCount_ = 0;
    sampleInStep_ = 0;
    stepSamples_ = 0;
    tailSamples_ = 0;
    steps_ = nullptr;
    clearVoices();
  }

  bool isPlaying() const { return playing_; }

  MelodyId currentMelody() const { return playing_ ? melody_ : MELODY_NONE; }

  float nextSample() {
    if (!playing_) return 0.0f;

    if (step_ < stepCount_) {
      if (sampleInStep_ >= stepSamples_) {
        ++step_;
        sampleInStep_ = 0;
        if (step_ < stepCount_) {
          triggerCurrentStep();
        } else {
          // Phrase body finished: keep ringing until voices decay, then stop.
          tailSamples_ = sampleHz_;  // 1 s safety cap
          if (tailSamples_ < 32u) tailSamples_ = 32u;
        }
      }
    }

    float mix = 0.0f;
    bool anyVoice = false;
    const float sr = (float)sampleHz_;
    for (int i = 0; i < kVoices; ++i) {
      BoxVoice &v = voices_[i];
      if (!v.active) continue;
      if (v.ageSec >= v.lifeSec) {
        v.active = false;
        continue;
      }
      anyVoice = true;

      const float env = voiceEnvelope(v);
      advancePhase01(v.phase, v.hz, sr);
      advancePhase01(v.phaseHi, v.hz * 2.003f, sr);
      const float breath = rng_.nextBi() * 0.22f;
      const float bell = bellWave(v.phase);
      const float oca = ocarinaWave(v.phase, breath);
      const float shimmer = 0.08f * fastSin(v.phaseHi);
      mix += env * (0.54f * bell + 0.38f * oca + shimmer);
      v.ageSec += 1.0f / sr;
    }

    mix *= gain_;
    if (mix != mix) mix = 0.0f;
    mix = dspClamp(mix, -1.0f, 1.0f);

    if (step_ < stepCount_) {
      ++sampleInStep_;
    } else {
      if (tailSamples_ > 0u) --tailSamples_;
      if (!anyVoice || tailSamples_ == 0u) {
        stop();
      }
    }
    return mix;
  }

private:
  static constexpr int kVoices = 2;

  struct MelodyStep {
    float hz;       // 0 = rest
    uint16_t ms;
  };

  struct BoxVoice {
    bool active;
    float hz;
    float phase;
    float phaseHi;
    float ageSec;
    float attackSec;
    float decayRate;
    float lifeSec;
  };

  // C-major pentatonic: C D E G A (and octaves). Original meadow phrases.
  static const MelodyStep *melodySteps(MelodyId id, uint8_t *countOut) {
    static const MelodyStep kBoot[] = {
        {523.25f, 220}, {659.25f, 220}, {783.99f, 240}, {880.00f, 260},
        {783.99f, 220}, {659.25f, 220}, {587.33f, 240}, {523.25f, 420},
        {0.0f, 80},     {659.25f, 180}, {783.99f, 180}, {1046.50f, 480}};
    static const MelodyStep kSeed[] = {
        {440.00f, 200}, {523.25f, 200}, {587.33f, 220}, {523.25f, 200},
        {440.00f, 200}, {392.00f, 240}, {440.00f, 200}, {523.25f, 280},
        {0.0f, 90},     {587.33f, 200}, {523.25f, 200}, {440.00f, 360},
        {392.00f, 420}};
    static const MelodyStep kRain[] = {
        {783.99f, 340}, {659.25f, 340}, {587.33f, 360}, {523.25f, 380},
        {440.00f, 360}, {392.00f, 380}, {329.63f, 400}, {261.63f, 560},
        {0.0f, 120},    {392.00f, 280}, {329.63f, 280}, {261.63f, 620}};
    static const MelodyStep kParade[] = {
        {523.25f, 140}, {523.25f, 140}, {783.99f, 140}, {783.99f, 140},
        {880.00f, 140}, {783.99f, 160}, {659.25f, 140}, {587.33f, 140},
        {523.25f, 160}, {659.25f, 140}, {783.99f, 140}, {1046.50f, 280},
        {0.0f, 60},     {880.00f, 140}, {783.99f, 140}, {659.25f, 140},
        {523.25f, 320}};
    static const MelodyStep kCelebrate[] = {
        {523.25f, 120}, {659.25f, 120}, {783.99f, 120}, {1046.50f, 220},
        {783.99f, 120}, {880.00f, 120}, {1046.50f, 240}, {0.0f, 70},
        {1046.50f, 140}, {880.00f, 140}, {783.99f, 140}, {659.25f, 140},
        {783.99f, 160}, {1046.50f, 420}};

    switch (id) {
      case MELODY_BOOT_MEADOW:
        if (countOut) *countOut = (uint8_t)(sizeof(kBoot) / sizeof(kBoot[0]));
        return kBoot;
      case MELODY_SEED_RITUAL:
        if (countOut) *countOut = (uint8_t)(sizeof(kSeed) / sizeof(kSeed[0]));
        return kSeed;
      case MELODY_RAIN_LULLABY:
        if (countOut) *countOut = (uint8_t)(sizeof(kRain) / sizeof(kRain[0]));
        return kRain;
      case MELODY_TRIO_PARADE:
        if (countOut) *countOut = (uint8_t)(sizeof(kParade) / sizeof(kParade[0]));
        return kParade;
      case MELODY_CELEBRATION:
        if (countOut) *countOut = (uint8_t)(sizeof(kCelebrate) / sizeof(kCelebrate[0]));
        return kCelebrate;
      default:
        if (countOut) *countOut = 0;
        return nullptr;
    }
  }

  void loadMelody(MelodyId id) {
    uint8_t n = 0;
    steps_ = melodySteps(id, &n);
    stepCount_ = n;
    if (steps_ == nullptr || stepCount_ == 0) {
      stop();
    }
  }

  void clearVoices() {
    for (int i = 0; i < kVoices; ++i) {
      voices_[i].active = false;
      voices_[i].hz = 0.0f;
      voices_[i].phase = 0.0f;
      voices_[i].phaseHi = 0.0f;
      voices_[i].ageSec = 0.0f;
      voices_[i].attackSec = 0.006f;
      voices_[i].decayRate = 4.5f;
      voices_[i].lifeSec = 0.0f;
    }
  }

  uint32_t msToSamples(uint16_t ms) const {
    uint32_t n = ((uint32_t)ms * sampleHz_ + 500u) / 1000u;
    if (n < 8u) n = 8u;
    return n;
  }

  void triggerCurrentStep() {
    if (steps_ == nullptr || step_ >= stepCount_) return;
    const MelodyStep &st = steps_[step_];
    stepSamples_ = msToSamples(st.ms);
    sampleInStep_ = 0;
    if (!(st.hz > 20.0f)) return;

    int slot = -1;
    float oldest = -1.0f;
    for (int i = 0; i < kVoices; ++i) {
      if (!voices_[i].active) {
        slot = i;
        break;
      }
      if (voices_[i].ageSec > oldest) {
        oldest = voices_[i].ageSec;
        slot = i;
      }
    }
    if (slot < 0) slot = 0;

    BoxVoice &v = voices_[slot];
    v.active = true;
    v.hz = st.hz;
    v.phase = 0.0f;
    v.phaseHi = 0.0f;
    v.ageSec = 0.0f;
    v.attackSec = (st.hz > 900.0f) ? 0.0045f : 0.0075f;
    v.decayRate = (st.hz > 900.0f) ? 5.6f : 3.8f;
    v.lifeSec = (float)st.ms * 0.001f + 0.18f;
  }

  static float voiceEnvelope(const BoxVoice &v) {
    if (!v.active) return 0.0f;
    if (v.ageSec >= v.lifeSec) return 0.0f;
    float env;
    if (v.ageSec < v.attackSec) {
      env = v.ageSec / v.attackSec;
    } else {
      env = fastDecay(v.ageSec - v.attackSec, v.decayRate);
    }
    const float remain = v.lifeSec - v.ageSec;
    if (remain < 0.012f) env *= remain / 0.012f;
    return env;
  }

  uint32_t sampleHz_;
  MelodyId melody_;
  bool playing_;
  float gain_;
  const MelodyStep *steps_;
  uint8_t step_;
  uint8_t stepCount_;
  uint32_t sampleInStep_;
  uint32_t stepSamples_;
  uint32_t tailSamples_;
  BoxVoice voices_[kVoices];
  XorShift32 rng_;
};

}  // namespace totoro
