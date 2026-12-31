/*
  EvaPulse TotoroBuddy — sensitivity presets and gesture threshold tables.
  Portable C++17; SENS_NORMAL matches the live GestureDetector / ImuFilter defaults.
*/
#pragma once

#include <stdint.h>

namespace totoro {

enum SensitivityPreset : uint8_t {
  SENS_GENTLE = 0,
  SENS_NORMAL = 1,
  SENS_HYPER = 2,
  SENS_COUNT = 3
};

struct MotionThresholds {
  float tapJerkGps;
  float tapLinG;
  float shakeMildLinG;
  float shakeHardLinG;
  float tiltTriggerNorm;
  float spinDps;
  float freefallG;
  float deadzoneDeg;
  float rockMinTilt;
};

inline SensitivityPreset clampSensitivity(SensitivityPreset p) {
  if (p >= SENS_COUNT) {
    return SENS_NORMAL;
  }
  return p;
}

inline MotionThresholds thresholdsFor(SensitivityPreset p) {
  switch (clampSensitivity(p)) {
    case SENS_GENTLE:
      // Needs a firmer tap / shake / tilt before the trio reacts.
      return MotionThresholds{
          26.0f,  // tapJerkGps
          0.70f,  // tapLinG
          0.80f,  // shakeMildLinG
          1.80f,  // shakeHardLinG
          0.52f,  // tiltTriggerNorm
          200.0f, // spinDps
          0.28f,  // freefallG (lower = harder to enter freefall)
          8.0f,   // deadzoneDeg
          0.22f   // rockMinTilt
      };
    case SENS_HYPER:
      // Instant reaction to gentle taps, tilts, and shakes.
      return MotionThresholds{
          8.0f,   // tapJerkGps
          0.22f,  // tapLinG
          0.28f,  // shakeMildLinG
          0.70f,  // shakeHardLinG
          0.16f,  // tiltTriggerNorm
          70.0f,  // spinDps
          0.55f,  // freefallG (higher = easier to enter freefall)
          1.5f,   // deadzoneDeg
          0.08f   // rockMinTilt
      };
    case SENS_NORMAL:
    default:
      // Matches GestureDetector + ImuFilter constants currently in firmware.
      return MotionThresholds{
          18.0f,  // tapJerkGps
          0.48f,  // tapLinG
          0.55f,  // shakeMildLinG
          1.35f,  // shakeHardLinG
          0.38f,  // tiltTriggerNorm
          145.0f, // spinDps
          0.38f,  // freefallG
          4.0f,   // deadzoneDeg
          0.15f   // rockMinTilt
      };
  }
}

inline const char *sensitivityName(SensitivityPreset p) {
  switch (p) {
    case SENS_GENTLE:
      return "GENTLE";
    case SENS_NORMAL:
      return "NORMAL";
    case SENS_HYPER:
      return "HYPER";
    default:
      return "UNKNOWN";
  }
}

}  // namespace totoro
