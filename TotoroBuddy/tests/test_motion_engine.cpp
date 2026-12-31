/*
  Host C++17 tests for TotoroBuddy IMU complementary filter + gesture detector.
  Feeds realistic 200 Hz synthetic MPU-6050 waveforms into ImuFilter and
  GestureDetector, then checks MotionEngine synthetic injection.
*/
#include "app_types.h"
#include "motion/imu_filter.h"
#include "motion/gesture_detector.h"
#include "motion/motion_task.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr float kDtSec = 0.005f;
constexpr uint32_t kDtMs = 5;
constexpr float kPi = 3.14159265358979323846f;

int gFails = 0;
int gChecks = 0;
int gCases = 0;
int gCaseFails = 0;
const char *gCaseName = "";

void beginCase(const char *name) {
  gCaseName = name;
  gCaseFails = 0;
  ++gCases;
  std::printf("CASE %s\n", name);
}

void endCase() {
  if (gCaseFails == 0) {
    std::printf("  PASS %s\n", gCaseName);
  } else {
    std::printf("  FAIL %s (%d checks)\n", gCaseName, gCaseFails);
  }
}

void check(bool cond, const char *expr, const char *file, int line) {
  ++gChecks;
  if (!cond) {
    ++gFails;
    ++gCaseFails;
    std::printf("  CHECK failed: %s (%s:%d) [%s]\n", expr, file, line, gCaseName);
  }
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

struct GestureEvent {
  totoro::MotionGesture gesture;
  float intensity;
  uint32_t seq;
  uint32_t nowMs;
  float shakeEnergy;
  float linMag;
};

struct Harness {
  totoro::ImuFilter filter;
  totoro::GestureDetector detector;
  uint32_t nowMs = 0;
  totoro::MotionState state{};
  std::vector<GestureEvent> events;

  void reset() {
    filter.reset();
    detector.reset();
    nowMs = 0;
    state = totoro::MotionState{};
    events.clear();
  }

  totoro::MotionState feed(float ax, float ay, float az,
                           float gx = 0.0f, float gy = 0.0f, float gz = 0.0f) {
    nowMs += kDtMs;
    totoro::ImuRawSample raw{};
    raw.ax_g = ax;
    raw.ay_g = ay;
    raw.az_g = az;
    raw.gx_dps = gx;
    raw.gy_dps = gy;
    raw.gz_dps = gz;
    raw.temp_c = 25.0f;
    raw.timestamp_ms = nowMs;
    raw.valid = true;

    filter.update(raw, kDtSec);
    state = filter.state();
    detector.update(state, kDtSec, nowMs);
    detector.applyTo(state);

    if (state.gesture != totoro::GESTURE_NONE) {
      GestureEvent ev{};
      ev.gesture = state.gesture;
      ev.intensity = state.gesture_intensity;
      ev.seq = state.gesture_seq;
      ev.nowMs = nowMs;
      ev.shakeEnergy = state.shake_energy;
      ev.linMag = state.lin_mag;
      events.push_back(ev);
    }
    return state;
  }

  void hold(uint32_t durationMs, float ax, float ay, float az,
            float gx = 0.0f, float gy = 0.0f, float gz = 0.0f) {
    const uint32_t steps = durationMs / kDtMs;
    for (uint32_t i = 0; i < steps; ++i) {
      feed(ax, ay, az, gx, gy, gz);
    }
  }

  void rest(uint32_t durationMs) { hold(durationMs, 0.0f, 0.0f, 1.0f); }

  bool saw(totoro::MotionGesture g) const {
    for (const GestureEvent &ev : events) {
      if (ev.gesture == g) {
        return true;
      }
    }
    return false;
  }

  int count(totoro::MotionGesture g) const {
    int n = 0;
    for (const GestureEvent &ev : events) {
      if (ev.gesture == g) {
        ++n;
      }
    }
    return n;
  }

  const GestureEvent *first(totoro::MotionGesture g) const {
    for (const GestureEvent &ev : events) {
      if (ev.gesture == g) {
        return &ev;
      }
    }
    return nullptr;
  }

  const GestureEvent *nth(totoro::MotionGesture g, int index) const {
    int n = 0;
    for (const GestureEvent &ev : events) {
      if (ev.gesture == g) {
        if (n == index) {
          return &ev;
        }
        ++n;
      }
    }
    return nullptr;
  }
};

void rampGravity(Harness &h, uint32_t durationMs,
                 float ax0, float ay0, float az0,
                 float ax1, float ay1, float az1) {
  const uint32_t steps = durationMs / kDtMs;
  for (uint32_t i = 1; i <= steps; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    h.feed(ax0 + (ax1 - ax0) * t, ay0 + (ay1 - ay0) * t, az0 + (az1 - az0) * t);
  }
}

void testFlatStationaryDesk() {
  beginCase("1_flat_stationary_desk");
  Harness h;
  h.reset();
  h.rest(400);

  CHECK(h.state.tilt_x_norm == 0.0f);
  CHECK(h.state.tilt_y_norm == 0.0f);
  CHECK(h.state.lin_mag < 0.05f);
  CHECK(h.state.upside_down == false);
  CHECK(std::fabs(h.state.grav_z - 1.0f) < 0.05f);
  CHECK(h.events.empty());

  const uint32_t stillBefore = h.state.still_ms;
  h.rest(1000);
  const uint32_t stillAfter = h.state.still_ms;
  const uint32_t delta = stillAfter - stillBefore;
  CHECK(delta >= 990);
  CHECK(delta <= 1010);
  CHECK(h.state.still_ms >= 1390);
  CHECK(h.state.tilt_x_norm == 0.0f);
  CHECK(h.state.tilt_y_norm == 0.0f);
  CHECK(h.state.lin_mag < 0.05f);

  h.feed(0.40f, 0.0f, 1.0f);
  CHECK(h.state.still_ms == 0);
  endCase();
}

void testLeftRightTilt() {
  beginCase("2_left_right_tilt_cooldown");
  Harness h;
  h.reset();
  h.rest(300);

  rampGravity(h, 250, 0.0f, 0.0f, 1.0f, -0.65f, 0.0f, 0.76f);
  h.hold(250, -0.65f, 0.0f, 0.76f);
  CHECK(h.state.tilt_x_norm < -0.38f);
  CHECK(h.saw(totoro::GESTURE_TILT_LEFT));
  CHECK(h.count(totoro::GESTURE_TILT_LEFT) == 1);

  h.hold(400, -0.65f, 0.0f, 0.76f);
  CHECK(h.count(totoro::GESTURE_TILT_LEFT) == 1);

  h.hold(600, -0.65f, 0.0f, 0.76f);
  CHECK(h.count(totoro::GESTURE_TILT_LEFT) >= 2);

  rampGravity(h, 250, -0.65f, 0.0f, 0.76f, 0.0f, 0.0f, 1.0f);
  h.rest(400);
  CHECK(std::fabs(h.state.tilt_x_norm) < 0.05f);

  const int leftBeforeRight = h.count(totoro::GESTURE_TILT_LEFT);
  rampGravity(h, 250, 0.0f, 0.0f, 1.0f, 0.65f, 0.0f, 0.76f);
  h.hold(250, 0.65f, 0.0f, 0.76f);
  CHECK(h.state.tilt_x_norm > 0.38f);
  CHECK(h.saw(totoro::GESTURE_TILT_RIGHT));
  CHECK(h.count(totoro::GESTURE_TILT_RIGHT) == 1);
  CHECK(h.count(totoro::GESTURE_TILT_LEFT) == leftBeforeRight);

  h.hold(400, 0.65f, 0.0f, 0.76f);
  CHECK(h.count(totoro::GESTURE_TILT_RIGHT) == 1);
  endCase();
}

void testForwardBackTilt() {
  beginCase("3_forward_back_tilt");
  Harness h;
  h.reset();
  h.rest(300);

  rampGravity(h, 250, 0.0f, 0.0f, 1.0f, 0.0f, 0.65f, 0.76f);
  h.hold(250, 0.0f, 0.65f, 0.76f);
  CHECK(h.state.tilt_y_norm > 0.38f);
  CHECK(h.saw(totoro::GESTURE_TILT_FORWARD));
  CHECK(h.count(totoro::GESTURE_TILT_FORWARD) == 1);

  h.hold(500, 0.0f, 0.65f, 0.76f);
  CHECK(h.count(totoro::GESTURE_TILT_FORWARD) == 1);

  rampGravity(h, 250, 0.0f, 0.65f, 0.76f, 0.0f, 0.0f, 1.0f);
  h.rest(400);

  rampGravity(h, 250, 0.0f, 0.0f, 1.0f, 0.0f, -0.65f, 0.76f);
  h.hold(250, 0.0f, -0.65f, 0.76f);
  CHECK(h.state.tilt_y_norm < -0.38f);
  CHECK(h.saw(totoro::GESTURE_TILT_BACK));
  CHECK(h.count(totoro::GESTURE_TILT_BACK) == 1);
  endCase();
}

void crispTap(Harness &h) {
  // ~0.7 g extra on Z: jerk is high, lin_mag stays below the 0.95 g tap gate
  // and the 1.35 g hard-shake gate.
  h.feed(0.0f, 0.0f, 1.70f);
  h.rest(40);
}

void rotatePitchRoll(Harness &h, uint32_t durationMs, float theta0, float theta1) {
  const uint32_t steps = durationMs / kDtMs;
  for (uint32_t i = 1; i <= steps; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(steps);
    const float theta = theta0 + (theta1 - theta0) * u;
    h.feed(std::sin(theta), 0.0f, std::cos(theta));
  }
}

void testSingleTapLatency() {
  beginCase("4_single_tap_low_latency");
  Harness h;
  h.reset();
  h.rest(300);
  CHECK(h.events.empty());

  const uint32_t t0 = h.nowMs;
  h.feed(0.0f, 0.0f, 1.70f);
  const GestureEvent *tap = h.first(totoro::GESTURE_TAP);
  CHECK(tap != nullptr);
  if (tap != nullptr) {
    CHECK(tap->nowMs - t0 <= 10);
    CHECK(tap->intensity >= 0.35f);
    CHECK(tap->seq == 1);
  }
  CHECK(!h.saw(totoro::GESTURE_DOUBLE_TAP));
  h.rest(80);
  CHECK(h.count(totoro::GESTURE_TAP) == 1);
  endCase();
}

void testDoubleTap() {
  beginCase("5_double_tap_180ms");
  Harness h;
  h.reset();
  h.rest(300);

  const uint32_t tFirst = h.nowMs + kDtMs;
  crispTap(h);
  CHECK(h.saw(totoro::GESTURE_TAP));
  CHECK(!h.saw(totoro::GESTURE_DOUBLE_TAP));

  while (h.nowMs + kDtMs < tFirst + 180) {
    h.feed(0.0f, 0.0f, 1.0f);
  }
  CHECK(h.state.lin_mag < 0.22f);

  h.feed(0.0f, 0.0f, 1.70f);
  const GestureEvent *dbl = h.first(totoro::GESTURE_DOUBLE_TAP);
  CHECK(dbl != nullptr);
  if (dbl != nullptr) {
    CHECK(dbl->nowMs >= tFirst + 170);
    CHECK(dbl->nowMs <= tFirst + 190);
    CHECK(h.count(totoro::GESTURE_TAP) == 1);
  }
  h.rest(80);
  CHECK(h.count(totoro::GESTURE_DOUBLE_TAP) == 1);
  endCase();
}

void testMildShake() {
  beginCase("6_mild_oscillating_shake");
  Harness h;
  h.reset();
  h.rest(300);

  const float amp = 0.80f;
  const float freqHz = 3.0f;
  float peakEnergy = 0.0f;
  for (uint32_t i = 0; i < 160; ++i) {
    const float t = static_cast<float>(h.nowMs + kDtMs) * 0.001f;
    const float ax = amp * std::sin(2.0f * kPi * freqHz * t);
    h.feed(ax, 0.0f, 1.0f);
    if (h.state.shake_energy > peakEnergy) {
      peakEnergy = h.state.shake_energy;
    }
  }

  CHECK(h.saw(totoro::GESTURE_SHAKE_MILD));
  CHECK(!h.saw(totoro::GESTURE_SHAKE_HARD));
  const GestureEvent *mild = h.first(totoro::GESTURE_SHAKE_MILD);
  if (mild != nullptr) {
    CHECK(mild->intensity >= 0.30f);
    CHECK(mild->intensity <= 0.70f);
    CHECK(mild->shakeEnergy > 0.28f);
    CHECK(mild->shakeEnergy < 0.75f);
  }
  CHECK(peakEnergy > 0.32f);
  CHECK(peakEnergy < 0.72f);
  endCase();
}

void testHardShake() {
  beginCase("7_hard_earthquake_shake");
  Harness h;
  h.reset();
  h.rest(300);

  float peakEnergy = 0.0f;
  for (uint32_t i = 0; i < 80; ++i) {
    const float ax = (i & 1u) ? 2.50f : -2.50f;
    h.feed(ax, 0.0f, 1.0f);
    if (h.state.shake_energy > peakEnergy) {
      peakEnergy = h.state.shake_energy;
    }
  }

  CHECK(h.saw(totoro::GESTURE_SHAKE_HARD));
  const GestureEvent *hard = h.first(totoro::GESTURE_SHAKE_HARD);
  if (hard != nullptr) {
    CHECK(hard->intensity > 0.70f);
    CHECK(hard->intensity <= 1.0f);
  }
  CHECK(peakEnergy > 0.70f);
  endCase();
}

void testFlipHysteresis() {
  beginCase("8_flip_upside_down_hysteresis");
  Harness h;
  h.reset();
  h.rest(300);
  CHECK(h.state.upside_down == false);

  rotatePitchRoll(h, 400, 0.0f, kPi);
  h.hold(250, 0.0f, 0.0f, -1.0f);
  CHECK(h.state.upside_down == true);
  CHECK(h.saw(totoro::GESTURE_FLIP_UPSIDE_DOWN));
  CHECK(h.count(totoro::GESTURE_FLIP_UPSIDE_DOWN) == 1);
  CHECK(h.state.grav_z < -0.62f);

  h.hold(400, 0.0f, 0.0f, -1.0f);
  CHECK(h.state.upside_down == true);
  CHECK(h.count(totoro::GESTURE_FLIP_UPSIDE_DOWN) == 1);

  // Intermediate pose: grav_z stays between enter (-0.62) and exit (-0.35).
  rotatePitchRoll(h, 200, kPi, 2.09439510239f);  // 120 deg from upright: az ~= -0.50
  h.hold(250, 0.86602540378f, 0.0f, -0.50f);
  CHECK(h.state.grav_z < -0.35f);
  CHECK(h.state.upside_down == true);

  rotatePitchRoll(h, 400, 2.09439510239f, 2.0f * kPi);
  h.rest(300);
  CHECK(h.state.upside_down == false);
  CHECK(h.state.grav_z > 0.80f);
  endCase();
}

void testSpinCwCcw() {
  beginCase("9_spin_cw_ccw");
  Harness h;
  h.reset();
  h.rest(300);

  h.hold(100, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 240.0f);
  CHECK(h.saw(totoro::GESTURE_SPIN_CW));
  CHECK(!h.saw(totoro::GESTURE_SPIN_CCW));
  const GestureEvent *cw = h.first(totoro::GESTURE_SPIN_CW);
  if (cw != nullptr) {
    CHECK(cw->intensity >= 0.40f);
  }

  h.rest(450);
  h.hold(100, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, -240.0f);
  CHECK(h.saw(totoro::GESTURE_SPIN_CCW));
  const GestureEvent *ccw = h.first(totoro::GESTURE_SPIN_CCW);
  if (ccw != nullptr) {
    CHECK(ccw->intensity >= 0.40f);
  }
  endCase();
}

void testFreefall() {
  beginCase("10_freefall");
  Harness h;
  h.reset();
  h.rest(300);

  h.hold(100, 0.0f, 0.0f, 0.15f);
  CHECK(h.saw(totoro::GESTURE_FREEFALL));
  const GestureEvent *ff = h.first(totoro::GESTURE_FREEFALL);
  if (ff != nullptr) {
    CHECK(ff->intensity >= 0.45f);
    CHECK(ff->nowMs >= 300 + 65);
  }
  h.rest(80);
  CHECK(h.count(totoro::GESTURE_FREEFALL) == 1);
  endCase();
}

void testGentleRock() {
  beginCase("11_gentle_rhythmic_rock");
  Harness h;
  h.reset();
  h.rest(300);

  const float amp = 0.35f;
  const float freqHz = 1.2f;
  float peakTilt = 0.0f;
  float peakJerk = 0.0f;
  float peakLin = 0.0f;
  float peakEnergy = 0.0f;
  for (uint32_t i = 0; i < 500; ++i) {
    const float t = static_cast<float>(i) * kDtSec;
    const float ax = amp * std::sin(2.0f * kPi * freqHz * t);
    const float az = std::sqrt(std::fmax(0.0f, 1.0f - ax * ax));
    h.feed(ax, 0.0f, az);
    const float tilt = std::fabs(h.state.tilt_x_norm);
    if (tilt > peakTilt) peakTilt = tilt;
    if (h.state.jerk_g_per_s > peakJerk) peakJerk = h.state.jerk_g_per_s;
    if (h.state.lin_mag > peakLin) peakLin = h.state.lin_mag;
    if (h.state.shake_energy > peakEnergy) peakEnergy = h.state.shake_energy;
  }

  CHECK(peakTilt >= 0.15f);
  CHECK(peakTilt <= 0.55f);
  CHECK(peakJerk < 14.0f);
  CHECK(peakLin < 0.50f);
  CHECK(peakEnergy < 0.40f);
  CHECK(h.saw(totoro::GESTURE_GENTLE_ROCK));
  CHECK(!h.saw(totoro::GESTURE_SHAKE_MILD));
  CHECK(!h.saw(totoro::GESTURE_SHAKE_HARD));
  const GestureEvent *rock = h.first(totoro::GESTURE_GENTLE_ROCK);
  if (rock != nullptr) {
    CHECK(rock->intensity >= 0.25f);
    CHECK(rock->intensity <= 0.75f);
  }
  CHECK(std::fabs(h.state.tilt_x_norm) <= 0.55f);
  endCase();
}

void testStillSleep() {
  beginCase("12_prolonged_still_sleep");
  Harness h;
  h.reset();
  h.rest(22500);

  CHECK(h.state.still_ms >= 22000);
  CHECK(h.state.still_ms <= 22600);
  CHECK(h.saw(totoro::GESTURE_STILL_SLEEP));
  CHECK(h.count(totoro::GESTURE_STILL_SLEEP) == 1);
  const GestureEvent *sleep = h.first(totoro::GESTURE_STILL_SLEEP);
  if (sleep != nullptr) {
    CHECK(sleep->intensity == 1.0f);
    CHECK(sleep->nowMs >= 22000);
    CHECK(sleep->nowMs <= 22100);
  }

  h.rest(500);
  CHECK(h.count(totoro::GESTURE_STILL_SLEEP) == 1);
  endCase();
}

void testSyntheticInject() {
  beginCase("13_motion_engine_inject_synthetic");
  totoro::MotionEngine engine;
  totoro::MotionState snap{};

  engine.getSnapshot(snap);
  CHECK(snap.gesture_seq == 0);
  CHECK(snap.gesture == totoro::GESTURE_NONE);

  engine.injectSyntheticGesture(totoro::GESTURE_TAP, 0.77f);
  engine.getSnapshot(snap);
  CHECK(snap.gesture_seq == 1);
  CHECK(snap.gesture == totoro::GESTURE_TAP);
  CHECK(std::fabs(snap.gesture_intensity - 0.77f) < 1.0e-5f);

  engine.injectSyntheticGesture(totoro::GESTURE_SHAKE_HARD, 0.91f);
  engine.getSnapshot(snap);
  CHECK(snap.gesture_seq == 2);
  CHECK(snap.gesture == totoro::GESTURE_SHAKE_HARD);
  CHECK(std::fabs(snap.gesture_intensity - 0.91f) < 1.0e-5f);

  engine.injectSyntheticGesture(totoro::GESTURE_FLIP_UPSIDE_DOWN, 0.66f);
  engine.getSnapshot(snap);
  CHECK(snap.gesture_seq == 3);
  CHECK(snap.gesture == totoro::GESTURE_FLIP_UPSIDE_DOWN);
  CHECK(std::fabs(snap.gesture_intensity - 0.66f) < 1.0e-5f);

  engine.injectSyntheticGesture(totoro::GESTURE_DOUBLE_TAP, 1.40f);
  engine.getSnapshot(snap);
  CHECK(snap.gesture_seq == 4);
  CHECK(snap.gesture == totoro::GESTURE_DOUBLE_TAP);
  CHECK(std::fabs(snap.gesture_intensity - 1.0f) < 1.0e-5f);
  endCase();
}

}  // namespace

int main() {
  testFlatStationaryDesk();
  testLeftRightTilt();
  testForwardBackTilt();
  testSingleTapLatency();
  testDoubleTap();
  testMildShake();
  testHardShake();
  testFlipHysteresis();
  testSpinCwCcw();
  testFreefall();
  testGentleRock();
  testStillSleep();
  testSyntheticInject();

  std::printf("\nRESULT cases=%d checks=%d fails=%d\n", gCases, gChecks, gFails);
  return gFails == 0 ? 0 : 1;
}
