/*
  EvaPulse TotoroBuddy — compact 0.5 W desk-speaker EQ for the MAX98357A path.
  1-pole ~175 Hz high-pass blocks cone rattle / USB current spikes; a gentle
  ~1.2 kHz presence shelf keeps chimes, chirps, and ocarina notes intelligible.
  Zero heap, portable C++17, host- and ESP32-safe.
*/
#pragma once

#include <stdint.h>

#include "../board_pins.h"
#include "synth_osc.h"

namespace totoro {

class SmallSpeakerEq {
public:
  static constexpr float kHighpassHz = 175.0f;
  static constexpr float kPresenceHz = 1200.0f;
  static constexpr float kPresenceBoost = 0.32f;  // ~+2.4 dB above the shelf

  SmallSpeakerEq() { reset((uint32_t)AUDIO_SAMPLE_HZ); }

  void reset(uint32_t sampleHz = AUDIO_SAMPLE_HZ) {
    sampleHz_ = sampleHz ? sampleHz : (uint32_t)AUDIO_SAMPLE_HZ;
    const float sr = (float)sampleHz_;
    const float dt = 1.0f / sr;

    // 1-pole DC / sub-bass blocker: y[n] = a * (y[n-1] + x[n] - x[n-1])
    const float rcHp = 1.0f / (6.283185307179586f * kHighpassHz);
    hpAlpha_ = rcHp / (rcHp + dt);
    if (hpAlpha_ < 0.80f) hpAlpha_ = 0.80f;
    if (hpAlpha_ > 0.9995f) hpAlpha_ = 0.9995f;

    // 1-pole low-pass split for the mid-presence high shelf
    const float rcLp = 1.0f / (6.283185307179586f * kPresenceHz);
    lpAlpha_ = dt / (rcLp + dt);
    if (lpAlpha_ < 0.01f) lpAlpha_ = 0.01f;
    if (lpAlpha_ > 0.95f) lpAlpha_ = 0.95f;

    hpX_ = 0.0f;
    hpY_ = 0.0f;
    lp_ = 0.0f;
    enabled_ = true;
  }

  void setEnabled(bool en) {
    if (en != enabled_) {
      hpX_ = 0.0f;
      hpY_ = 0.0f;
      lp_ = 0.0f;
    }
    enabled_ = en;
  }

  bool enabled() const { return enabled_; }

  float process(float x) {
    if (x != x) return 0.0f;  // NaN guard
    if (x > 8.0f) x = 8.0f;
    if (x < -8.0f) x = -8.0f;

    if (!enabled_) return x;

    const float hp = hpAlpha_ * (hpY_ + x - hpX_);
    hpX_ = x;
    hpY_ = hp;

    lp_ += lpAlpha_ * (hp - lp_);
    const float high = hp - lp_;
    float y = hp + kPresenceBoost * high;

    if (y != y) {
      hpX_ = 0.0f;
      hpY_ = 0.0f;
      lp_ = 0.0f;
      return 0.0f;
    }
    return dspClamp(y, -2.0f, 2.0f);
  }

private:
  uint32_t sampleHz_;
  float hpAlpha_;
  float lpAlpha_;
  float hpX_;
  float hpY_;
  float lp_;
  bool enabled_;
};

}  // namespace totoro
