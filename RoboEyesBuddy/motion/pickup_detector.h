/*
  EvaPulse RoboEyesBuddy — portable pickup / put-down / shake motion classifier.
  100% C++17: complementary gravity filter + dedicated hand-held state machine.
*/
#pragma once

#include "../eyes_types.h"

#include <cmath>
#include <math.h>
#include <stdint.h>

namespace roboeyes {

class PickupMotionClassifier {
public:
  static constexpr float kGravityTauSec = 0.040f;
  static constexpr float kTiltDeadzoneDeg = 4.0f;
  static constexpr float kStillLinMagG = 0.08f;
  static constexpr float kStillGyroDps = 8.0f;
  static constexpr float kDeskAccelVarMax = 0.0035f;
  static constexpr float kUpsideEnterZ = -0.62f;
  static constexpr float kUpsideExitZ = -0.35f;
  static constexpr float kShakeAttackSec = 0.012f;
  static constexpr float kShakeDecaySec = 0.180f;
  static constexpr float kRadToDeg = 57.29577951308232f;
  static constexpr float kDegToRad = 0.017453292519943295f;

  static constexpr uint32_t kDeskRestMs = 800;
  static constexpr uint32_t kPickupLiftMs = 60;
  static constexpr uint32_t kPickupOrientMs = 100;
  static constexpr uint32_t kPutDownStillMs = 750;
  static constexpr uint32_t kTapMinGapMs = 80;
  static constexpr uint32_t kTapMaxGapMs = 360;
  static constexpr uint32_t kTapDebounceMs = 45;
  static constexpr uint32_t kTapMaxSpikeMs = 90;
  static constexpr uint32_t kFreefallHoldMs = 60;
  static constexpr uint32_t kSpinHoldMs = 70;
  static constexpr uint32_t kTiltRetriggerMs = 900;
  static constexpr uint32_t kShakeHardCooldownMs = 280;
  static constexpr uint32_t kShakeMildCooldownMs = 240;
  static constexpr uint32_t kRockWindowMs = 1500;
  static constexpr uint32_t kRockCooldownMs = 700;
  static constexpr uint32_t kSpinCooldownMs = 400;
  static constexpr uint32_t kFreefallCooldownMs = 500;
  static constexpr uint32_t kFlipCooldownMs = 600;
  static constexpr uint32_t kPickupCooldownMs = 400;
  static constexpr uint32_t kPutDownCooldownMs = 400;
  static constexpr uint32_t kStillSleepMs = 20000;
  static constexpr uint32_t kOscWindowMs = 220;

  static constexpr float kPickupLinAzG = 0.16f;
  static constexpr float kPickupTotalG = 1.15f;
  static constexpr float kPickupTiltDeg = 12.0f;
  static constexpr float kPickupGyroDps = 20.0f;
  static constexpr float kPutDownLinG = 0.06f;
  static constexpr float kPutDownGyroDps = 8.0f;
  static constexpr float kShakeHardLinG = 1.35f;
  static constexpr float kShakeHardEnergy = 0.70f;
  static constexpr float kShakeMildLinG = 0.52f;
  static constexpr float kShakeMildEnergy = 0.30f;
  static constexpr float kTapJerkGps = 18.0f;
  static constexpr float kFreefallG = 0.38f;
  static constexpr float kSpinDps = 140.0f;
  static constexpr float kTiltTriggerNorm = 0.22f;

  PickupMotionClassifier() { reset(); }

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
    heldMs_ = 0;
    onDesk_ = false;
    handHeld_ = false;
    restPitchDeg_ = 0.0f;
    restRollDeg_ = 0.0f;
    liftMs_ = 0;
    orientMs_ = 0;
    putDownMs_ = 0;
    lastPickupMs_ = 0;
    lastPutDownMs_ = 0;
    hostMs_ = 0;
    lastNowMs_ = 0;

    varCount_ = 0;
    varWrite_ = 0;
    varSum_ = 0.0f;
    varSumSq_ = 0.0f;
    for (uint8_t i = 0; i < kVarCap; ++i) {
      varBuf_[i] = 1.0f;
    }

