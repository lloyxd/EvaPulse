/*
  EvaPulse TotoroBuddy — portable IMU complementary filter (C++17, no Arduino).
  Separates gravity from linear acceleration and publishes MotionState kinematics.
*/
#pragma once

#include "../app_types.h"

#include <math.h>
#include <cmath>
#include <stdint.h>

namespace totoro {

class ImuFilter {
public:
  static constexpr float kGravityTauSec = 0.040f;     // ~40 ms gravity response
  static constexpr float kTiltDeadzoneDeg = 4.0f;
  static constexpr float kStillLinMagG = 0.08f;
  static constexpr float kStillGyroDps = 12.0f;
  static constexpr float kUpsideEnterZ = -0.62f;
  static constexpr float kUpsideExitZ = -0.35f;
  static constexpr float kShakeAttackSec = 0.012f;
  static constexpr float kShakeDecaySec = 0.180f;
  static constexpr float kRadToDeg = 57.29577951308232f;
  static constexpr float kDegToRad = 0.017453292519943295f;

  ImuFilter() { reset(); }

  void reset() {
    primed_ = false;
    gravX_ = 0.0f;
    gravY_ = 0.0f;
    gravZ_ = 1.0f;
    prevAx_ = 0.0f;
    prevAy_ = 0.0f;
    prevAz_ = 1.0f;
    shakeEnergy_ = 0.0f;
    upsideDown_ = false;
    stillMs_ = 0;
    sampleCount_ = 0;
    state_ = MotionState{};
    state_.grav_z = 1.0f;
    state_.total_accel_g = 1.0f;
  }

  void update(const ImuRawSample &raw, float dtSec) {
    if (!std::isfinite(dtSec) || dtSec <= 0.0f) {
      dtSec = 0.0005f;
    }
    if (dtSec < 0.0005f) dtSec = 0.0005f;
    if (dtSec > 0.050f) dtSec = 0.050f;

    const bool sampleFinite = std::isfinite(raw.ax_g) && std::isfinite(raw.ay_g) &&
                              std::isfinite(raw.az_g) && std::isfinite(raw.gx_dps) &&
                              std::isfinite(raw.gy_dps) && std::isfinite(raw.gz_dps);
    if (raw.valid && !sampleFinite) {
      decayInvalidSample(dtSec);
      return;
    }

    const float ax = raw.valid ? raw.ax_g : 0.0f;
    const float ay = raw.valid ? raw.ay_g : 0.0f;
    const float az = raw.valid ? raw.az_g : 1.0f;
    const float gx = raw.valid ? raw.gx_dps : 0.0f;
    const float gy = raw.valid ? raw.gy_dps : 0.0f;
    const float gz = raw.valid ? raw.gz_dps : 0.0f;

    const float total = sqrtf(ax * ax + ay * ay + az * az);

    if (!primed_) {
      if (total > 0.20f) {
        const float inv = 1.0f / total;
        gravX_ = ax * inv;
        gravY_ = ay * inv;
        gravZ_ = az * inv;
      } else {
        gravX_ = 0.0f;
        gravY_ = 0.0f;
        gravZ_ = 1.0f;
      }
      prevAx_ = ax;
      prevAy_ = ay;
      prevAz_ = az;
      primed_ = true;
    }

    // Gyro prediction: gravity rotates opposite the body rate.
    const float wx = gx * kDegToRad;
    const float wy = gy * kDegToRad;
    const float wz = gz * kDegToRad;
    float predX = gravX_ + (gravY_ * wz - gravZ_ * wy) * dtSec;
    float predY = gravY_ + (gravZ_ * wx - gravX_ * wz) * dtSec;
    float predZ = gravZ_ + (gravX_ * wy - gravY_ * wx) * dtSec;
    normalize3(predX, predY, predZ);

    float accX = ax;
    float accY = ay;
    float accZ = az;
    const bool accelTrusted = (total > 0.35f && total < 2.40f);
    if (accelTrusted) {
      const float inv = 1.0f / total;
      accX *= inv;
      accY *= inv;
      accZ *= inv;
    } else {
      accX = predX;
      accY = predY;
      accZ = predZ;
    }

    // Complementary blend. Trust gyro more during strong linear motion.
    float tau = kGravityTauSec;
    const float linGuess = fabsf(total - 1.0f);
    if (linGuess > 0.25f) {
      tau = 0.090f;
    }
    const float alpha = expf(-dtSec / tau);  // weight on gyro-predicted gravity
    gravX_ = alpha * predX + (1.0f - alpha) * accX;
    gravY_ = alpha * predY + (1.0f - alpha) * accY;
    gravZ_ = alpha * predZ + (1.0f - alpha) * accZ;
    normalize3(gravX_, gravY_, gravZ_);

    const float linAx = ax - gravX_;
    const float linAy = ay - gravY_;
    const float linAz = az - gravZ_;
    const float linMag = sqrtf(linAx * linAx + linAy * linAy + linAz * linAz);

    const float dAx = ax - prevAx_;
    const float dAy = ay - prevAy_;
    const float dAz = az - prevAz_;
    const float jerk = sqrtf(dAx * dAx + dAy * dAy + dAz * dAz) / dtSec;
    prevAx_ = ax;
    prevAy_ = ay;
    prevAz_ = az;

    const float pitchDeg = atan2f(gravY_, sqrtf(gravX_ * gravX_ + gravZ_ * gravZ_)) * kRadToDeg;
    const float rollDeg = atan2f(gravX_, gravZ_) * kRadToDeg;
    const float tiltX = tiltCurve(rollDeg);
    const float tiltY = tiltCurve(pitchDeg);

    // Exponential attack, smooth decay shake energy in [0, 1].
    float target = linMag / 1.55f;
    if (target > 1.0f) target = 1.0f;
    if (jerk > 12.0f) {
      const float jerkBoost = (jerk - 12.0f) / 40.0f;
      target += jerkBoost;
      if (target > 1.0f) target = 1.0f;
    }
    if (target > shakeEnergy_) {
      const float attack = 1.0f - expf(-dtSec / kShakeAttackSec);
      shakeEnergy_ += attack * (target - shakeEnergy_);
    } else {
      shakeEnergy_ *= expf(-dtSec / kShakeDecaySec);
    }
    if (shakeEnergy_ < 0.0005f) shakeEnergy_ = 0.0f;
    if (shakeEnergy_ > 1.0f) shakeEnergy_ = 1.0f;

    if (!upsideDown_) {
      if (gravZ_ < kUpsideEnterZ) upsideDown_ = true;
    } else {
      if (gravZ_ > kUpsideExitZ) upsideDown_ = false;
    }

    const float gyroMag = sqrtf(gx * gx + gy * gy + gz * gz);
    if (linMag < kStillLinMagG && gyroMag < kStillGyroDps) {
      const uint32_t add = static_cast<uint32_t>(dtSec * 1000.0f + 0.5f);
      stillMs_ += add;
    } else {
      stillMs_ = 0;
    }

    ++sampleCount_;

    state_.grav_x = gravX_;
    state_.grav_y = gravY_;
    state_.grav_z = gravZ_;
    state_.lin_ax = linAx;
    state_.lin_ay = linAy;
    state_.lin_az = linAz;
    state_.lin_mag = linMag;
    state_.total_accel_g = total;
    state_.jerk_g_per_s = jerk;
    state_.gx_dps = gx;
    state_.gy_dps = gy;
    state_.gz_dps = gz;
    state_.pitch_deg = pitchDeg;
    state_.roll_deg = rollDeg;
    state_.shake_energy = shakeEnergy_;
    state_.tilt_x_norm = tiltX;
    state_.tilt_y_norm = tiltY;
    state_.upside_down = upsideDown_;
    state_.imu_online = raw.valid;
    state_.still_ms = stillMs_;
    state_.sample_count = sampleCount_;
    sanitizePublishedState();
  }

