/*
  Host C++17 tests for TotoroBuddy Wave 4 motion profiles:
  sensitivity thresholds, mount remaps, session metrics, and CRC32 config store.
*/
#include "app_types.h"
#include "board_pins.h"
#include "motion/axis_orientations.h"
#include "motion/calibration_store.h"
#include "motion/motion_metrics.h"
#include "motion/motion_profiles.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

void checkMsg(bool cond, const char *name, const char *detail) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s  (%s)\n", name, detail);
  }
}

bool nearly(float a, float b, float eps = 1.0e-5f) {
  return std::fabs(a - b) <= eps;
}

float vecLen(float x, float y, float z) {
  return std::sqrt(x * x + y * y + z * z);
}

void invertAxisTransform(const AxisTransform &t, float &x, float &y, float &z) {
  x *= static_cast<float>(t.sx);
  y *= static_cast<float>(t.sy);
  z *= static_cast<float>(t.sz);
  if (t.swapYZ) {
    const float tmp = y;
    y = z;
    z = tmp;
  }
  if (t.swapXY) {
    const float tmp = x;
    x = y;
    y = tmp;
  }
}

MotionState makeMotion(float accelG, float gx, float gy, float gz, MotionGesture g,
                       uint32_t seq, uint32_t stillMs) {
  MotionState ms{};
  ms.total_accel_g = accelG;
  ms.gx_dps = gx;
  ms.gy_dps = gy;
  ms.gz_dps = gz;
  ms.gesture = g;
  ms.gesture_seq = seq;
  ms.still_ms = stillMs;
  return ms;
}

void testMotionProfiles() {
  std::printf("CASE motion_profiles\n");

  check(SENS_COUNT == 3, "three sensitivity presets");
  check(clampSensitivity(SENS_GENTLE) == SENS_GENTLE, "clamp keeps GENTLE");
  check(clampSensitivity(SENS_NORMAL) == SENS_NORMAL, "clamp keeps NORMAL");
  check(clampSensitivity(SENS_HYPER) == SENS_HYPER, "clamp keeps HYPER");
  check(clampSensitivity(static_cast<SensitivityPreset>(9)) == SENS_NORMAL,
        "clamp invalid -> NORMAL");

  check(std::strcmp(sensitivityName(SENS_GENTLE), "GENTLE") == 0, "name GENTLE");
  check(std::strcmp(sensitivityName(SENS_NORMAL), "NORMAL") == 0, "name NORMAL");
  check(std::strcmp(sensitivityName(SENS_HYPER), "HYPER") == 0, "name HYPER");
  check(std::strcmp(sensitivityName(static_cast<SensitivityPreset>(7)), "UNKNOWN") == 0,
        "name invalid UNKNOWN");

  const MotionThresholds hyper = thresholdsFor(SENS_HYPER);
  const MotionThresholds normal = thresholdsFor(SENS_NORMAL);
  const MotionThresholds gentle = thresholdsFor(SENS_GENTLE);
  const MotionThresholds clamped = thresholdsFor(static_cast<SensitivityPreset>(99));

  check(hyper.tapJerkGps < normal.tapJerkGps && normal.tapJerkGps < gentle.tapJerkGps,
        "HYPER < NORMAL < GENTLE tapJerkGps");
  check(hyper.tapLinG < normal.tapLinG && normal.tapLinG < gentle.tapLinG,
        "HYPER < NORMAL < GENTLE tapLinG");
  check(hyper.shakeMildLinG < normal.shakeMildLinG &&
            normal.shakeMildLinG < gentle.shakeMildLinG,
        "HYPER < NORMAL < GENTLE shakeMildLinG");
  check(hyper.shakeHardLinG < normal.shakeHardLinG &&
            normal.shakeHardLinG < gentle.shakeHardLinG,
        "HYPER < NORMAL < GENTLE shakeHardLinG");
  check(hyper.tiltTriggerNorm < normal.tiltTriggerNorm &&
            normal.tiltTriggerNorm < gentle.tiltTriggerNorm,
        "HYPER < NORMAL < GENTLE tiltTriggerNorm");
  check(hyper.spinDps < normal.spinDps && normal.spinDps < gentle.spinDps,
        "HYPER < NORMAL < GENTLE spinDps");
  check(hyper.deadzoneDeg < normal.deadzoneDeg && normal.deadzoneDeg < gentle.deadzoneDeg,
        "HYPER < NORMAL < GENTLE deadzoneDeg");
  check(hyper.rockMinTilt < normal.rockMinTilt && normal.rockMinTilt < gentle.rockMinTilt,
        "HYPER < NORMAL < GENTLE rockMinTilt");
  check(gentle.freefallG < normal.freefallG && normal.freefallG < hyper.freefallG,
        "freefallG GENTLE < NORMAL < HYPER (easier entry)");

  check(nearly(normal.tapJerkGps, 18.0f) && nearly(normal.tapLinG, 0.48f) &&
            nearly(normal.shakeMildLinG, 0.55f) && nearly(normal.shakeHardLinG, 1.35f) &&
            nearly(normal.tiltTriggerNorm, 0.38f) && nearly(normal.spinDps, 145.0f) &&
            nearly(normal.freefallG, 0.38f) && nearly(normal.deadzoneDeg, 4.0f) &&
            nearly(normal.rockMinTilt, 0.15f),
        "NORMAL matches firmware defaults");
  check(nearly(clamped.tapJerkGps, normal.tapJerkGps), "invalid preset uses NORMAL table");
}

