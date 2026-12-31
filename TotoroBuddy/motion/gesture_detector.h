/*
  EvaPulse TotoroBuddy — portable ultra-low-latency gesture detector (C++17).
*/
#pragma once

#include "../app_types.h"
#include "motion_profiles.h"

#include <math.h>
#include <stdint.h>

namespace totoro {

class GestureDetector {
public:
  static constexpr uint32_t kTapMinGapMs = 80;
  static constexpr uint32_t kTapMaxGapMs = 360;
  static constexpr uint32_t kTapDebounceMs = 45;
  static constexpr uint32_t kFreefallHoldMs = 65;
  static constexpr uint32_t kSpinHoldMs = 70;
  static constexpr uint32_t kTiltRetriggerMs = 900;
  static constexpr uint32_t kShakeHardCooldownMs = 320;
  static constexpr uint32_t kShakeMildCooldownMs = 260;
  static constexpr uint32_t kRockCooldownMs = 700;
  static constexpr uint32_t kSpinCooldownMs = 400;
  static constexpr uint32_t kFreefallCooldownMs = 500;
  static constexpr uint32_t kFlipCooldownMs = 600;
  static constexpr uint32_t kStillSleepMs = 22000;
  static constexpr uint32_t kOscWindowMs = 220;

  GestureDetector() { reset(); }

  void reset() {
    seq_ = 0;
    lastGesture_ = GESTURE_NONE;
    lastIntensity_ = 0.0f;
    for (uint8_t i = 0; i < GESTURE_COUNT; ++i) {
      counts_[i] = 0;
    }

    lastTapMs_ = 0;
    lastKnockMs_ = 0;
    knockArmed_ = true;

    freefallMs_ = 0;
    freefallLatched_ = false;
    lastFreefallMs_ = 0;
    lastFreefallSampleMs_ = 0;

    wasUpsideDown_ = false;
    lastFlipMs_ = 0;

    spinMs_ = 0;
    spinSign_ = 0;
    lastSpinMs_ = 0;
    lastSpinSampleMs_ = 0;

    tiltLeftHeld_ = false;
    tiltRightHeld_ = false;
    tiltFwdHeld_ = false;
    tiltBackHeld_ = false;
    lastTiltLeftMs_ = 0;
    lastTiltRightMs_ = 0;
    lastTiltFwdMs_ = 0;
    lastTiltBackMs_ = 0;

    lastShakeHardMs_ = 0;
    lastShakeMildMs_ = 0;
    lastRockMs_ = 0;

    oscCount_ = 0;
    oscWrite_ = 0;
    for (uint8_t i = 0; i < kOscCap; ++i) {
      oscTime_[i] = 0;
      oscSign_[i] = 0;
    }
    lastDomSign_ = 0;
    lastDomAxis_ = 0;

    rockCount_ = 0;
    rockWrite_ = 0;
    for (uint8_t i = 0; i < kRockCap; ++i) {
      rockTime_[i] = 0;
      rockSign_[i] = 0;
    }
    lastRockSign_ = 0;
    lastRockCrossMs_ = 0;

    sleepLatched_ = false;
    lastNowMs_ = 0;
  }

  void update(const MotionState &motion, float dtSec, uint32_t nowMs) {
    (void)dtSec;
    lastNowMs_ = nowMs;
    lastGesture_ = GESTURE_NONE;
    lastIntensity_ = 0.0f;

    trackOscillation(motion, nowMs);
    trackRock(motion, nowMs);

    const uint8_t crossings = countRecentOsc(nowMs);
    const uint8_t rockCrossings = countRecentRock(nowMs);

    // Priority: freefall, hard shake, taps, flip, spin, mild shake, tilt, rock, sleep.
    if (detectFreefall(motion, nowMs)) return;
    if (detectShakeHard(motion, crossings, nowMs)) return;
    if (detectTap(motion, nowMs)) return;
    if (detectFlip(motion, nowMs)) return;
    if (detectSpin(motion, nowMs)) return;
    if (detectShakeMild(motion, crossings, nowMs)) return;
    if (detectTilt(motion, nowMs)) return;
    if (detectRock(motion, rockCrossings, nowMs)) return;
    detectSleep(motion, nowMs);
  }

  void setSensitivity(SensitivityPreset p) {
    preset_ = clampSensitivity(p);
    thr_ = thresholdsFor(preset_);
  }

