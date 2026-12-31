/*
  EvaPulse TotoroBuddy — running motion session metrics (peaks, counts, streaks).
  Portable C++17. Call update() once per MotionState snapshot.
*/
#pragma once

#include "../app_types.h"

#include <math.h>
#include <stdint.h>

namespace totoro {

class MotionMetrics {
public:
  float peakAccelG;
  float peakGyroDps;
  uint32_t totalGestures;
  uint32_t shakeCount;
  uint32_t tapCount;
  uint32_t flipCount;
  uint32_t tiltCount;
  uint32_t spinCount;
  uint32_t activeMs;
  uint32_t stillMs;
  uint32_t shakeStreak;
  uint32_t longestStreak;

  MotionMetrics() { reset(); }

  void reset() {
    peakAccelG = 0.0f;
    peakGyroDps = 0.0f;
    totalGestures = 0;
    shakeCount = 0;
    tapCount = 0;
    flipCount = 0;
    tiltCount = 0;
    spinCount = 0;
    activeMs = 0;
    stillMs = 0;
    shakeStreak = 0;
    longestStreak = 0;
    lastGestureSeq_ = 0;
  }

  void update(const MotionState &ms, float dtSec) {
    if (ms.total_accel_g > peakAccelG) {
      peakAccelG = ms.total_accel_g;
    }

    const float gyroMag = sqrtf(ms.gx_dps * ms.gx_dps + ms.gy_dps * ms.gy_dps + ms.gz_dps * ms.gz_dps);
    if (gyroMag > peakGyroDps) {
      peakGyroDps = gyroMag;
    }

    if (dtSec > 0.0f) {
      const uint32_t addMs = static_cast<uint32_t>(dtSec * 1000.0f + 0.5f);
      if (ms.still_ms > 0) {
        stillMs += addMs;
      } else {
        activeMs += addMs;
      }
    }

    if (ms.gesture == GESTURE_NONE || ms.gesture_seq == lastGestureSeq_) {
      return;
    }
    lastGestureSeq_ = ms.gesture_seq;
    ++totalGestures;

    switch (ms.gesture) {
      case GESTURE_TAP:
      case GESTURE_DOUBLE_TAP:
        ++tapCount;
        shakeStreak = 0;
        break;
      case GESTURE_SHAKE_MILD:
      case GESTURE_SHAKE_HARD:
        ++shakeCount;
        ++shakeStreak;
        if (shakeStreak > longestStreak) {
          longestStreak = shakeStreak;
        }
        break;
      case GESTURE_FLIP_UPSIDE_DOWN:
        ++flipCount;
        shakeStreak = 0;
        break;
      case GESTURE_TILT_LEFT:
      case GESTURE_TILT_RIGHT:
      case GESTURE_TILT_FORWARD:
      case GESTURE_TILT_BACK:
        ++tiltCount;
        shakeStreak = 0;
        break;
      case GESTURE_SPIN_CW:
      case GESTURE_SPIN_CCW:
        ++spinCount;
        shakeStreak = 0;
        break;
      default:
        shakeStreak = 0;
        break;
    }
  }

private:
  uint32_t lastGestureSeq_;
};

}  // namespace totoro
