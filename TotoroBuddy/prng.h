/*
  EvaPulse TotoroBuddy — deterministic XorShift64 PRNG (matching LinkClick rng.rs).
*/
#pragma once

#include <stdint.h>

namespace totoro {

class Rng {
public:
  explicit Rng(uint64_t seed = 0x544F544F524F3031ULL)
      : state_(seed ? seed : 0x9E3779B97F4A7C15ULL) {}

  void seed(uint64_t s) {
    state_ = s ? s : 0x9E3779B97F4A7C15ULL;
  }

  uint64_t nextU64() {
    uint64_t x = state_;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    state_ = x;
    return x;
  }

  uint32_t nextU32() {
    return (uint32_t)(nextU64() >> 32);
  }

  // Uniform float in [0.0f, 1.0f)
  float nextFloat() {
    return (float)(nextU64() >> 40) * (1.0f / 16777216.0f);
  }

  // Uniform float in [lo, hi]
  float rangeFloat(float lo, float hi) {
    return lo + (hi - lo) * nextFloat();
  }

  // Uniform integer in [lo, hi] inclusive
  int32_t rangeInt(int32_t lo, int32_t hi) {
    if (hi <= lo) return lo;
    uint32_t span = (uint32_t)(hi - lo + 1);
    return lo + (int32_t)(nextU32() % span);
  }

  bool chance(float p) {
    if (p <= 0.0f) return false;
    if (p >= 1.0f) return true;
    return nextFloat() < p;
  }

private:
  uint64_t state_;
};

}  // namespace totoro
