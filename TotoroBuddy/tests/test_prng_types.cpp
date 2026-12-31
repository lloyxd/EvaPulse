/*
  Host C++17 tests for TotoroBuddy Rng (XorShift64) and app_types name tables.
*/
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "app_types.h"
#include "prng.h"

using namespace totoro;

static int gPass = 0;
static int gFail = 0;

#define CHECK(cond, name)                                                      \
  do {                                                                         \
    if (cond) {                                                                \
      ++gPass;                                                                 \
    } else {                                                                   \
      ++gFail;                                                                 \
      std::printf("FAIL: %s  (%s:%d)\n", name, __FILE__, __LINE__);             \
    }                                                                          \
  } while (0)

static constexpr uint64_t kZeroSeedFallback = 0x9E3779B97F4A7C15ULL;
static constexpr uint64_t kDefaultSeed = 0x544F544F524F3031ULL;

static void testDeterminism() {
  Rng a(0xC0FFEEULL);
  Rng b(0xC0FFEEULL);
  bool same = true;
  for (int i = 0; i < 256; ++i) {
    if (a.nextU64() != b.nextU64()) same = false;
  }
  CHECK(same, "same seed produces identical nextU64 stream");

  Rng c(0xC0FFEEULL);
  Rng d(0xC0FFEEULL);
  bool sameF = true;
  bool sameI = true;
  for (int i = 0; i < 128; ++i) {
    if (c.nextFloat() != d.nextFloat()) sameF = false;
    if (c.rangeInt(-20, 20) != d.rangeInt(-20, 20)) sameI = false;
  }
  CHECK(sameF, "same seed produces identical nextFloat stream");
  CHECK(sameI, "same seed produces identical rangeInt stream");

  Rng e(1);
  Rng f(2);
  CHECK(e.nextU64() != f.nextU64(), "different seeds diverge on first draw");

  Rng g;
  Rng h(kDefaultSeed);
  CHECK(g.nextU64() == h.nextU64(), "default constructor uses documented seed");
}

static void testZeroSeedFallback() {
  Rng z(0);
  Rng fb(kZeroSeedFallback);
  bool match = true;
  for (int i = 0; i < 64; ++i) {
    if (z.nextU64() != fb.nextU64()) match = false;
  }
  CHECK(match, "constructor seed 0 falls back to golden-ratio constant");

  Rng live(0x123456789ABCDEF0ULL);
  live.seed(0);
  Rng fb2(kZeroSeedFallback);
  bool reseed = true;
  for (int i = 0; i < 64; ++i) {
    if (live.nextU64() != fb2.nextU64()) reseed = false;
  }
  CHECK(reseed, "seed(0) also applies the zero-seed fallback");

  Rng nonzero(0);
  nonzero.seed(42);
  Rng expect(42);
  CHECK(nonzero.nextU64() == expect.nextU64(), "nonzero reseed is honored");
}

static void testNextFloatRange() {
  Rng rng(0xA11CEULL);
  bool inRange = true;
  bool sawLow = false;
  bool sawHigh = false;
  float minV = 1.0f;
  float maxV = 0.0f;
  for (int i = 0; i < 20000; ++i) {
    const float v = rng.nextFloat();
    if (!(v >= 0.0f && v < 1.0f) || !std::isfinite(v)) inRange = false;
    if (v < minV) minV = v;
    if (v > maxV) maxV = v;
    if (v < 0.05f) sawLow = true;
    if (v > 0.95f) sawHigh = true;
  }
  CHECK(inRange, "nextFloat stays in [0, 1)");
  CHECK(minV >= 0.0f, "nextFloat min is >= 0");
  CHECK(maxV < 1.0f, "nextFloat max is < 1");
  CHECK(sawLow, "nextFloat reaches the low tail");
  CHECK(sawHigh, "nextFloat reaches the high tail");

  Rng unit(7);
  const uint64_t raw = unit.nextU64();
  Rng replay(7);
  const float f = replay.nextFloat();
  const float expect =
      static_cast<float>(raw >> 40) * (1.0f / 16777216.0f);
  CHECK(f == expect, "nextFloat uses the top 24 bits of nextU64");
}

static void testRangeIntBoundsAndUniformity() {
  Rng rng(0xBEEFULL);
  bool inBounds = true;
  int hist[10] = {};
  constexpr int kDraws = 10000;
  for (int i = 0; i < kDraws; ++i) {
    const int32_t v = rng.rangeInt(0, 9);
    if (v < 0 || v > 9) inBounds = false;
    else hist[v] += 1;
  }
  CHECK(inBounds, "rangeInt(0,9) stays inside inclusive bounds");

  bool allHit = true;
  bool uniform = true;
  // Expected 1000 per bucket. Allow a wide but still meaningful band.
  for (int b = 0; b < 10; ++b) {
    if (hist[b] == 0) allHit = false;
    if (hist[b] < 800 || hist[b] > 1200) uniform = false;
  }
  CHECK(allHit, "rangeInt hits every bucket across 10000 draws");
  CHECK(uniform, "rangeInt buckets stay within 20% of uniform expectation");

  double chi = 0.0;
  const double expected = static_cast<double>(kDraws) / 10.0;
  for (int b = 0; b < 10; ++b) {
    const double d = static_cast<double>(hist[b]) - expected;
    chi += (d * d) / expected;
  }
  // df=9, p=0.001 critical value is ~27.88; 40 leaves headroom without
  // accepting a badly skewed generator.
  CHECK(chi < 40.0, "rangeInt chi-square stays below 40");

  Rng signedRng(99);
  bool signedOk = true;
  bool sawNeg = false;
  bool sawPos = false;
  for (int i = 0; i < 2000; ++i) {
    const int32_t v = signedRng.rangeInt(-5, 5);
    if (v < -5 || v > 5) signedOk = false;
    if (v < 0) sawNeg = true;
    if (v > 0) sawPos = true;
  }
  CHECK(signedOk, "rangeInt supports negative inclusive bounds");
  CHECK(sawNeg && sawPos, "signed rangeInt covers both sides of zero");

  Rng collapse(3);
  CHECK(collapse.rangeInt(7, 7) == 7, "rangeInt with lo==hi returns lo");
  CHECK(collapse.rangeInt(9, 2) == 9, "rangeInt with hi<lo returns lo");
}