  SensitivityPreset sensitivity() const { return preset_; }
  const MotionThresholds &thresholds() const { return thr_; }

  MotionGesture lastGesture() const { return lastGesture_; }
  float lastIntensity() const { return lastIntensity_; }
  uint32_t gestureSeq() const { return seq_; }
  uint32_t gestureCount(MotionGesture g) const {
    if (g >= GESTURE_COUNT) return 0;
    return counts_[g];
  }

  void applyTo(MotionState &state) const {
    state.gesture = lastGesture_;
    state.gesture_intensity = lastIntensity_;
    state.gesture_seq = seq_;
  }

  // Serial / host injection: bump seq and counts as if the gesture were detected.
  void inject(MotionGesture g, float intensity) {
    if (g == GESTURE_NONE || g >= GESTURE_COUNT) {
      lastGesture_ = GESTURE_NONE;
      lastIntensity_ = 0.0f;
      return;
    }
    emit(g, clamp01(intensity));
  }

private:
  static constexpr uint8_t kOscCap = 12;
  static constexpr uint8_t kRockCap = 8;

  static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
  }

  static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
  }

  static int signf(float v, float dead) {
    if (v > dead) return 1;
    if (v < -dead) return -1;
    return 0;
  }

  static uint32_t elapsed(uint32_t now, uint32_t then) {
    return now - then;
  }

  bool cooled(uint32_t now, uint32_t last, uint32_t cooldown) const {
    return last == 0 || elapsed(now, last) >= cooldown;
  }

  void emit(MotionGesture g, float intensity) {
    lastGesture_ = g;
    lastIntensity_ = clamp01(intensity);
    ++seq_;
    if (g < GESTURE_COUNT) {
      ++counts_[g];
    }
  }

  void trackOscillation(const MotionState &m, uint32_t nowMs) {
    const float ax = fabsf(m.lin_ax);
    const float ay = fabsf(m.lin_ay);
    const float az = fabsf(m.lin_az);
    uint8_t axis = 0;
    float mag = ax;
    float signedVal = m.lin_ax;
    if (ay > mag) {
      axis = 1;
      mag = ay;
      signedVal = m.lin_ay;
    }
    if (az > mag) {
      axis = 2;
      mag = az;
      signedVal = m.lin_az;
    }
    (void)axis;
    const int s = signf(signedVal, 0.12f);
    if (s != 0 && lastDomSign_ != 0 && s != lastDomSign_ && mag > 0.18f) {
      oscTime_[oscWrite_] = nowMs;
      oscSign_[oscWrite_] = static_cast<int8_t>(s);
      oscWrite_ = static_cast<uint8_t>((oscWrite_ + 1) % kOscCap);
      if (oscCount_ < kOscCap) ++oscCount_;
    }
    if (s != 0) {
      lastDomSign_ = static_cast<int8_t>(s);
      lastDomAxis_ = axis;
    }
  }

  uint8_t countRecentOsc(uint32_t nowMs) const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < oscCount_; ++i) {
      if (elapsed(nowMs, oscTime_[i]) <= kOscWindowMs) {
        ++n;
      }
    }
    return n;
  }

  void resetRockTracking() {
    rockCount_ = 0;
    rockWrite_ = 0;
    for (uint8_t i = 0; i < kRockCap; ++i) {
      rockTime_[i] = 0;
      rockSign_[i] = 0;
    }
    lastRockSign_ = 0;
    lastRockCrossMs_ = 0;
  }

  void trackRock(const MotionState &m, uint32_t nowMs) {
    const bool violent = (m.lin_mag > 0.65f || m.jerk_g_per_s > 15.0f);
    const bool timedOut = (lastRockCrossMs_ != 0) && (elapsed(nowMs, lastRockCrossMs_) > 1800);
    if (violent || timedOut) {
      resetRockTracking();
      if (violent) {
        return;
      }
    }

    const float tilt = (fabsf(m.tilt_x_norm) >= fabsf(m.tilt_y_norm)) ? m.tilt_x_norm : m.tilt_y_norm;
    int s = 0;
    if (tilt >= 0.12f) {
      s = 1;
    } else if (tilt <= -0.12f) {
      s = -1;
    }

    // Keep lastRockSign_ across zero crossings so a smooth sway can reverse.
    if (s != 0) {
      if (lastRockSign_ != 0 && s != lastRockSign_) {
        const bool withinWindow = (lastRockCrossMs_ == 0) || (elapsed(nowMs, lastRockCrossMs_) <= 1400);
        if (withinWindow) {
          rockTime_[rockWrite_] = nowMs;
          rockSign_[rockWrite_] = static_cast<int8_t>(s);
          rockWrite_ = static_cast<uint8_t>((rockWrite_ + 1) % kRockCap);
          if (rockCount_ < kRockCap) ++rockCount_;
        }
        lastRockCrossMs_ = nowMs;
      } else if (lastRockSign_ == 0) {
        lastRockCrossMs_ = nowMs;
      }
      lastRockSign_ = static_cast<int8_t>(s);
    }
  }

  uint8_t countRecentRock(uint32_t nowMs) const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < rockCount_; ++i) {
      if (elapsed(nowMs, rockTime_[i]) <= 1400) {
        ++n;
      }
    }
    return n;
  }

  bool detectFreefall(const MotionState &m, uint32_t nowMs) {
    if (m.total_accel_g < thr_.freefallG) {
      const uint32_t add = 5;  // detector is ticked near 200 Hz; also works if nowMs jumps
      if (lastNowMs_ != 0 && nowMs > lastFreefallSampleMs_) {
        const uint32_t dt = elapsed(nowMs, lastFreefallSampleMs_);
        freefallMs_ += (dt == 0 || dt > 40) ? add : dt;
      } else {
        freefallMs_ += add;
      }
      lastFreefallSampleMs_ = nowMs;
      if (freefallMs_ >= kFreefallHoldMs && !freefallLatched_ && cooled(nowMs, lastFreefallMs_, kFreefallCooldownMs)) {
        freefallLatched_ = true;
        lastFreefallMs_ = nowMs;
        const float span = thr_.freefallG > 1.0e-6f ? thr_.freefallG : 1.0e-6f;
        const float intensity = clampf((thr_.freefallG - m.total_accel_g) / span, 0.45f, 1.0f);
        emit(GESTURE_FREEFALL, intensity);
        return true;
      }
    } else {
      freefallMs_ = 0;
      freefallLatched_ = false;
      lastFreefallSampleMs_ = nowMs;
    }
    return false;
  }

  bool detectShakeHard(const MotionState &m, uint8_t crossings, uint32_t nowMs) {
    const bool magHit = m.lin_mag > thr_.shakeHardLinG;
    const bool energyHit = m.shake_energy > 0.72f;
    const bool jerkOsc = (m.jerk_g_per_s > 22.0f && crossings >= 2);
    if (!(magHit || energyHit || jerkOsc)) {
      return false;
    }
    if (!cooled(nowMs, lastShakeHardMs_, kShakeHardCooldownMs)) {
      return false;
    }
    lastShakeHardMs_ = nowMs;
    float intensity = 0.70f + 0.30f * clampf((m.lin_mag - thr_.shakeHardLinG) / 1.20f, 0.0f, 1.0f);
    if (m.shake_energy > intensity) {
      intensity = 0.70f + 0.30f * clampf((m.shake_energy - 0.72f) / 0.28f, 0.0f, 1.0f);
    }
    emit(GESTURE_SHAKE_HARD, clampf(intensity, 0.70f, 1.0f));
    return true;
  }

  bool detectShakeMild(const MotionState &m, uint8_t crossings, uint32_t nowMs) {
    const bool magOsc = (m.lin_mag > thr_.shakeMildLinG && crossings >= 1);
    const bool energyHit = m.shake_energy > 0.32f;
    if (!(magOsc || energyHit)) {
      return false;
    }
    if (m.lin_mag < 0.28f && m.shake_energy < 0.32f) {
      return false;
    }
    if (!cooled(nowMs, lastShakeMildMs_, kShakeMildCooldownMs)) {
      return false;
    }
    if (!cooled(nowMs, lastShakeHardMs_, kShakeHardCooldownMs)) {
      return false;
    }
    lastShakeMildMs_ = nowMs;
    float intensity = 0.30f + 0.40f * clampf((m.lin_mag - thr_.shakeMildLinG) / 0.80f, 0.0f, 1.0f);
    if (m.shake_energy > 0.32f) {
      const float e = 0.30f + 0.40f * clampf((m.shake_energy - 0.32f) / 0.40f, 0.0f, 1.0f);
      if (e > intensity) intensity = e;
    }
    emit(GESTURE_SHAKE_MILD, clampf(intensity, 0.30f, 0.70f));
    return true;
  }

  bool detectTap(const MotionState &m, uint32_t nowMs) {
    const bool impulse = (m.jerk_g_per_s > thr_.tapJerkGps || m.lin_mag > thr_.tapLinG);
    const bool quiet = (m.lin_mag < 0.22f && m.jerk_g_per_s < 10.0f);
    if (quiet) {
      knockArmed_ = true;
    }

    // Ignore taps while the device is being shaken hard.
    if (m.shake_energy > 0.55f || m.lin_mag > 0.95f) {
      return false;
    }

    if (!impulse || !knockArmed_) {
      return false;
    }
    if (lastKnockMs_ != 0 && elapsed(nowMs, lastKnockMs_) < kTapDebounceMs) {
      return false;
    }

    knockArmed_ = false;
    const uint32_t gap = (lastTapMs_ == 0) ? 0xFFFFFFFFu : elapsed(nowMs, lastTapMs_);
    lastKnockMs_ = nowMs;

    const float intensity = clampf(0.35f + m.lin_mag * 0.55f + m.jerk_g_per_s / 80.0f, 0.35f, 1.0f);

    if (gap >= kTapMinGapMs && gap <= kTapMaxGapMs) {
      lastTapMs_ = 0;
      emit(GESTURE_DOUBLE_TAP, intensity);
      return true;
    }

    lastTapMs_ = nowMs;
    emit(GESTURE_TAP, intensity);
    return true;
  }

  bool detectFlip(const MotionState &m, uint32_t nowMs) {
    const bool entered = m.upside_down && !wasUpsideDown_;
    wasUpsideDown_ = m.upside_down;
    if (!entered) {
      return false;
    }
    if (!cooled(nowMs, lastFlipMs_, kFlipCooldownMs)) {
      return false;
    }
    lastFlipMs_ = nowMs;
    emit(GESTURE_FLIP_UPSIDE_DOWN, clampf(-m.grav_z, 0.62f, 1.0f));
    return true;
  }

  bool detectSpin(const MotionState &m, uint32_t nowMs) {
    const float gz = m.gz_dps;
    const int s = signf(gz, thr_.spinDps);
    if (s == 0) {
      spinMs_ = 0;
      spinSign_ = 0;
      lastSpinSampleMs_ = nowMs;
      return false;
    }
    if (s != spinSign_) {
      spinSign_ = static_cast<int8_t>(s);
      spinMs_ = 0;
    }
    if (lastSpinSampleMs_ != 0) {
      const uint32_t dt = elapsed(nowMs, lastSpinSampleMs_);
      spinMs_ += (dt == 0 || dt > 40) ? 5 : dt;
    } else {
      spinMs_ += 5;
    }
    lastSpinSampleMs_ = nowMs;

    if (spinMs_ < kSpinHoldMs) {
      return false;
    }
    if (!cooled(nowMs, lastSpinMs_, kSpinCooldownMs)) {
      return false;
    }
    lastSpinMs_ = nowMs;
    spinMs_ = 0;
    const float intensity = clampf(fabsf(gz) / 360.0f, 0.40f, 1.0f);
    emit(s > 0 ? GESTURE_SPIN_CW : GESTURE_SPIN_CCW, intensity);
    return true;
  }

  bool detectTilt(const MotionState &m, uint32_t nowMs) {
    const float trig = thr_.tiltTriggerNorm;
    const float span = (1.0f - trig) > 1.0e-6f ? (1.0f - trig) : 1.0e-6f;
    const bool left = m.tilt_x_norm < -trig;
    const bool right = m.tilt_x_norm > trig;
    const bool fwd = m.tilt_y_norm > trig;
    const bool back = m.tilt_y_norm < -trig;

    if (left) {
      const bool edge = !tiltLeftHeld_;
      const bool retrigger = tiltLeftHeld_ && cooled(nowMs, lastTiltLeftMs_, kTiltRetriggerMs);
      tiltLeftHeld_ = true;
      tiltRightHeld_ = false;
      if (edge || retrigger) {
        lastTiltLeftMs_ = nowMs;
        emit(GESTURE_TILT_LEFT, clampf((-m.tilt_x_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltLeftHeld_ = false;
    }

    if (right) {
      const bool edge = !tiltRightHeld_;
      const bool retrigger = tiltRightHeld_ && cooled(nowMs, lastTiltRightMs_, kTiltRetriggerMs);
      tiltRightHeld_ = true;
      tiltLeftHeld_ = false;
      if (edge || retrigger) {
        lastTiltRightMs_ = nowMs;
        emit(GESTURE_TILT_RIGHT, clampf((m.tilt_x_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltRightHeld_ = false;
    }

    if (fwd) {
      const bool edge = !tiltFwdHeld_;
      tiltFwdHeld_ = true;
      tiltBackHeld_ = false;
      if (edge) {
        lastTiltFwdMs_ = nowMs;
        emit(GESTURE_TILT_FORWARD, clampf((m.tilt_y_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltFwdHeld_ = false;
    }

    if (back) {
      const bool edge = !tiltBackHeld_;
      tiltBackHeld_ = true;
      tiltFwdHeld_ = false;
      if (edge) {
        lastTiltBackMs_ = nowMs;
        emit(GESTURE_TILT_BACK, clampf((-m.tilt_y_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltBackHeld_ = false;
    }

    return false;
  }

  bool detectRock(const MotionState &m, uint8_t rockCrossings, uint32_t nowMs) {
    if (rockCrossings < 2) {
      return false;
    }
    if (m.jerk_g_per_s > 14.0f || m.lin_mag > 0.55f || m.shake_energy > 0.40f) {
      return false;
    }
    const float amp = fabsf(m.tilt_x_norm) > fabsf(m.tilt_y_norm) ? fabsf(m.tilt_x_norm) : fabsf(m.tilt_y_norm);
    if (amp < thr_.rockMinTilt || amp > 0.55f) {
      return false;
    }
    if (!cooled(nowMs, lastRockMs_, kRockCooldownMs)) {
      return false;
    }
    lastRockMs_ = nowMs;
    emit(GESTURE_GENTLE_ROCK, clampf((amp - thr_.rockMinTilt) / 0.40f, 0.25f, 0.75f));
    return true;
  }

  bool detectSleep(const MotionState &m, uint32_t nowMs) {
    (void)nowMs;
    if (m.still_ms >= kStillSleepMs) {
      if (!sleepLatched_) {
        sleepLatched_ = true;
        emit(GESTURE_STILL_SLEEP, 1.0f);
        return true;
      }
    } else {
      sleepLatched_ = false;
    }
    return false;
  }

  uint32_t seq_;
  MotionGesture lastGesture_;
  float lastIntensity_;
  uint32_t counts_[GESTURE_COUNT];

  uint32_t lastTapMs_;
  uint32_t lastKnockMs_;
  bool knockArmed_;

  uint32_t freefallMs_;
  bool freefallLatched_;
  uint32_t lastFreefallMs_;
  uint32_t lastFreefallSampleMs_ = 0;

  bool wasUpsideDown_;
  uint32_t lastFlipMs_;

  uint32_t spinMs_;
  int8_t spinSign_;
  uint32_t lastSpinMs_;
  uint32_t lastSpinSampleMs_ = 0;

  bool tiltLeftHeld_;
  bool tiltRightHeld_;
  bool tiltFwdHeld_;
  bool tiltBackHeld_;
  uint32_t lastTiltLeftMs_;
  uint32_t lastTiltRightMs_;
  uint32_t lastTiltFwdMs_;
  uint32_t lastTiltBackMs_;

  uint32_t lastShakeHardMs_;
  uint32_t lastShakeMildMs_;
  uint32_t lastRockMs_;

  uint32_t oscTime_[kOscCap];
  int8_t oscSign_[kOscCap];
  uint8_t oscCount_;
  uint8_t oscWrite_;
  int8_t lastDomSign_;
  uint8_t lastDomAxis_;

  uint32_t rockTime_[kRockCap];
  int8_t rockSign_[kRockCap];
  uint8_t rockCount_;
  uint8_t rockWrite_;
  int8_t lastRockSign_;
  uint32_t lastRockCrossMs_ = 0;

  bool sleepLatched_;
  uint32_t lastNowMs_;

  SensitivityPreset preset_ = SENS_NORMAL;
  MotionThresholds thr_ = thresholdsFor(SENS_NORMAL);
};

}  // namespace totoro
