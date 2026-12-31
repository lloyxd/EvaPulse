/*
  Wave 6 stress: ImuFilter + GestureDetector under 10,000 adversarial samples.
*/
#include "app_types.h"
#include "motion/gesture_detector.h"
#include "motion/imu_filter.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", name);
  }
}

bool finitef(float v) { return std::isfinite(static_cast<double>(v)) != 0; }

bool inRange(float v, float lo, float hi) { return finitef(v) && v >= lo && v <= hi; }

ImuRawSample makeSample(float ax, float ay, float az, float gx, float gy, float gz,
                        bool valid, uint32_t t) {
  ImuRawSample s{};
  s.ax_g = ax;
  s.ay_g = ay;
  s.az_g = az;
  s.gx_dps = gx;
  s.gy_dps = gy;
  s.gz_dps = gz;
  s.temp_c = 25.0f;
  s.timestamp_ms = t;
  s.valid = valid;
  return s;
}

bool motionFiniteBounded(const MotionState &m, char *why, size_t whyCap) {
  const float *fields[] = {&m.grav_x,         &m.grav_y,     &m.grav_z,
                           &m.lin_ax,         &m.lin_ay,     &m.lin_az,
                           &m.lin_mag,        &m.total_accel_g, &m.jerk_g_per_s,
                           &m.gx_dps,         &m.gy_dps,     &m.gz_dps,
                           &m.pitch_deg,      &m.roll_deg,   &m.shake_energy,
                           &m.tilt_x_norm,    &m.tilt_y_norm, &m.gesture_intensity};
  for (const float *f : fields) {
    if (!finitef(*f)) {
      std::snprintf(why, whyCap, "non-finite field");
      return false;
    }
  }
  if (!inRange(m.grav_x, -1.05f, 1.05f) || !inRange(m.grav_y, -1.05f, 1.05f) ||
      !inRange(m.grav_z, -1.05f, 1.05f)) {
    std::snprintf(why, whyCap, "gravity not unit-bounded");
    return false;
  }
  const float gmag =
      std::sqrt(m.grav_x * m.grav_x + m.grav_y * m.grav_y + m.grav_z * m.grav_z);
  if (!inRange(gmag, 0.95f, 1.05f)) {
    std::snprintf(why, whyCap, "gravity magnitude %f", static_cast<double>(gmag));
    return false;
  }
  if (!inRange(m.shake_energy, 0.0f, 1.0f)) {
    std::snprintf(why, whyCap, "shake_energy %f", static_cast<double>(m.shake_energy));
    return false;
  }
  if (!inRange(m.tilt_x_norm, -1.0f, 1.0f) || !inRange(m.tilt_y_norm, -1.0f, 1.0f)) {
    std::snprintf(why, whyCap, "tilt not in [-1,1]");
    return false;
  }
  if (!inRange(m.gesture_intensity, 0.0f, 1.0f)) {
    std::snprintf(why, whyCap, "intensity %f", static_cast<double>(m.gesture_intensity));
    return false;
  }
  if (m.lin_mag < 0.0f || m.total_accel_g < 0.0f || m.jerk_g_per_s < 0.0f) {
    std::snprintf(why, whyCap, "negative magnitude");
    return false;
  }
  // ±16 g on all axes is ~27.7 g; leave generous headroom for filter transients.
  if (m.total_accel_g > 80.0f || m.lin_mag > 80.0f) {
    std::snprintf(why, whyCap, "accel exploded %f", static_cast<double>(m.total_accel_g));
    return false;
  }
  if (m.jerk_g_per_s > 1.0e7f) {
    std::snprintf(why, whyCap, "jerk exploded %f", static_cast<double>(m.jerk_g_per_s));
    return false;
  }
  if (static_cast<uint8_t>(m.gesture) >= GESTURE_COUNT) {
    std::snprintf(why, whyCap, "gesture enum out of range");
    return false;
  }
  return true;
}

}  // namespace