    seq_ = 0;
    lastEvent_ = EVT_NONE;
    lastIntensity_ = 0.0f;

    lastTapMs_ = 0;
    lastKnockMs_ = 0;
    knockArmed_ = true;
    spikeStartMs_ = 0;
    spikeActive_ = false;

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

    rockCount_ = 0;
    rockWrite_ = 0;
    for (uint8_t i = 0; i < kRockCap; ++i) {
      rockTime_[i] = 0;
      rockSign_[i] = 0;
    }
    lastRockSign_ = 0;
    lastRockCrossMs_ = 0;

    sleepLatched_ = false;

    state_ = ImuMotionState{};
    state_.grav_z = 1.0f;
    state_.total_accel_g = 1.0f;
  }

  void update(const ImuRawSample &raw, float dtSec) {
    if (!std::isfinite(dtSec) || dtSec <= 0.0f) {
      dtSec = 0.010f;
    }
    if (dtSec < 0.0005f) {
      dtSec = 0.0005f;
    }
    if (dtSec > 0.050f) {
      dtSec = 0.050f;
    }

    uint32_t nowMs = raw.timestamp_ms;
    if (nowMs == 0) {
      hostMs_ += static_cast<uint32_t>(dtSec * 1000.0f + 0.5f);
      nowMs = hostMs_;
    } else {
      hostMs_ = nowMs;
    }
    lastNowMs_ = nowMs;

    lastEvent_ = EVT_NONE;
    lastIntensity_ = 0.0f;
    state_.event = EVT_NONE;
    state_.event_intensity = 0.0f;

    filterSample(raw, dtSec);
    updateDeskHold(dtSec, nowMs);
    detectEvents(dtSec, nowMs);
    publishHoldFlags();
  }

  const ImuMotionState &state() const { return state_; }

  void injectEvent(MotionEvent e, float intensity) {
    if (e == EVT_NONE || e >= EVT_COUNT) {
      lastEvent_ = EVT_NONE;
      lastIntensity_ = 0.0f;
      state_.event = EVT_NONE;
      state_.event_intensity = 0.0f;
      return;
    }
    if (e == EVT_PICKED_UP) {
      handHeld_ = true;
      onDesk_ = false;
      heldMs_ = 0;
      stillMs_ = 0;
    } else if (e == EVT_PUT_DOWN) {
      handHeld_ = false;
      heldMs_ = 0;
    }
    emit(e, clamp01(intensity));
    publishHoldFlags();
  }

  MotionEvent lastEvent() const { return lastEvent_; }
  float lastIntensity() const { return lastIntensity_; }
  uint32_t eventSeq() const { return seq_; }
  bool onDesk() const { return onDesk_; }
  bool handHeld() const { return handHeld_; }

private:
  static constexpr uint8_t kOscCap = 12;
  static constexpr uint8_t kRockCap = 8;
  static constexpr uint8_t kVarCap = 16;

  static float clamp01(float v) {
    if (v < 0.0f) {
      return 0.0f;
    }
    if (v > 1.0f) {
      return 1.0f;
    }
    return v;
  }

  static float clampf(float v, float lo, float hi) {
    if (v < lo) {
      return lo;
    }
    if (v > hi) {
      return hi;
    }
    return v;
  }

  static int signf(float v, float dead) {
    if (v > dead) {
      return 1;
    }
    if (v < -dead) {
      return -1;
    }
    return 0;
  }

  static uint32_t elapsed(uint32_t now, uint32_t then) { return now - then; }

  static uint32_t dtMsOf(float dtSec) {
    const uint32_t ms = static_cast<uint32_t>(dtSec * 1000.0f + 0.5f);
    return ms == 0 ? 1u : ms;
  }

  static float wrapDeg(float d) {
    while (d > 180.0f) {
      d -= 360.0f;
    }
    while (d < -180.0f) {
      d += 360.0f;
    }
    return d;
  }