static void testChanceExtremes() {
  Rng rng(0x51A7EULL);
  bool never = true;
  bool always = true;
  for (int i = 0; i < 5000; ++i) {
    if (rng.chance(0.0f)) never = false;
    if (!rng.chance(1.0f)) always = false;
  }
  CHECK(never, "chance(0) is always false");
  CHECK(always, "chance(1) is always true");
  CHECK(!rng.chance(-0.5f), "chance(negative) is false");
  CHECK(rng.chance(1.5f), "chance(>1) is true");

  Rng mid(123);
  int hits = 0;
  for (int i = 0; i < 10000; ++i) {
    if (mid.chance(0.5f)) ++hits;
  }
  CHECK(hits > 4500 && hits < 5500, "chance(0.5) is near 50% over 10000 draws");
}

static bool isNonEmpty(const char *s) {
  return s != nullptr && s[0] != '\0';
}

static void testGestureNames() {
  std::set<std::string> seen;
  bool allNamed = true;
  for (int i = 0; i < GESTURE_COUNT; ++i) {
    const char *name = gestureName(static_cast<MotionGesture>(i));
    if (!isNonEmpty(name)) allNamed = false;
    else seen.insert(name);
  }
  CHECK(allNamed, "gestureName is non-empty for every valid enum");
  CHECK(static_cast<int>(seen.size()) == GESTURE_COUNT,
        "gestureName strings are distinct");
  CHECK(std::strcmp(gestureName(GESTURE_NONE), "NONE") == 0,
        "gestureName(GESTURE_NONE)");
  CHECK(std::strcmp(gestureName(GESTURE_STILL_SLEEP), "SLEEP") == 0,
        "gestureName(GESTURE_STILL_SLEEP)");
  CHECK(std::strcmp(gestureName(GESTURE_COUNT), "UNKNOWN") == 0,
        "gestureName(GESTURE_COUNT) is UNKNOWN");
  CHECK(std::strcmp(gestureName(static_cast<MotionGesture>(255)), "UNKNOWN") == 0,
        "gestureName(out of range) is UNKNOWN");
}

static void testSceneNames() {
  std::set<std::string> seen;
  bool allNamed = true;
  for (int i = 0; i < SCENE_COUNT; ++i) {
    const char *name = sceneName(static_cast<TrioScene>(i));
    if (!isNonEmpty(name)) allNamed = false;
    else seen.insert(name);
  }
  CHECK(allNamed, "sceneName is non-empty for every valid enum");
  CHECK(static_cast<int>(seen.size()) == SCENE_COUNT,
        "sceneName strings are distinct");
  CHECK(std::strcmp(sceneName(SCENE_FREE_ROAM), "FREE_ROAM") == 0,
        "sceneName(SCENE_FREE_ROAM)");
  CHECK(std::strcmp(sceneName(SCENE_COZY_NAP), "COZY_NAP") == 0,
        "sceneName(SCENE_COZY_NAP)");
  CHECK(std::strcmp(sceneName(SCENE_COUNT), "UNKNOWN") == 0,
        "sceneName(SCENE_COUNT) is UNKNOWN");
  CHECK(std::strcmp(sceneName(static_cast<TrioScene>(200)), "UNKNOWN") == 0,
        "sceneName(out of range) is UNKNOWN");
}

static void testSfxNames() {
  std::set<std::string> seen;
  bool allNamed = true;
  for (int i = 0; i < SFX_COUNT; ++i) {
    const char *name = sfxName(static_cast<SfxId>(i));
    if (!isNonEmpty(name)) allNamed = false;
    else seen.insert(name);
  }
  CHECK(allNamed, "sfxName is non-empty for every valid enum");
  CHECK(static_cast<int>(seen.size()) == SFX_COUNT,
        "sfxName strings are distinct");
  CHECK(std::strcmp(sfxName(SFX_NONE), "none") == 0, "sfxName(SFX_NONE)");
  CHECK(std::strcmp(sfxName(SFX_LAND_THUD), "land") == 0,
        "sfxName(SFX_LAND_THUD)");
  // sfxName uses a lowercase sentinel in app_types.h.
  CHECK(std::strcmp(sfxName(SFX_COUNT), "unknown") == 0,
        "sfxName(SFX_COUNT) is unknown");
  CHECK(std::strcmp(sfxName(static_cast<SfxId>(255)), "unknown") == 0,
        "sfxName(out of range) is unknown");
}

int main() {
  testDeterminism();
  testZeroSeedFallback();
  testNextFloatRange();
  testRangeIntBoundsAndUniformity();
  testChanceExtremes();
  testGestureNames();
  testSceneNames();
  testSfxNames();

  const int total = gPass + gFail;
  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, total);
  std::printf("test_prng_types: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
