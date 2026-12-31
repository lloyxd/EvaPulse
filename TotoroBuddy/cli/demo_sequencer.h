/*
  EvaPulse TotoroBuddy — hands-free showcase sequencer.
  Cycles curated motion + interaction + sound acts so display, IMU, and
  speaker can be demoed without touching the Serial CLI.
  Pure C++17; no heap, no Arduino headers.
*/
#pragma once

#include "../app_types.h"

#include <stdint.h>

namespace totoro {

static constexpr float kDemoActSeconds = 3.5f;

struct DemoStep {
  uint8_t actIndex;
  uint8_t actCount;
  const char *title;
  TrioScene scene;
  SfxId sfx;
  MotionGesture gesture;
  WeatherMood weather;
  float gestureIntensity;
  bool playSfx;
  bool injectGesture;
};

class DemoSequencer {
public:
  static constexpr uint8_t kActCount = 11;

  DemoSequencer() { reset(); }

  void start() {
    reset();
    active_ = true;
    pendingEnter_ = true;
  }

  void stop() {
    active_ = false;
    pendingEnter_ = false;
    elapsedSec_ = 0.0f;
  }

  bool isActive() const { return active_; }

  uint8_t currentAct() const { return actIndex_; }

  float elapsedSec() const { return elapsedSec_; }

  const DemoStep &currentStep() const { return acts_[actIndex_]; }

  // Advances time. Returns true when a showcase act is entered (including the
  // first act after start()). `stepOut` is filled on every call while active.
  bool update(float dtSec, DemoStep &stepOut) {
    if (!active_) {
      stepOut = DemoStep{};
      stepOut.title = "idle";
      return false;
    }
    if (dtSec < 0.0f) dtSec = 0.0f;

    bool entered = false;
    if (pendingEnter_) {
      pendingEnter_ = false;
      elapsedSec_ = 0.0f;
      entered = true;
    } else {
      elapsedSec_ += dtSec;
      if (elapsedSec_ >= kDemoActSeconds) {
        elapsedSec_ -= kDemoActSeconds;
        if (elapsedSec_ >= kDemoActSeconds) elapsedSec_ = 0.0f;
        actIndex_ = (uint8_t)((actIndex_ + 1u) % kActCount);
        entered = true;
      }
    }

    stepOut = acts_[actIndex_];
    return entered;
  }

  static const DemoStep *acts() { return acts_; }

private:
  void reset() {
    active_ = false;
    pendingEnter_ = false;
    actIndex_ = 0;
    elapsedSec_ = 0.0f;
  }

  static const DemoStep acts_[kActCount];

  bool active_;
  bool pendingEnter_;
  uint8_t actIndex_;
  float elapsedSec_;
};

inline const DemoStep DemoSequencer::acts_[DemoSequencer::kActCount] = {
    {0, DemoSequencer::kActCount, "Boot Chime", SCENE_FREE_ROAM, SFX_BOOT_CHIME,
     GESTURE_NONE, WEATHER_SUNNY, 0.0f, true, false},
    {1, DemoSequencer::kActCount, "Parade", SCENE_PARADE, SFX_TRIO_OCARINA,
     GESTURE_NONE, WEATHER_SUNNY, 0.0f, true, false},
    {2, DemoSequencer::kActCount, "Umbrella Rain", SCENE_UMBRELLA_RAIN, SFX_RAIN_DROP,
     GESTURE_NONE, WEATHER_RAINY, 0.0f, true, false},
    {3, DemoSequencer::kActCount, "Belly Bounce", SCENE_BELLY_BOUNCE, SFX_BELLY_BOUNCE,
     GESTURE_NONE, WEATHER_SUNNY, 0.0f, true, false},
    {4, DemoSequencer::kActCount, "Tap Jump Wave", SCENE_FREE_ROAM, SFX_TAP_BOING,
     GESTURE_TAP, WEATHER_BREEZY, 1.0f, true, true},
    {5, DemoSequencer::kActCount, "Peek-a-Boo Chain", SCENE_PEEKABOO_CHAIN, SFX_CHU_CHIRP,
     GESTURE_NONE, WEATHER_SUNNY, 0.0f, true, false},
    {6, DemoSequencer::kActCount, "Ball Pass", SCENE_BALL_PASS, SFX_CHIBI_SQUEAK,
     GESTURE_NONE, WEATHER_BREEZY, 0.0f, true, false},
    {7, DemoSequencer::kActCount, "Spin Vortex", SCENE_SPIN_VORTEX, SFX_SPIN_TWIRL,
     GESTURE_SPIN_CW, WEATHER_TWILIGHT, 1.0f, true, true},
    {8, DemoSequencer::kActCount, "Seed Dance", SCENE_SEED_DANCE, SFX_SEED_DANCE,
     GESTURE_NONE, WEATHER_SUNNY, 0.0f, true, false},
    {9, DemoSequencer::kActCount, "Earthquake Roar", SCENE_EARTHQUAKE, SFX_SHAKE_EARTHQUAKE,
     GESTURE_SHAKE_HARD, WEATHER_TWILIGHT, 1.0f, true, true},
    {10, DemoSequencer::kActCount, "Cozy Nap", SCENE_COZY_NAP, SFX_COZY_PURR,
     GESTURE_STILL_SLEEP, WEATHER_STARRY_NIGHT, 0.4f, true, true},
};

}  // namespace totoro