  static void normalize3(float &x, float &y, float &z) {
    const float mag = sqrtf(x * x + y * y + z * z);
    if (mag > 1.0e-6f && std::isfinite(mag)) {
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
    if (t > 1.0f) {
      t = 1.0f;
    }
    const float smooth = t * t * (3.0f - 2.0f * t);
    const float shaped = 0.70f * t + 0.30f * smooth;
    return deg < 0.0f ? -shaped : shaped;
  }

  bool cooled(uint32_t now, uint32_t last, uint32_t cooldown) const {
    return last == 0 || elapsed(now, last) >= cooldown;
  }

  void emit(MotionEvent e, float intensity) {
    lastEvent_ = e;
    lastIntensity_ = clamp01(intensity);
    ++seq_;
    state_.event = e;
    state_.event_intensity = lastIntensity_;
    state_.event_seq = seq_;
  }

  void filterSample(const ImuRawSample &raw, float dtSec) {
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

    float total = sqrtf(ax * ax + ay * ay + az * az);
    if (!std::isfinite(total)) {
      decayInvalidSample(dtSec);
      return;
    }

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

    // Instant inversion: complementary blend + normalize cannot cross hemispheres
    // when gyro is near zero, so snap gravity onto a trusted opposite accel.
    const float gravDotAcc = gravX_ * accX + gravY_ * accY + gravZ_ * accZ;
    if (accelTrusted && gravDotAcc < -0.15f) {
      gravX_ = accX;
      gravY_ = accY;
      gravZ_ = accZ;
      predX = accX;
      predY = accY;
      predZ = accZ;
    }

    float tau = kGravityTauSec;
    const float linGuess = fabsf(total - 1.0f);
    if (linGuess > 0.25f) {
      tau = 0.090f;
    }
    const float alpha = expf(-dtSec / tau);
    gravX_ = alpha * predX + (1.0f - alpha) * accX;
    gravY_ = alpha * predY + (1.0f - alpha) * accY;
    gravZ_ = alpha * predZ + (1.0f - alpha) * accZ;
    normalize3(gravX_, gravY_, gravZ_);

    const float linAx = ax - gravX_;
    const float linAy = ay - gravY_;
    const float linAz = az - gravZ_;
    float linMag = sqrtf(linAx * linAx + linAy * linAy + linAz * linAz);
    if (!std::isfinite(linMag)) {
      linMag = 0.0f;
    }

    const float dAx = ax - prevAx_;
    const float dAy = ay - prevAy_;
    const float dAz = az - prevAz_;
    float jerk = sqrtf(dAx * dAx + dAy * dAy + dAz * dAz) / dtSec;
    if (!std::isfinite(jerk)) {
      jerk = 0.0f;
    }
    prevAx_ = ax;
    prevAy_ = ay;
    prevAz_ = az;

    float pitchDeg = atan2f(gravY_, sqrtf(gravX_ * gravX_ + gravZ_ * gravZ_)) * kRadToDeg;
    float rollDeg = atan2f(gravX_, gravZ_) * kRadToDeg;
    if (!std::isfinite(pitchDeg)) {
      pitchDeg = 0.0f;
    }
    if (!std::isfinite(rollDeg)) {
      rollDeg = 0.0f;
    }
    const float tiltX = tiltCurve(rollDeg);
    const float tiltY = tiltCurve(pitchDeg);

    float target = linMag / 1.55f;
    if (target > 1.0f) {
      target = 1.0f;
    }
    if (jerk > 12.0f) {
      target += (jerk - 12.0f) / 40.0f;
      if (target > 1.0f) {
        target = 1.0f;
      }
    }
    if (target > shakeEnergy_) {
      const float attack = 1.0f - expf(-dtSec / kShakeAttackSec);
      shakeEnergy_ += attack * (target - shakeEnergy_);
    } else {
      shakeEnergy_ *= expf(-dtSec / kShakeDecaySec);
    }
    if (shakeEnergy_ < 0.0005f) {
      shakeEnergy_ = 0.0f;
    }
    if (shakeEnergy_ > 1.0f) {
      shakeEnergy_ = 1.0f;
    }

    if (!upsideDown_) {
      if (gravZ_ < kUpsideEnterZ) {
        upsideDown_ = true;
      }
    } else if (gravZ_ > kUpsideExitZ) {
      upsideDown_ = false;
    }

    pushAccelVar(total);
    const float gyroMag = sqrtf(gx * gx + gy * gy + gz * gz);
    const bool stillNow = raw.valid && linMag < kStillLinMagG && gyroMag < kStillGyroDps &&
                          accelVariance() <= kDeskAccelVarMax;
    if (stillNow) {
      stillMs_ += dtMsOf(dtSec);
    } else {
      stillMs_ = 0;
    }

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
    sanitizePublishedState();
  }

  void decayInvalidSample(float dtSec) {
    const float decay = expf(-dtSec / kShakeDecaySec);
    shakeEnergy_ *= decay;
    if (shakeEnergy_ < 0.0005f) {
      shakeEnergy_ = 0.0f;
    }
    if (shakeEnergy_ > 1.0f) {
      shakeEnergy_ = 1.0f;
    }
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
    if (state_.jerk_g_per_s < 0.0005f) {
      state_.jerk_g_per_s = 0.0f;
    }
    state_.shake_energy = shakeEnergy_;
    state_.imu_online = false;
    sanitizePublishedState();
  }

  void sanitizePublishedState() {
    if (!std::isfinite(state_.grav_x) || !std::isfinite(state_.grav_y) ||
        !std::isfinite(state_.grav_z) || !std::isfinite(state_.lin_ax) ||
        !std::isfinite(state_.lin_ay) || !std::isfinite(state_.lin_az) ||
        !std::isfinite(state_.lin_mag) || !std::isfinite(state_.total_accel_g) ||
        !std::isfinite(state_.jerk_g_per_s) || !std::isfinite(state_.gx_dps) ||
        !std::isfinite(state_.gy_dps) || !std::isfinite(state_.gz_dps) ||
        !std::isfinite(state_.pitch_deg) || !std::isfinite(state_.roll_deg) ||
        !std::isfinite(state_.shake_energy) || !std::isfinite(state_.tilt_x_norm) ||
        !std::isfinite(state_.tilt_y_norm)) {
      const uint32_t keptStill = stillMs_;
      const uint32_t keptHeld = heldMs_;
      const bool keptDesk = onDesk_;
      const bool keptHand = handHeld_;
      const uint32_t keptSeq = seq_;
      reset();
      stillMs_ = keptStill;
      heldMs_ = keptHeld;
      onDesk_ = keptDesk;
      handHeld_ = keptHand;
      seq_ = keptSeq;
      state_.still_ms = stillMs_;
      state_.held_ms = heldMs_;
      state_.hand_held = handHeld_;
      state_.event_seq = seq_;
    }
  }

  void pushAccelVar(float totalG) {
    if (varCount_ == kVarCap) {
      const float old = varBuf_[varWrite_];
      varSum_ -= old;
      varSumSq_ -= old * old;
    } else {
      ++varCount_;
    }
    varBuf_[varWrite_] = totalG;
    varSum_ += totalG;
    varSumSq_ += totalG * totalG;
    varWrite_ = static_cast<uint8_t>((varWrite_ + 1) % kVarCap);
  }

  float accelVariance() const {
    if (varCount_ < 4) {
      return 0.0f;
    }
    const float n = static_cast<float>(varCount_);
    const float mean = varSum_ / n;
    float var = varSumSq_ / n - mean * mean;
    if (var < 0.0f) {
      var = 0.0f;
    }
    return var;
  }

  float gyroMag() const {
    return sqrtf(state_.gx_dps * state_.gx_dps + state_.gy_dps * state_.gy_dps +
                 state_.gz_dps * state_.gz_dps);
  }

  void updateDeskHold(float dtSec, uint32_t nowMs) {
    const uint32_t dtMs = dtMsOf(dtSec);
    const float gMag = gyroMag();

    if (!handHeld_ && stillMs_ >= kDeskRestMs) {
      if (!onDesk_) {
        restPitchDeg_ = state_.pitch_deg;
        restRollDeg_ = state_.roll_deg;
      }
      onDesk_ = true;
    }

    if (handHeld_) {
      heldMs_ += dtMs;
      const bool resting = state_.lin_mag < kPutDownLinG && gMag < kPutDownGyroDps;
      if (resting) {
        putDownMs_ += dtMs;
      } else {
        putDownMs_ = 0;
      }
      if (putDownMs_ >= kPutDownStillMs && cooled(nowMs, lastPutDownMs_, kPutDownCooldownMs)) {
        handHeld_ = false;
        heldMs_ = 0;
        putDownMs_ = 0;
        lastPutDownMs_ = nowMs;
        emit(EVT_PUT_DOWN, 0.70f);
      }
      return;
    }

    heldMs_ = 0;
    putDownMs_ = 0;

    if (!onDesk_) {
      liftMs_ = 0;
      orientMs_ = 0;
      return;
    }

    const bool verticalLift =
        (state_.lin_az > kPickupLinAzG) || (state_.total_accel_g > kPickupTotalG);
    if (verticalLift) {
      liftMs_ += dtMs;
    } else {
      liftMs_ = 0;
    }

    const float dPitch = wrapDeg(state_.pitch_deg - restPitchDeg_);
    const float dRoll = wrapDeg(state_.roll_deg - restRollDeg_);
    const float tiltDelta = sqrtf(dPitch * dPitch + dRoll * dRoll);
    const bool orientLift = (tiltDelta > kPickupTiltDeg) && (gMag > kPickupGyroDps);
    if (orientLift) {
      orientMs_ += dtMs;
    } else {
      orientMs_ = 0;
    }

    const bool lifted = (liftMs_ >= kPickupLiftMs) || (orientMs_ >= kPickupOrientMs);
    if (lifted && cooled(nowMs, lastPickupMs_, kPickupCooldownMs)) {
      handHeld_ = true;
      onDesk_ = false;
      heldMs_ = 0;
      liftMs_ = 0;
      orientMs_ = 0;
      lastPickupMs_ = nowMs;
      const float intensity =
          clampf(0.45f + state_.lin_mag * 0.40f + tiltDelta / 90.0f, 0.45f, 1.0f);
      emit(EVT_PICKED_UP, intensity);
    }
  }

  void detectEvents(float dtSec, uint32_t nowMs) {
    trackOscillation(nowMs);
    trackRock(nowMs);

    const uint8_t crossings = countRecentOsc(nowMs);
    const uint8_t rockCrossings = countRecentRock(nowMs);

    // Pickup / put-down already claimed this tick.
    if (lastEvent_ != EVT_NONE) {
      detectFlip(nowMs);  // keep hysteresis latch in sync
      return;
    }

    if (detectFreefall(dtSec, nowMs)) {
      return;
    }
    if (detectShakeHard(crossings, nowMs)) {
      return;
    }
    if (detectTap(nowMs)) {
      return;
    }
    if (detectFlip(nowMs)) {
      return;
    }
    if (detectSpin(dtSec, nowMs)) {
      return;
    }
    if (detectShakeMild(crossings, nowMs)) {
      return;
    }
    if (detectTilt(nowMs)) {
      return;
    }
    if (detectRock(rockCrossings, nowMs)) {
      return;
    }
    detectSleep();
  }

  void publishHoldFlags() {
    state_.hand_held = handHeld_;
    state_.held_ms = heldMs_;
    state_.still_ms = stillMs_;
    state_.upside_down = upsideDown_;
    if (state_.event == EVT_NONE) {
      state_.event_seq = seq_;
    }
  }

  void trackOscillation(uint32_t nowMs) {
    const float ax = fabsf(state_.lin_ax);
    const float ay = fabsf(state_.lin_ay);
    const float az = fabsf(state_.lin_az);
    float mag = ax;
    float signedVal = state_.lin_ax;
    if (ay > mag) {
      mag = ay;
      signedVal = state_.lin_ay;
    }
    if (az > mag) {
      mag = az;
      signedVal = state_.lin_az;
    }
    const int s = signf(signedVal, 0.12f);
    if (s != 0 && lastDomSign_ != 0 && s != lastDomSign_ && mag > 0.18f) {
      oscTime_[oscWrite_] = nowMs;
      oscSign_[oscWrite_] = static_cast<int8_t>(s);
      oscWrite_ = static_cast<uint8_t>((oscWrite_ + 1) % kOscCap);
      if (oscCount_ < kOscCap) {
        ++oscCount_;
      }
    }
    if (s != 0) {
      lastDomSign_ = static_cast<int8_t>(s);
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

  void trackRock(uint32_t nowMs) {
    const bool violent = (state_.lin_mag > 0.65f || state_.jerk_g_per_s > 15.0f);
    const bool timedOut =
        (lastRockCrossMs_ != 0) && (elapsed(nowMs, lastRockCrossMs_) > kRockWindowMs);
    if (violent || timedOut) {
      resetRockTracking();
      if (violent) {
        return;
      }
    }

    const float tilt = (fabsf(state_.tilt_x_norm) >= fabsf(state_.tilt_y_norm))
                           ? state_.tilt_x_norm
                           : state_.tilt_y_norm;
    int s = 0;
    if (tilt >= 0.12f) {
      s = 1;
    } else if (tilt <= -0.12f) {
      s = -1;
    }

    if (s != 0) {
      if (lastRockSign_ != 0 && s != lastRockSign_) {
        const bool withinWindow =
            (lastRockCrossMs_ == 0) || (elapsed(nowMs, lastRockCrossMs_) <= kRockWindowMs);
        if (withinWindow) {
          rockTime_[rockWrite_] = nowMs;
          rockSign_[rockWrite_] = static_cast<int8_t>(s);
          rockWrite_ = static_cast<uint8_t>((rockWrite_ + 1) % kRockCap);
          if (rockCount_ < kRockCap) {
            ++rockCount_;
          }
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
      if (elapsed(nowMs, rockTime_[i]) <= kRockWindowMs) {
        ++n;
      }
    }
    return n;
  }

  bool detectFreefall(float dtSec, uint32_t nowMs) {
    if (state_.total_accel_g < kFreefallG) {
      if (lastFreefallSampleMs_ != 0) {
        const uint32_t dt = elapsed(nowMs, lastFreefallSampleMs_);
        freefallMs_ += (dt == 0 || dt > 40) ? dtMsOf(dtSec) : dt;
      } else {
        freefallMs_ += dtMsOf(dtSec);
      }
      lastFreefallSampleMs_ = nowMs;
      if (freefallMs_ >= kFreefallHoldMs && !freefallLatched_ &&
          cooled(nowMs, lastFreefallMs_, kFreefallCooldownMs)) {
        freefallLatched_ = true;
        lastFreefallMs_ = nowMs;
        const float intensity =
            clampf((kFreefallG - state_.total_accel_g) / kFreefallG, 0.45f, 1.0f);
        emit(EVT_FREEFALL, intensity);
        return true;
      }
    } else {
      freefallMs_ = 0;
      freefallLatched_ = false;
      lastFreefallSampleMs_ = nowMs;
    }
    return false;
  }

  bool detectShakeHard(uint8_t crossings, uint32_t nowMs) {
    // Alternating motion is required so a single tap/flip impulse is not a shake.
    const bool magAlt = (state_.lin_mag > kShakeHardLinG && crossings >= 1);
    const bool energyHit = (state_.shake_energy > kShakeHardEnergy && crossings >= 1);
    if (!(magAlt || energyHit)) {
      return false;
    }
    if (!cooled(nowMs, lastShakeHardMs_, kShakeHardCooldownMs)) {
      return false;
    }
    lastShakeHardMs_ = nowMs;
    float intensity =
        0.70f + 0.30f * clampf((state_.lin_mag - kShakeHardLinG) / 1.20f, 0.0f, 1.0f);
    if (state_.shake_energy > intensity) {
      intensity = 0.70f + 0.30f * clampf((state_.shake_energy - kShakeHardEnergy) / 0.30f, 0.0f, 1.0f);
    }
    emit(EVT_SHAKE_HARD, clampf(intensity, 0.70f, 1.0f));
    return true;
  }

  bool detectShakeMild(uint8_t crossings, uint32_t nowMs) {
    const bool magAlt = (state_.lin_mag > kShakeMildLinG && crossings >= 1);
    const bool energyHit = (state_.shake_energy > kShakeMildEnergy && crossings >= 1);
    if (!(magAlt || energyHit)) {
      return false;
    }
    if (state_.lin_mag < 0.28f && state_.shake_energy < kShakeMildEnergy) {
      return false;
    }
    if (!cooled(nowMs, lastShakeMildMs_, kShakeMildCooldownMs)) {
      return false;
    }
    if (!cooled(nowMs, lastShakeHardMs_, kShakeHardCooldownMs)) {
      return false;
    }
    lastShakeMildMs_ = nowMs;
    float intensity =
        0.30f + 0.40f * clampf((state_.lin_mag - kShakeMildLinG) / 0.80f, 0.0f, 1.0f);
    if (state_.shake_energy > kShakeMildEnergy) {
      const float e =
          0.30f + 0.40f * clampf((state_.shake_energy - kShakeMildEnergy) / 0.40f, 0.0f, 1.0f);
      if (e > intensity) {
        intensity = e;
      }
    }
    emit(EVT_SHAKE_MILD, clampf(intensity, 0.30f, 0.70f));
    return true;
  }

  bool detectTap(uint32_t nowMs) {
    const bool impulse =
        (state_.jerk_g_per_s > kTapJerkGps) || (state_.lin_mag > 0.42f && state_.jerk_g_per_s > 10.0f);
    const bool quiet = (state_.lin_mag < 0.22f && state_.jerk_g_per_s < 10.0f);
    if (quiet) {
      knockArmed_ = true;
      spikeActive_ = false;
    }

    if (impulse) {
      if (!spikeActive_) {
        spikeActive_ = true;
        spikeStartMs_ = nowMs;
      } else if (elapsed(nowMs, spikeStartMs_) > kTapMaxSpikeMs) {
        // Sustained spike is a lift or shake, not a tap.
        knockArmed_ = false;
        return false;
      }
    }

    // Ignore taps only during a genuine hard shake, not a single impulse.
    if (state_.lin_mag > 1.10f) {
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

    const float intensity =
        clampf(0.35f + state_.lin_mag * 0.55f + state_.jerk_g_per_s / 80.0f, 0.35f, 1.0f);

    if (gap >= kTapMinGapMs && gap <= kTapMaxGapMs) {
      lastTapMs_ = 0;
      emit(EVT_DOUBLE_TAP, intensity);
      return true;
    }

    lastTapMs_ = nowMs;
    emit(EVT_TAP, intensity);
    return true;
  }

  bool detectFlip(uint32_t nowMs) {
    const bool entered = state_.upside_down && !wasUpsideDown_;
    wasUpsideDown_ = state_.upside_down;
    if (!entered) {
      return false;
    }
    if (!cooled(nowMs, lastFlipMs_, kFlipCooldownMs)) {
      return false;
    }
    lastFlipMs_ = nowMs;
    emit(EVT_UPSIDE_DOWN, clampf(-state_.grav_z, 0.62f, 1.0f));
    return true;
  }

  bool detectSpin(float dtSec, uint32_t nowMs) {
    const float gz = state_.gz_dps;
    const int s = signf(gz, kSpinDps);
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
      spinMs_ += (dt == 0 || dt > 40) ? dtMsOf(dtSec) : dt;
    } else {
      spinMs_ += dtMsOf(dtSec);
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
    emit(EVT_SPIN, clampf(fabsf(gz) / 360.0f, 0.40f, 1.0f));
    return true;
  }

  bool detectTilt(uint32_t nowMs) {
    const float trig = kTiltTriggerNorm;
    const float span = (1.0f - trig) > 1.0e-6f ? (1.0f - trig) : 1.0e-6f;
    const bool left = state_.tilt_x_norm < -trig;
    const bool right = state_.tilt_x_norm > trig;
    const bool fwd = state_.tilt_y_norm > trig;
    const bool back = state_.tilt_y_norm < -trig;

    if (left) {
      const bool edge = !tiltLeftHeld_;
      const bool retrigger = tiltLeftHeld_ && cooled(nowMs, lastTiltLeftMs_, kTiltRetriggerMs);
      tiltLeftHeld_ = true;
      tiltRightHeld_ = false;
      if (edge || retrigger) {
        lastTiltLeftMs_ = nowMs;
        emit(EVT_TILT_LEFT, clampf((-state_.tilt_x_norm - trig) / span, trig, 1.0f));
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
        emit(EVT_TILT_RIGHT, clampf((state_.tilt_x_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltRightHeld_ = false;
    }

    if (fwd) {
      const bool edge = !tiltFwdHeld_;
      const bool retrigger = tiltFwdHeld_ && cooled(nowMs, lastTiltFwdMs_, kTiltRetriggerMs);
      tiltFwdHeld_ = true;
      tiltBackHeld_ = false;
      if (edge || retrigger) {
        lastTiltFwdMs_ = nowMs;
        emit(EVT_TILT_FORWARD, clampf((state_.tilt_y_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltFwdHeld_ = false;
    }

    if (back) {
      const bool edge = !tiltBackHeld_;
      const bool retrigger = tiltBackHeld_ && cooled(nowMs, lastTiltBackMs_, kTiltRetriggerMs);
      tiltBackHeld_ = true;
      tiltFwdHeld_ = false;
      if (edge || retrigger) {
        lastTiltBackMs_ = nowMs;
        emit(EVT_TILT_BACK, clampf((-state_.tilt_y_norm - trig) / span, trig, 1.0f));
        return true;
      }
    } else {
      tiltBackHeld_ = false;
    }

    return false;
  }

  bool detectRock(uint8_t rockCrossings, uint32_t nowMs) {
    if (rockCrossings < 2) {
      return false;
    }
    if (state_.jerk_g_per_s > 14.0f || state_.lin_mag > 0.55f || state_.shake_energy > 0.40f) {
      return false;
    }
    const float amp = fabsf(state_.tilt_x_norm) > fabsf(state_.tilt_y_norm)
                          ? fabsf(state_.tilt_x_norm)
                          : fabsf(state_.tilt_y_norm);
    if (amp < 0.12f || amp > 0.55f) {
      return false;
    }
    if (!cooled(nowMs, lastRockMs_, kRockCooldownMs)) {
      return false;
    }
    lastRockMs_ = nowMs;
    emit(EVT_GENTLE_ROCK, clampf((amp - 0.12f) / 0.40f, 0.25f, 0.75f));
    return true;
  }

  bool detectSleep() {
    if (onDesk_ && !handHeld_ && stillMs_ >= kStillSleepMs) {
      if (!sleepLatched_) {
        sleepLatched_ = true;
        emit(EVT_STILL_SLEEP, 1.0f);
        return true;
      }
    } else {
      sleepLatched_ = false;
    }
    return false;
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
  uint32_t heldMs_;
  bool onDesk_;
  bool handHeld_;
  float restPitchDeg_;
  float restRollDeg_;
  uint32_t liftMs_;
  uint32_t orientMs_;
  uint32_t putDownMs_;
  uint32_t lastPickupMs_;
  uint32_t lastPutDownMs_;
  uint32_t hostMs_;
  uint32_t lastNowMs_;

  float varBuf_[kVarCap];
  uint8_t varCount_;
  uint8_t varWrite_;
  float varSum_;
  float varSumSq_;

  uint32_t seq_;
  MotionEvent lastEvent_;
  float lastIntensity_;

  uint32_t lastTapMs_;
  uint32_t lastKnockMs_;
  bool knockArmed_;
  uint32_t spikeStartMs_;
  bool spikeActive_;

  uint32_t freefallMs_;
  bool freefallLatched_;
  uint32_t lastFreefallMs_;
  uint32_t lastFreefallSampleMs_;

  bool wasUpsideDown_;
  uint32_t lastFlipMs_;

  uint32_t spinMs_;
  int8_t spinSign_;
  uint32_t lastSpinMs_;
  uint32_t lastSpinSampleMs_;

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

  uint32_t rockTime_[kRockCap];
  int8_t rockSign_[kRockCap];
  uint8_t rockCount_;
  uint8_t rockWrite_;
  int8_t lastRockSign_;
  uint32_t lastRockCrossMs_;

  bool sleepLatched_;
  ImuMotionState state_;
};

}  // namespace roboeyes