void testAxisOrientations() {
  std::printf("CASE axis_orientations\n");

  check(MOUNT_COUNT == 6, "six mount presets");
  check(clampMount(MOUNT_FLAT) == MOUNT_FLAT, "clamp keeps FLAT");
  check(clampMount(static_cast<MountPreset>(12)) == MOUNT_FLAT, "clamp invalid -> FLAT");

  const char *names[MOUNT_COUNT] = {"FLAT",     "ROT90",          "ROT180",
                                    "ROT270",   "VERTICAL_FRONT", "VERTICAL_BACK"};
  for (uint8_t i = 0; i < MOUNT_COUNT; ++i) {
    const MountPreset m = static_cast<MountPreset>(i);
    check(std::strcmp(mountName(m), names[i]) == 0, names[i]);
  }
  check(std::strcmp(mountName(static_cast<MountPreset>(20)), "UNKNOWN") == 0,
        "mount invalid UNKNOWN");

  const float samples[][3] = {
      {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
      {0.3f, -0.7f, 0.5f}, {-1.2f, 0.4f, -0.8f}, {2.5f, -3.1f, 4.0f},
  };

  for (uint8_t i = 0; i < MOUNT_COUNT; ++i) {
    const MountPreset m = static_cast<MountPreset>(i);
    const AxisTransform t = transformForMount(m);
    check(t.sx == 1 || t.sx == -1, "sx is +/-1");
    check(t.sy == 1 || t.sy == -1, "sy is +/-1");
    check(t.sz == 1 || t.sz == -1, "sz is +/-1");

    for (const auto &s : samples) {
      float x = s[0];
      float y = s[1];
      float z = s[2];
      const float before = vecLen(x, y, z);
      applyAxisTransform(t, x, y, z);
      const float after = vecLen(x, y, z);
      char detail[96];
      std::snprintf(detail, sizeof(detail), "%s |v| %.6f -> %.6f", names[i], before, after);
      checkMsg(nearly(before, after, 1.0e-5f), "mount preserves |v|", detail);

      invertAxisTransform(t, x, y, z);
      std::snprintf(detail, sizeof(detail), "%s restored (%.4f,%.4f,%.4f)", names[i], x, y,
                    z);
      checkMsg(nearly(x, s[0]) && nearly(y, s[1]) && nearly(z, s[2]),
               "mount invert cleanly", detail);
    }
  }

  float x = 0.2f, y = -0.5f, z = 0.8f;
  applyAxisTransform(transformForMount(MOUNT_FLAT), x, y, z);
  check(nearly(x, 0.2f) && nearly(y, -0.5f) && nearly(z, 0.8f), "FLAT is identity");

  x = 1.0f;
  y = 0.0f;
  z = 0.0f;
  applyAxisTransform(transformForMount(MOUNT_ROT90), x, y, z);
  check(nearly(x, 0.0f) && nearly(y, -1.0f) && nearly(z, 0.0f), "ROT90 maps +X to -Y");

  x = 1.0f;
  y = 0.0f;
  z = 0.0f;
  applyAxisTransform(transformForMount(MOUNT_ROT180), x, y, z);
  check(nearly(x, -1.0f) && nearly(y, 0.0f) && nearly(z, 0.0f), "ROT180 maps +X to -X");

  x = 0.0f;
  y = 0.0f;
  z = 1.0f;
  applyAxisTransform(transformForMount(MOUNT_VERTICAL_FRONT), x, y, z);
  check(nearly(x, 0.0f) && nearly(y, 1.0f) && nearly(z, 0.0f),
        "VERTICAL_FRONT maps +Z gravity to +Y");
}

void testMotionMetrics() {
  std::printf("CASE motion_metrics\n");

  MotionMetrics m;
  check(nearly(m.peakAccelG, 0.0f) && m.totalGestures == 0 && m.shakeStreak == 0 &&
            m.longestStreak == 0,
        "constructor resets metrics");

  m.update(makeMotion(1.10f, 10.0f, 0.0f, 0.0f, GESTURE_NONE, 0, 0), 0.010f);
  check(nearly(m.peakAccelG, 1.10f), "peak G tracks first sample");
  check(m.activeMs == 10, "activeMs accumulates when not still");
  check(m.stillMs == 0, "stillMs stays 0 while moving");

  m.update(makeMotion(0.92f, 0.0f, 40.0f, 0.0f, GESTURE_NONE, 0, 80), 0.020f);
  check(nearly(m.peakAccelG, 1.10f), "peak G holds previous max");
  check(m.peakGyroDps > 39.0f && m.peakGyroDps < 41.0f, "peak gyro tracks |w|");
  check(m.stillMs == 20, "stillMs accumulates when still_ms > 0");

  m.update(makeMotion(2.40f, 0.0f, 0.0f, 90.0f, GESTURE_TAP, 1, 0), 0.005f);
  check(nearly(m.peakAccelG, 2.40f), "peak G updates to new max");
  check(m.tapCount == 1 && m.totalGestures == 1, "TAP counted");
  check(m.shakeStreak == 0, "tap clears shake streak");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TAP, 1, 0), 0.005f);
  check(m.tapCount == 1 && m.totalGestures == 1, "duplicate gesture_seq ignored");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_DOUBLE_TAP, 2, 0), 0.005f);
  check(m.tapCount == 2, "DOUBLE_TAP increments tapCount");

  m.update(makeMotion(1.2f, 0.0f, 0.0f, 0.0f, GESTURE_SHAKE_MILD, 3, 0), 0.005f);
  m.update(makeMotion(1.3f, 0.0f, 0.0f, 0.0f, GESTURE_SHAKE_HARD, 4, 0), 0.005f);
  m.update(makeMotion(1.1f, 0.0f, 0.0f, 0.0f, GESTURE_SHAKE_MILD, 5, 0), 0.005f);
  check(m.shakeCount == 3, "shakeCount includes mild and hard");
  check(m.shakeStreak == 3 && m.longestStreak == 3, "shake streak grows");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TILT_LEFT, 6, 0), 0.005f);
  check(m.tiltCount == 1 && m.shakeStreak == 0, "tilt breaks shake streak");
  check(m.longestStreak == 3, "longestStreak retained after break");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TILT_RIGHT, 7, 0), 0.005f);
  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TILT_FORWARD, 8, 0), 0.005f);
  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TILT_BACK, 9, 0), 0.005f);
  check(m.tiltCount == 4, "all four tilts counted");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_FLIP_UPSIDE_DOWN, 10, 0), 0.005f);
  check(m.flipCount == 1, "flip counted");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_SPIN_CW, 11, 0), 0.005f);
  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_SPIN_CCW, 12, 0), 0.005f);
  check(m.spinCount == 2, "both spin directions counted");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_SHAKE_MILD, 13, 0), 0.005f);
  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_SHAKE_MILD, 14, 0), 0.005f);
  check(m.shakeStreak == 2 && m.longestStreak == 3, "new streak shorter than longest");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_FREEFALL, 15, 0), 0.005f);
  check(m.totalGestures == 15, "other gestures still increment totalGestures");
  check(m.shakeStreak == 0, "non-shake default clears streak");

  const uint32_t gesturesBeforeZeroDt = m.totalGestures;
  m.update(makeMotion(3.0f, 0.0f, 0.0f, 0.0f, GESTURE_TAP, 16, 0), 0.0f);
  check(nearly(m.peakAccelG, 3.0f), "peak G updates even with dt=0");
  check(m.totalGestures == gesturesBeforeZeroDt + 1, "gesture counted with dt=0");

  m.reset();
  check(nearly(m.peakAccelG, 0.0f) && nearly(m.peakGyroDps, 0.0f) && m.totalGestures == 0 &&
            m.shakeCount == 0 && m.tapCount == 0 && m.flipCount == 0 && m.tiltCount == 0 &&
            m.spinCount == 0 && m.activeMs == 0 && m.stillMs == 0 && m.shakeStreak == 0 &&
            m.longestStreak == 0,
        "reset clears peaks, counts, and streaks");

  m.update(makeMotion(1.0f, 0.0f, 0.0f, 0.0f, GESTURE_TAP, 1, 0), 0.005f);
  check(m.tapCount == 1, "seq tracking restarts after reset");
}

