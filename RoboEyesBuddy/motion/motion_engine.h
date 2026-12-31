/*
  EvaPulse RoboEyesBuddy — MotionEngine.
  Owns the MPU driver and pickup classifier. Designed for Core-1 SPI-quiet
  inter-frame polling so I2C never contends with the ST7789 strip renderer.
*/
#pragma once

#include "../eyes_types.h"
#include "mpu6050_driver.h"
#include "pickup_detector.h"

#include <stdint.h>

#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace roboeyes {

class MotionEngine {
public:
  static constexpr uint32_t kSampleHz = 100;
  static constexpr uint32_t kSamplePeriodMs = 10;
  static constexpr float kSampleDtSec = 0.01f;
  static constexpr uint16_t kCalibrateSamples = 100;

  MotionEngine()
      : lastTickMs_(0)
#ifndef ARDUINO
        ,
        hostMs_(0)
#endif
  {
    snapshot_ = ImuMotionState{};
    snapshot_.grav_z = 1.0f;
    snapshot_.total_accel_g = 1.0f;
    lastRaw_ = ImuRawSample{};
  }

  bool begin() {
    const bool online = driver_.begin();
    if (online) {
      driver_.calibrate(kCalibrateSamples);
    }

    classifier_.reset();
    snapshot_ = ImuMotionState{};
    snapshot_.grav_z = 1.0f;
    snapshot_.total_accel_g = 1.0f;
    snapshot_.imu_online = driver_.isOnline();
    lastTickMs_ = nowMs();

    // Prime lastRaw_ / snapshot_ so boot IMU telemetry has live accel/gyro/temp.
    pollQuiet();
    return online;
  }

  // Core-1 SPI-idle window: one IMU sample + classifier tick.
  void pollQuiet() {
    ImuRawSample raw;
    const bool ok = driver_.readSample(raw);
    if (!ok || !raw.valid) {
      raw = lastRaw_;
      raw.valid = false;
      raw.timestamp_ms = nowMs();
    } else {
      lastRaw_ = raw;
    }

    uint32_t now = raw.timestamp_ms != 0 ? raw.timestamp_ms : nowMs();
#ifndef ARDUINO
    hostMs_ += kSamplePeriodMs;
    now = hostMs_;
    raw.timestamp_ms = now;
#endif
    float dt = kSampleDtSec;
    if (lastTickMs_ != 0 && now > lastTickMs_) {
      dt = static_cast<float>(now - lastTickMs_) * 0.001f;
    }
    lastTickMs_ = now;

    if (ok && raw.valid) {
      lastRaw_ = raw;
    }

    classifier_.update(raw, dt);
    snapshot_ = classifier_.state();
    snapshot_.imu_online = driver_.isOnline() && ok && raw.valid;
  }

  void recalibrate() {
    if (driver_.isOnline()) {
      driver_.calibrate(kCalibrateSamples);
    }
    classifier_.reset();
    snapshot_.event = EVT_NONE;
    snapshot_.event_intensity = 0.0f;
    snapshot_.hand_held = false;
    snapshot_.held_ms = 0;
  }

  void injectEvent(MotionEvent event, float intensity) {
    classifier_.injectEvent(event, intensity);
    snapshot_ = classifier_.state();
    snapshot_.imu_online = driver_.isOnline();
  }

  const ImuMotionState &state() const { return snapshot_; }
  const ImuRawSample &lastRaw() const { return lastRaw_; }

  Mpu6050Driver &driver() { return driver_; }
  const Mpu6050Driver &driver() const { return driver_; }
  PickupMotionClassifier &classifier() { return classifier_; }
  const PickupMotionClassifier &classifier() const { return classifier_; }

  bool imuOnline() const { return driver_.isOnline(); }

private:
  static uint32_t nowMs() {
#ifdef ARDUINO
    return millis();
#else
    return 0;
#endif
  }

  Mpu6050Driver driver_;
  PickupMotionClassifier classifier_;
  ImuMotionState snapshot_;
  ImuRawSample lastRaw_;
  uint32_t lastTickMs_;
#ifndef ARDUINO
  uint32_t hostMs_;
#endif
};

}  // namespace roboeyes
