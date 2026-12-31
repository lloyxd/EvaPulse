/*
  EvaPulse TotoroBuddy — live Trio friendship / mood dynamics.
  Pure C++17, zero heap: tracks excitement, coziness, playfulness, dizzy,
  bond level, and combo streak from gestures and physics collisions.
*/
#pragma once

#include "../app_types.h"

#include <cmath>
#include <cstdint>

namespace totoro {

#ifndef TOTORO_SANITIZE_FINITE_DEFINED
#define TOTORO_SANITIZE_FINITE_DEFINED
inline float sanitizeFinite(float v, float fallback = 0.0f) {
  return std::isfinite(v) ? v : fallback;
}
#endif

class FriendshipSystem {
public:
  FriendshipSystem() { reset(); }

  void reset() {
    excitement_ = 0.32f;
    coziness_ = 0.42f;
    playfulness_ = 0.34f;
    dizzy_ = 0.0f;
    bondLevel_ = 14.0f;
    comboStreak_ = 0;
    idleSec_ = 0.0f;
  }

  void onGesture(MotionGesture g, float intensity = 0.75f) {
    if (g == GESTURE_NONE || static_cast<uint8_t>(g) >= GESTURE_COUNT) return;

    float mag = sanitizeFinite(intensity, 0.75f);
    if (mag < 0.15f) mag = 0.15f;
    if (mag > 1.0f) mag = 1.0f;

    idleSec_ = 0.0f;
    if (g != GESTURE_STILL_SLEEP) {
      if (comboStreak_ < 65535u) ++comboStreak_;
    }

    switch (g) {
      case GESTURE_TAP:
        bump(playfulness_, 0.12f * mag);
        bump(excitement_, 0.08f * mag);
        bumpBond(0.35f);
        break;
      case GESTURE_DOUBLE_TAP:
        bump(playfulness_, 0.18f * mag);
        bump(excitement_, 0.14f * mag);
        bumpBond(0.55f);
        break;
      case GESTURE_SHAKE_MILD:
        bump(excitement_, 0.16f * mag);
        bump(playfulness_, 0.10f * mag);
        bump(dizzy_, 0.08f * mag);
        bumpBond(0.40f);
        break;
      case GESTURE_SHAKE_HARD:
        bump(excitement_, 0.28f * mag);
        bump(playfulness_, 0.12f * mag);
        bump(dizzy_, 0.22f * mag);
        bump(coziness_, -0.10f);
        bumpBond(0.50f);
        break;
      case GESTURE_TILT_LEFT:
      case GESTURE_TILT_RIGHT:
        bump(playfulness_, 0.09f * mag);
        bump(excitement_, 0.06f * mag);
        bumpBond(0.20f);
        break;
      case GESTURE_TILT_FORWARD:
        bump(coziness_, 0.12f * mag);
        bump(excitement_, 0.04f * mag);
        bumpBond(0.30f);
        break;
      case GESTURE_TILT_BACK:
        bump(playfulness_, 0.14f * mag);
        bump(excitement_, 0.08f * mag);
        bumpBond(0.35f);
        break;
      case GESTURE_FLIP_UPSIDE_DOWN:
        bump(dizzy_, 0.36f * mag);
        bump(excitement_, 0.18f * mag);
        bump(playfulness_, 0.10f * mag);
        bumpBond(0.45f);
        break;
      case GESTURE_SPIN_CW:
      case GESTURE_SPIN_CCW:
        bump(dizzy_, 0.42f * mag);
        bump(playfulness_, 0.14f * mag);
        bump(excitement_, 0.16f * mag);
        bumpBond(0.50f);
        break;
      case GESTURE_FREEFALL:
        bump(excitement_, 0.22f * mag);
        bump(dizzy_, 0.16f * mag);
        bump(playfulness_, 0.10f * mag);
        bumpBond(0.40f);
        break;
      case GESTURE_GENTLE_ROCK:
        bump(coziness_, 0.22f * mag);
        bump(excitement_, -0.08f);
        bump(dizzy_, -0.12f);
        bump(playfulness_, -0.04f);
        bumpBond(0.60f);
        comboStreak_ = 0;
        break;
      case GESTURE_STILL_SLEEP:
        bump(coziness_, 0.30f);
        bump(excitement_, -0.16f);
        bump(playfulness_, -0.12f);
        bump(dizzy_, -0.20f);
        bumpBond(0.25f);
        comboStreak_ = 0;
        break;
      default:
        break;
    }

    sanitizeMood();
  }