int main() {
  ImuFilter filter;
  GestureDetector detector;
  detector.setSensitivity(SENS_NORMAL);

  constexpr int kSamples = 10000;
  uint32_t prevSeq = 0;
  uint32_t nowMs = 0;
  int finiteOk = 0;
  int seqOk = 0;
  char why[96];

  for (int i = 0; i < kSamples; ++i) {
    float dt = 0.005f;
    ImuRawSample raw = makeSample(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, true, nowMs);

    if (i < 1500) {
      raw = makeSample(0.02f, -0.01f, 1.0f, 1.0f, -0.5f, 0.2f, true, nowMs);
    } else if (i < 2800) {
      const float s = ((i / 3) & 1) ? 16.0f : -16.0f;
      raw = makeSample(s, -s, s, 0.0f, 0.0f, 0.0f, true, nowMs);
    } else if (i < 4000) {
      const float spin = ((i / 5) & 1) ? 2000.0f : -2000.0f;
      raw = makeSample(0.1f, 0.0f, 0.95f, spin, -spin, spin, true, nowMs);
    } else if (i < 4800) {
      dt = 0.0f;
      raw = makeSample(0.0f, 0.3f, 0.95f, 10.0f, 0.0f, 0.0f, true, nowMs);
    } else if (i < 5600) {
      dt = 1.0f;
      raw = makeSample(-0.4f, 0.2f, 0.85f, -40.0f, 25.0f, 5.0f, true, nowMs);
    } else if (i < 6600) {
      raw = makeSample(16.0f, 16.0f, 16.0f, 2000.0f, 2000.0f, 2000.0f, false, nowMs);
    } else if (i < 8200) {
      const int phase = (i / 4) % 6;
      if (phase == 0) {
        raw = makeSample(0.95f, 0.0f, 0.20f, 0.0f, 0.0f, 0.0f, true, nowMs);  // tilt L/R
      } else if (phase == 1) {
        raw = makeSample(-0.95f, 0.0f, 0.20f, 0.0f, 0.0f, 0.0f, true, nowMs);
      } else if (phase == 2) {
        raw = makeSample(0.0f, 0.90f, 0.25f, 0.0f, 0.0f, 0.0f, true, nowMs);  // pitch
      } else if (phase == 3) {
        raw = makeSample(0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, true, nowMs);  // flip
      } else if (phase == 4) {
        raw = makeSample(0.0f, 0.0f, 0.02f, 0.0f, 0.0f, 0.0f, true, nowMs);  // freefall
      } else {
        raw = makeSample(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 400.0f, true, nowMs);  // spin
      }
    } else {
      const float ax = ((i & 1) ? 16.0f : -16.0f);
      const float gz = ((i & 2) ? 2000.0f : -2000.0f);
      const bool valid = (i % 17) != 0;
      dt = (i % 11 == 0) ? 0.0f : ((i % 13 == 0) ? 1.0f : 0.005f);
      raw = makeSample(ax, -ax * 0.5f, (i % 9 == 0) ? -1.0f : 0.05f, -gz, gz, gz,
                       valid, nowMs);
    }

    filter.update(raw, dt);
    MotionState motion = filter.state();
    detector.update(motion, dt, nowMs);
    detector.applyTo(motion);

    if (motionFiniteBounded(motion, why, sizeof(why))) {
      ++finiteOk;
    } else if (gFail < 12) {
      std::printf("FAIL sample %d: %s\n", i, why);
      ++gFail;
    } else {
      ++gFail;
    }

    if (motion.gesture_seq >= prevSeq) {
      ++seqOk;
    } else if (gFail < 12) {
      std::printf("FAIL sample %d: gesture_seq went backwards %u -> %u\n", i, prevSeq,
                  motion.gesture_seq);
      ++gFail;
    } else {
      ++gFail;
    }
    prevSeq = motion.gesture_seq;

    nowMs += 5;
  }

  check(finiteOk == kSamples, "all 10000 IMU/gesture outputs finite and bounded");
  check(seqOk == kSamples, "gesture_seq monotonic across 10000 samples");
  check(filter.state().sample_count == static_cast<uint32_t>(kSamples),
        "filter sample_count equals 10000");

  // Sensitivity sweep under the same hostile stream tail.
  const SensitivityPreset kPresets[] = {SENS_GENTLE, SENS_NORMAL, SENS_HYPER};
  for (SensitivityPreset p : kPresets) {
    detector.setSensitivity(p);
    bool ok = true;
    for (int i = 0; i < 300; ++i) {
      const float ax = (i & 1) ? 16.0f : -16.0f;
      ImuRawSample raw =
          makeSample(ax, 0.0f, (i % 2) ? -1.0f : 0.0f, 0.0f, 0.0f,
                     (i & 1) ? 2000.0f : -2000.0f, (i % 5) != 0, nowMs);
      const float dt = (i % 7 == 0) ? 0.0f : 0.005f;
      filter.update(raw, dt);
      MotionState motion = filter.state();
      detector.update(motion, dt, nowMs);
      detector.applyTo(motion);
      if (!motionFiniteBounded(motion, why, sizeof(why))) ok = false;
      if (motion.gesture_seq < prevSeq) ok = false;
      prevSeq = motion.gesture_seq;
      nowMs += 5;
    }
    check(ok, "sensitivity preset kept outputs finite/monotonic");
  }

  // Extra adversarial: NaN / Inf raw samples must not leak into published state.
  {
    ImuFilter nanFilter;
    GestureDetector nanDet;
    bool leaked = false;
    const float nan = std::nanf("");
    const float inf = HUGE_VALF;
    const ImuRawSample poison[] = {
        makeSample(nan, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, true, 0),
        makeSample(0.0f, inf, 1.0f, 0.0f, 0.0f, 0.0f, true, 5),
        makeSample(0.0f, 0.0f, -inf, 0.0f, 0.0f, 0.0f, true, 10),
        makeSample(0.0f, 0.0f, 1.0f, nan, inf, -inf, true, 15),
        makeSample(nan, nan, nan, nan, nan, nan, true, 20),
    };
    uint32_t t = 0;
    for (int i = 0; i < 40; ++i) {
      const ImuRawSample &raw = poison[i % 5];
      nanFilter.update(raw, (i % 2) ? 0.0f : 0.005f);
      MotionState motion = nanFilter.state();
      nanDet.update(motion, 0.005f, t);
      nanDet.applyTo(motion);
      if (!motionFiniteBounded(motion, why, sizeof(why))) leaked = true;
      t += 5;
    }
    check(!leaked, "NaN/Inf IMU samples do not leak into MotionState");
  }

  std::printf("test_stress_imu: samples=%d pass=%d fail=%d seq=%u\n", kSamples, gPass,
              gFail, prevSeq);
  return gFail == 0 ? 0 : 1;
}
