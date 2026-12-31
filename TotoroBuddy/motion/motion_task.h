/*
  EvaPulse TotoroBuddy — MotionEngine: 100 Hz IMU sampling, filtering, gestures.
  FreeRTOS task helpers are compiled only when ARDUINO is defined.
*/
#pragma once

#include "../app_types.h"
#include "mpu6050_driver.h"
#include "imu_filter.h"
#include "gesture_detector.h"
#include "motion_profiles.h"
#include "axis_orientations.h"
#include "motion_metrics.h"

#include <atomic>
#include <stdint.h>

#ifdef ARDUINO
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace totoro {

class MotionEngine {
public:
  static constexpr uint32_t kSampleHz = 100;
  static constexpr uint32_t kSamplePeriodMs = 10;
  static constexpr float kSampleDtSec = 0.01f;
  static constexpr uint32_t kTaskStackBytes = 6144;
  static constexpr uint8_t kTaskPriority = 1;
  static constexpr int kTaskCore = 0;

  MotionEngine()
      : taskRunning_(false),
        syntheticPending_(false),
        syntheticGesture_(GESTURE_NONE),
        syntheticIntensity_(0.0f),
        lastTickMs_(0),
        mountPreset_(MOUNT_FLAT),
        recalPending_(false),
        axisMapPending_(false),
        pendingAxisX_(1),
        pendingAxisY_(2),
        pendingAxisZ_(3)
#ifndef ARDUINO
        ,
        hostMs_(0)
#endif
  {
    snapshot_ = MotionState{};
    snapshot_.grav_z = 1.0f;
    snapshot_.total_accel_g = 1.0f;
    lastRaw_ = ImuRawSample{};
#ifdef ARDUINO
    taskHandle_ = nullptr;
    mux_ = portMUX_INITIALIZER_UNLOCKED;
#endif
  }

  bool begin() {
    const bool online = driver_.begin();
    if (online) {
      driver_.calibrate(120);
    }

    lock();
    filter_.reset();
    detector_.reset();
    snapshot_ = MotionState{};
    snapshot_.grav_z = 1.0f;
    snapshot_.total_accel_g = 1.0f;
    snapshot_.imu_online = driver_.isOnline();
    imuOnlineCache_.store(snapshot_.imu_online, std::memory_order_relaxed);
    lastTickMs_ = nowMs();
    unlock();

    // Prime lastRaw_ / snapshot_ so the boot IMU print has live accel and temp.
    if (driver_.isOnline()) {
      stepOnce();
    }
    return online;
  }

  bool startTask() {
#ifdef ARDUINO
    if (taskRunning_) {
      return true;
    }
    const BaseType_t ok = xTaskCreatePinnedToCore(
        &MotionEngine::taskThunk,
        "totoro_motion",
        kTaskStackBytes,
        this,
        kTaskPriority,
        &taskHandle_,
        kTaskCore);
    taskRunning_ = (ok == pdPASS);
    return taskRunning_;
#else
    return false;
#endif
  }

  void poll() {
    if (taskRunning_) {
      return;
    }
    stepOnce();
  }

  // Core 1 SPI-idle windows: sample only when this core is the sole Wire owner.
  void pollQuiet() {
    if (!taskRunning_) {
      stepOnce();
    }
  }

  void getSnapshot(MotionState &out) {
    lock();
    out = snapshot_;
    unlock();
  }

  void recalibrate() {
    if (taskRunning_) {
      lock();
      recalPending_ = true;
      unlock();
      return;
    }
    if (driver_.isOnline()) {
      driver_.calibrate(120);
    }
    lock();
    filter_.reset();
    detector_.reset();
    snapshot_.gesture = GESTURE_NONE;
    snapshot_.gesture_intensity = 0.0f;
    unlock();
  }

  void injectSyntheticGesture(MotionGesture g, float intensity) {
    lock();
    syntheticPending_ = true;
    syntheticGesture_ = g;
    syntheticIntensity_ = intensity;
    detector_.inject(g, intensity);
    detector_.applyTo(snapshot_);
    syntheticPending_ = false;
    unlock();
  }

  void getLastRaw(ImuRawSample &out) {
    lock();
    out = lastRaw_;
    unlock();
  }

  Mpu6050Driver &driver() { return driver_; }
  const Mpu6050Driver &driver() const { return driver_; }
  ImuFilter &filter() { return filter_; }
  GestureDetector &detector() { return detector_; }

  bool imuOnline() const { return imuOnlineCache_.load(std::memory_order_relaxed); }
  bool taskRunning() const { return taskRunning_; }

  void setAxisMap(int8_t xFrom, int8_t yFrom, int8_t zFrom) {
    if (taskRunning_) {
      lock();
      pendingAxisX_ = xFrom;
      pendingAxisY_ = yFrom;
      pendingAxisZ_ = zFrom;
      axisMapPending_ = true;
      unlock();
      return;
    }
    driver_.setAxisMap(xFrom, yFrom, zFrom);
  }

  void setAxisMap(bool swapXY, bool invertX, bool invertY, bool invertZ) {
    if (swapXY) {
      setAxisMap(invertX ? static_cast<int8_t>(-2) : static_cast<int8_t>(2),
                 invertY ? static_cast<int8_t>(-1) : static_cast<int8_t>(1),
                 invertZ ? static_cast<int8_t>(-3) : static_cast<int8_t>(3));
    } else {
      setAxisMap(invertX ? static_cast<int8_t>(-1) : static_cast<int8_t>(1),
                 invertY ? static_cast<int8_t>(-2) : static_cast<int8_t>(2),
                 invertZ ? static_cast<int8_t>(-3) : static_cast<int8_t>(3));
    }
  }

  void remapAxes(bool swapXY, bool invertX, bool invertY, bool invertZ = false) {
    setAxisMap(swapXY, invertX, invertY, invertZ);
  }

  void setSensitivity(SensitivityPreset p) {
    lock();
    detector_.setSensitivity(p);
    unlock();
  }

  SensitivityPreset sensitivity() const { return detector_.sensitivity(); }

  void setMountPreset(MountPreset m) {
    const MountPreset clamped = clampMount(m);
    const AxisTransform xf = transformForMount(clamped);
    int8_t xFrom = 1;
    int8_t yFrom = 2;
    int8_t zFrom = 3;
    mountAxes(xf, xFrom, yFrom, zFrom);
    if (taskRunning_) {
      lock();
      mountPreset_ = clamped;
      pendingAxisX_ = xFrom;
      pendingAxisY_ = yFrom;
      pendingAxisZ_ = zFrom;
      axisMapPending_ = true;
      unlock();
      return;
    }
    lock();
    mountPreset_ = clamped;
    unlock();
    driver_.setAxisMap(xFrom, yFrom, zFrom);
  }

  MountPreset mountPreset() const { return mountPreset_; }

  void getMetrics(MotionMetrics &out) {
    lock();
    out = metrics_;
    unlock();
  }

  void resetMetrics() {
    lock();
    metrics_.reset();
    unlock();
  }

private:
  static void mountAxes(const AxisTransform &t, int8_t &xFrom, int8_t &yFrom, int8_t &zFrom) {
    xFrom = 1;
    yFrom = 2;
    zFrom = 3;
    if (t.swapXY) {
      const int8_t tmp = xFrom;
      xFrom = yFrom;
      yFrom = tmp;
    }
    if (t.swapYZ) {
      const int8_t tmp = yFrom;
      yFrom = zFrom;
      zFrom = tmp;
    }
    xFrom = static_cast<int8_t>(xFrom * t.sx);
    yFrom = static_cast<int8_t>(yFrom * t.sy);
    zFrom = static_cast<int8_t>(zFrom * t.sz);
  }
  static uint32_t nowMs() {
#ifdef ARDUINO
    return millis();
#else
    return 0;
#endif
  }

  void lock() {
#ifdef ARDUINO
    portENTER_CRITICAL(&mux_);
#endif
  }

  void unlock() {
#ifdef ARDUINO
    portEXIT_CRITICAL(&mux_);
#endif
  }

  void applyPendingAxisMap() {
    int8_t xFrom = 1;
    int8_t yFrom = 2;
    int8_t zFrom = 3;
    bool pending = false;
    lock();
    if (axisMapPending_) {
      xFrom = pendingAxisX_;
      yFrom = pendingAxisY_;
      zFrom = pendingAxisZ_;
      axisMapPending_ = false;
      pending = true;
    }
    unlock();
    if (pending) {
      driver_.setAxisMap(xFrom, yFrom, zFrom);
    }
  }

  void runPendingRecalibrate() {
    bool pending = false;
    lock();
    if (recalPending_) {
      recalPending_ = false;
      pending = true;
    }
    unlock();
    if (!pending) {
      return;
    }
    if (driver_.isOnline()) {
      driver_.calibrate(120);
    }
    lock();
    filter_.reset();
    detector_.reset();
    snapshot_.gesture = GESTURE_NONE;
    snapshot_.gesture_intensity = 0.0f;
    unlock();
  }

  void stepOnce() {
    applyPendingAxisMap();

    ImuRawSample raw;
    const bool ok = driver_.readSample(raw);
    if (!ok || !raw.valid) {
      raw.valid = false;
      raw.timestamp_ms = nowMs();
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

    lock();
    if (ok && raw.valid) {
      lastRaw_ = raw;
    }
    filter_.update(raw, dt);
    MotionState filtered = filter_.state();
    const bool imuOnlineNow = driver_.isOnline();
    imuOnlineCache_.store(imuOnlineNow, std::memory_order_relaxed);
    filtered.imu_online = imuOnlineNow && raw.valid;
    detector_.update(filtered, dt, now);
    detector_.applyTo(filtered);
    if (syntheticPending_) {
      detector_.inject(syntheticGesture_, syntheticIntensity_);
      detector_.applyTo(filtered);
      syntheticPending_ = false;
    }
    snapshot_ = filtered;
    metrics_.update(snapshot_, dt);
    unlock();
  }

#ifdef ARDUINO
  static void taskThunk(void *arg) {
    MotionEngine *self = static_cast<MotionEngine *>(arg);
    self->taskLoop();
  }

  void taskLoop() {
    TickType_t lastWake = xTaskGetTickCount();
    TickType_t period = pdMS_TO_TICKS(kSamplePeriodMs);
    if (period < 1) {
      period = 1;
    }
    for (;;) {
      runPendingRecalibrate();
      stepOnce();
      const TickType_t before = xTaskGetTickCount();
      vTaskDelayUntil(&lastWake, period);
      // Guarantee at least one tick yield so IDLE0 always runs.
      if (xTaskGetTickCount() == before) {
        vTaskDelay(pdMS_TO_TICKS(10) < 1 ? 1 : pdMS_TO_TICKS(10));
      }
    }
  }

  TaskHandle_t taskHandle_;
  portMUX_TYPE mux_;
#endif

  Mpu6050Driver driver_;
  ImuFilter filter_;
  GestureDetector detector_;
  MotionState snapshot_;
  ImuRawSample lastRaw_;
  bool taskRunning_;
  bool syntheticPending_;
  MotionGesture syntheticGesture_;
  float syntheticIntensity_;
  uint32_t lastTickMs_;
  MountPreset mountPreset_;
  MotionMetrics metrics_;
  bool recalPending_;
  bool axisMapPending_;
  int8_t pendingAxisX_;
  int8_t pendingAxisY_;
  int8_t pendingAxisZ_;
  std::atomic<bool> imuOnlineCache_{false};
#ifndef ARDUINO
  uint32_t hostMs_;
#endif
};

}  // namespace totoro