  void onBellyBounce() {
    idleSec_ = 0.0f;
    if (comboStreak_ < 65535u) ++comboStreak_;
    bump(excitement_, 0.22f);
    bump(playfulness_, 0.18f);
    bump(coziness_, 0.06f);
    bumpBond(1.40f);
  }

  void onBuddyBump() {
    idleSec_ = 0.0f;
    if (comboStreak_ < 65535u) ++comboStreak_;
    bump(playfulness_, 0.16f);
    bump(excitement_, 0.10f);
    bumpBond(0.85f);
  }

  void update(float dtSec) {
    float dt = sanitizeFinite(dtSec, 0.0f);
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 1.0f) dt = 1.0f;
    if (dt <= 0.0f) {
      sanitizeMood();
      return;
    }

    idleSec_ = sanitizeFinite(idleSec_ + dt);
    if (idleSec_ > 2.5f) comboStreak_ = 0;

    excitement_ = approach(excitement_, 0.28f, 0.18f * dt);
    coziness_ = approach(coziness_, 0.44f, 0.12f * dt);
    playfulness_ = approach(playfulness_, 0.30f, 0.14f * dt);
    dizzy_ = approach(dizzy_, 0.0f, 0.38f * dt);

    if (idleSec_ > 1.2f) {
      bump(coziness_, 0.06f * dt);
      bump(excitement_, -0.04f * dt);
    }

    sanitizeMood();
  }

  float excitement() const { return excitement_; }
  float coziness() const { return coziness_; }
  float playfulness() const { return playfulness_; }
  float dizzy() const { return dizzy_; }
  float bondLevel() const { return bondLevel_; }
  uint16_t comboStreak() const { return comboStreak_; }

  const char *moodLabel() const {
    if (dizzy_ >= 0.55f) return "DIZZY";
    if (excitement_ >= 0.82f && playfulness_ >= 0.52f) return "ECSTATIC";
    if (coziness_ >= 0.72f && excitement_ < 0.38f) return "SLEEPY";
    if (playfulness_ >= 0.58f) return "PLAYFUL";
    if (coziness_ >= 0.62f) return "COZY";
    return "CURIOUS";
  }

private:
  static float clampf(float v, float lo, float hi) {
    v = sanitizeFinite(v, lo);
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
  }

  static float clamp01(float v) { return clampf(v, 0.0f, 1.0f); }

  static float approach(float value, float target, float step) {
    value = sanitizeFinite(value, target);
    step = sanitizeFinite(step);
    if (step < 0.0f) step = 0.0f;
    if (value < target) {
      value += step;
      if (value > target) value = target;
    } else if (value > target) {
      value -= step;
      if (value < target) value = target;
    }
    return value;
  }

  static void bump(float &value, float delta) {
    value = clamp01(sanitizeFinite(value) + sanitizeFinite(delta));
  }

  void bumpBond(float delta) {
    bondLevel_ = clampf(sanitizeFinite(bondLevel_, 14.0f) + sanitizeFinite(delta), 0.0f, 100.0f);
  }

  void sanitizeMood() {
    excitement_ = clamp01(excitement_);
    coziness_ = clamp01(coziness_);
    playfulness_ = clamp01(playfulness_);
    dizzy_ = clamp01(dizzy_);
    bondLevel_ = clampf(bondLevel_, 0.0f, 100.0f);
    idleSec_ = sanitizeFinite(idleSec_);
    if (idleSec_ < 0.0f) idleSec_ = 0.0f;
  }

  float excitement_ = 0.32f;
  float coziness_ = 0.42f;
  float playfulness_ = 0.34f;
  float dizzy_ = 0.0f;
  float bondLevel_ = 14.0f;
  uint16_t comboStreak_ = 0;
  float idleSec_ = 0.0f;
};

}  // namespace totoro