void testCalibrationStore() {
  std::printf("CASE calibration_store\n");

  const uint8_t kVec[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  uint32_t crc = 0xFFFFFFFFu;
  crc = crc32Update(crc, kVec, sizeof(kVec));
  crc ^= 0xFFFFFFFFu;
  check(crc == 0xCBF43926u, "CRC32 IEEE check vector 123456789");

  PersistedConfig def = defaultConfig();
  check(def.magic == kConfigMagic && def.version == kConfigVersion, "default magic/version");
  check(validateConfig(def), "defaultConfig is CRC-valid");
  check(def.crc32 == computeConfigCrc(def), "default CRC matches payload");
  check(def.volPct == static_cast<int16_t>(AUDIO_INIT_VOL), "default volume");
  check(def.sensPreset == static_cast<uint8_t>(SENS_NORMAL), "default sensitivity");
  check(def.mountPreset == static_cast<uint8_t>(MOUNT_FLAT), "default mount");

  PersistedConfig bad = def;
  bad.magic ^= 1u;
  check(!validateConfig(bad), "reject bad magic");
  bad = def;
  bad.version = 99;
  check(!validateConfig(bad), "reject bad version");
  bad = def;
  bad.crc32 ^= 0xA5A5A5A5u;
  check(!validateConfig(bad), "reject CRC mismatch");
  bad = def;
  bad.volPct = 140;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject out-of-range volume even with matching CRC");
  bad = def;
  bad.sensPreset = 9;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject invalid sensitivity");
  bad = def;
  bad.mountPreset = 9;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject invalid mount");
  bad = def;
  bad.spiMhz = 12;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject unsupported SPI MHz");
  bad = def;
  bad.rotation = 7;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject invalid rotation");
  bad = def;
  bad.hudEnabled = 2;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject invalid HUD flag");
  bad = def;
  bad.invert = 3;
  bad.crc32 = computeConfigCrc(bad);
  check(!validateConfig(bad), "reject invalid invert flag");

  PersistedConfig mutated = def;
  mutated.gxBias = 0.125f;
  mutated.gyBias = -0.050f;
  mutated.gzBias = 0.010f;
  mutated.volPct = 55;
  mutated.sensPreset = static_cast<uint8_t>(SENS_HYPER);
  mutated.mountPreset = static_cast<uint8_t>(MOUNT_ROT90);
  mutated.hudEnabled = 1;
  mutated.spiMhz = 40;
  mutated.rotation = 3;
  mutated.invert = 0;
  const PersistedConfig sealed = sealedConfig(mutated);
  check(validateConfig(sealed), "sealedConfig produces a valid blob");
  check(sealed.gxBias == mutated.gxBias && sealed.volPct == 55, "seal keeps payload");

  CalibrationStore store;
  PersistedConfig loaded{};
  check(!store.load(loaded), "empty host store load fails");
  check(validateConfig(loaded), "failed load still returns defaultConfig");
  check(loaded.volPct == def.volPct, "failed load volume is default");

  check(store.save(mutated), "host save accepts valid payload");
  PersistedConfig roundTrip{};
  check(store.load(roundTrip), "host load succeeds after save");
  check(roundTrip.volPct == 55 && roundTrip.sensPreset == mutated.sensPreset &&
            roundTrip.mountPreset == mutated.mountPreset && roundTrip.hudEnabled == 1 &&
            roundTrip.spiMhz == 40 && roundTrip.rotation == 3 && roundTrip.invert == 0 &&
            nearly(roundTrip.gxBias, 0.125f) && nearly(roundTrip.gyBias, -0.050f) &&
            nearly(roundTrip.gzBias, 0.010f),
        "round-trip preserves every field");
  check(validateConfig(roundTrip), "loaded blob remains CRC-valid");

  PersistedConfig invalid = mutated;
  invalid.volPct = -4;
  check(!store.save(invalid), "save rejects invalid volume");
  PersistedConfig afterReject{};
  check(store.load(afterReject) && afterReject.volPct == 55,
        "failed save leaves previous blob intact");

  check(store.clear(), "host clear succeeds");
  PersistedConfig afterClear{};
  check(!store.load(afterClear), "load after clear fails");
  check(afterClear.volPct == def.volPct && afterClear.sensPreset == def.sensPreset,
        "clear restores defaults on next load");

  check(store.save(def), "save defaults after clear");
  check(store.load(loaded) && loaded.crc32 == def.crc32, "reload defaults");
}

}  // namespace

int main() {
  std::printf("TotoroBuddy motion profiles / mounts / metrics / calibration tests\n");
  testMotionProfiles();
  testAxisOrientations();
  testMotionMetrics();
  testCalibrationStore();
  std::printf("\n==== SUMMARY  pass=%d  fail=%d  total=%d ====\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
