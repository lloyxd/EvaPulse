/*
  EvaPulse TotoroBuddy — host unit tests for MPU-6500/6050 burst corruption
  guards, calibration magnitude validation, and unrolled dirty-strip hashing.
*/

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "app_types.h"
#include "motion/mpu6050_driver.h"
#include "gfx/dirty_strip_tracker.h"
#include "gfx/hud_overlay.h"

using namespace totoro;

static int gPass = 0;
static int gFail = 0;

static void check(bool cond, const char *msg) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", msg);
  }
}

static void testBurstCorruptionGuard() {
  uint8_t allZero[14] = {};
  check(Mpu6050Driver::isCorruptedBurst14(allZero), "all-0x00 burst rejected");

  uint8_t allFF[14];
  for (int i = 0; i < 14; ++i) allFF[i] = 0xFF;
  check(Mpu6050Driver::isCorruptedBurst14(allFF), "all-0xFF burst rejected");

  // Reproduces real ESP-IDF 5.x + MPU-6500 repeated-START latched burst (0xC0C0)
  uint8_t latched[14] = {
    0x94, 0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00
  };
  check(Mpu6050Driver::isCorruptedBurst14(latched), "frozen ay==az==temp burst rejected");

  // Normal stationary desk sample: ax=0.02g, ay=0.01g, az=1.00g, temp=35.6C
  uint8_t valid[14] = {
    0x00, 0x52, 0x00, 0x28, 0x10, 0x00, 0x13, 0x08,
    0x00, 0x04, 0xFF, 0xFC, 0x00, 0x02
  };
  check(!Mpu6050Driver::isCorruptedBurst14(valid), "healthy 1g stationary burst accepted");

  // Inverted upside-down sample: az=-1.00g
  uint8_t upside[14] = {
    0x00, 0x10, 0xFF, 0xF0, 0xF0, 0x00, 0x12, 0x80,
    0x00, 0x01, 0x00, 0x02, 0xFF, 0xFE
  };
  check(!Mpu6050Driver::isCorruptedBurst14(upside), "healthy upside-down burst accepted");

  check(Mpu6050Driver::isCorruptedBurst14(nullptr), "null burst rejected");
}

static void testCalibrationMagBounds() {
  check(Mpu6050Driver::isCalibrationMagValid(1.00f), "1.00g calibration accepted");
  check(Mpu6050Driver::isCalibrationMagValid(0.50f), "0.50g lower bound accepted");
  check(Mpu6050Driver::isCalibrationMagValid(1.60f), "1.60g upper bound accepted");
  check(!Mpu6050Driver::isCalibrationMagValid(0.49f), "0.49g below lower bound rejected");
  check(!Mpu6050Driver::isCalibrationMagValid(8.763f), "8.763g corrupted cal rejected");
  check(!Mpu6050Driver::isCalibrationMagValid(0.0f), "0g rejected");
  check(!Mpu6050Driver::isCalibrationMagValid(std::numeric_limits<float>::quiet_NaN()), "NaN rejected");
  check(!Mpu6050Driver::isCalibrationMagValid(std::numeric_limits<float>::infinity()), "Inf rejected");
}

static void testUnrolledDirtyHashAndHudBadge() {
  DirtyStripTracker tracker;
  tracker.invalidateAll();
  tracker.beginFrame();

  std::vector<uint16_t> strip(SCREEN_W * DirtyStripTracker::STRIP_H, 0x1234u);
  check(tracker.stripChanged(0, strip.data(), strip.size()), "first frame dirty");

  tracker.beginFrame();
  check(!tracker.stripChanged(0, strip.data(), strip.size()), "identical strip skipped");

  // Flip single pixels across every remainder mod 4 (0, 1, 2, 3) plus last pixel
  const size_t probes[] = {0, 1, 2, 3, 17, 511, strip.size() - 1};
  for (size_t idx : probes) {
    strip[idx] ^= 0x0001u;
    tracker.beginFrame();
    check(tracker.stripChanged(0, strip.data(), strip.size()), "1-bit pixel flip detected");
    tracker.beginFrame();
    check(!tracker.stripChanged(0, strip.data(), strip.size()), "settled after 1-bit flip");
  }

  // Verify 16-char HUD badge fits full "BELLY BOUNCE" and integer FPS quantization
  HudOverlay hud;
  hud.setBadge("BELLY BOUNCE");
  hud.setFps(23.7f);
  std::vector<uint16_t> topStrip(SCREEN_W * 16, 0x0000u);
  hud.renderToStrip(topStrip.data(), 0, 16, SCREEN_W);
  int nonZero = 0;
  for (uint16_t px : topStrip) {
    if (px != 0) ++nonZero;
  }
  check(nonZero > 120, "16-char BELLY BOUNCE pill + shadowed FPS renders crisply");
}

int main() {
  testBurstCorruptionGuard();
  testCalibrationMagBounds();
  testUnrolledDirtyHashAndHudBadge();
  std::printf("MPU_GUARD_RESULT pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