  const MotionState &state() const { return state_; }

  void copyState(MotionState &out) const { out = state_; }

private:
  static bool finiteField(float v) { return std::isfinite(v); }

  void decayInvalidSample(float dtSec) {
    const float decay = expf(-dtSec / kShakeDecaySec);
    shakeEnergy_ *= decay;
    if (shakeEnergy_ < 0.0005f) shakeEnergy_ = 0.0f;
    if (shakeEnergy_ > 1.0f) shakeEnergy_ = 1.0f;

    state_.lin_ax *= decay;
    state_.lin_ay *= decay;
    state_.lin_az *= decay;
    state_.lin_mag *= decay;
    if (state_.lin_mag < 0.0005f) {
      state_.lin_ax = 0.0f;
      state_.lin_ay = 0.0f;
      state_.lin_az = 0.0f;
      state_.lin_mag = 0.0f;
    }
    state_.jerk_g_per_s *= decay;
    if (state_.jerk_g_per_s < 0.0005f) state_.jerk_g_per_s = 0.0f;
    state_.shake_energy = shakeEnergy_;
    state_.imu_online = false;
    ++sampleCount_;
    state_.sample_count = sampleCount_;
    sanitizePublishedState();
  }

  void sanitizePublishedState() {
    if (!finiteField(state_.grav_x) || !finiteField(state_.grav_y) ||
        !finiteField(state_.grav_z) || !finiteField(state_.lin_ax) ||
        !finiteField(state_.lin_ay) || !finiteField(state_.lin_az) ||
        !finiteField(state_.lin_mag) || !finiteField(state_.total_accel_g) ||
        !finiteField(state_.jerk_g_per_s) || !finiteField(state_.gx_dps) ||
        !finiteField(state_.gy_dps) || !finiteField(state_.gz_dps) ||
        !finiteField(state_.pitch_deg) || !finiteField(state_.roll_deg) ||
        !finiteField(state_.shake_energy) || !finiteField(state_.tilt_x_norm) ||
        !finiteField(state_.tilt_y_norm)) {
      const uint32_t keptCount = sampleCount_;
      const uint32_t keptStill = stillMs_;
      reset();
      sampleCount_ = keptCount;
      stillMs_ = keptStill;
      state_.sample_count = sampleCount_;
      state_.still_ms = stillMs_;
    }
  }

  static void normalize3(float &x, float &y, float &z) {
    const float mag = sqrtf(x * x + y * y + z * z);
    if (mag > 1.0e-6f) {
      const float inv = 1.0f / mag;
      x *= inv;
      y *= inv;
      z *= inv;
    } else {
      x = 0.0f;
      y = 0.0f;
      z = 1.0f;
    }
  }

  // 4° deadzone, then a curve that rises immediately without desk jitter.
  static float tiltCurve(float deg) {
    const float mag = fabsf(deg);
    if (mag <= kTiltDeadzoneDeg) {
      return 0.0f;
    }
    float t = (mag - kTiltDeadzoneDeg) / (90.0f - kTiltDeadzoneDeg);
    if (t > 1.0f) t = 1.0f;
    const float smooth = t * t * (3.0f - 2.0f * t);
    const float shaped = 0.70f * t + 0.30f * smooth;
    return deg < 0.0f ? -shaped : shaped;
  }

  bool primed_;
  float gravX_;
  float gravY_;
  float gravZ_;
  float prevAx_;
  float prevAy_;
  float prevAz_;
  float shakeEnergy_;
  bool upsideDown_;
  uint32_t stillMs_;
  uint32_t sampleCount_;
  MotionState state_;
};

}  // namespace totoro
