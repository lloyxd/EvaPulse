/*
  EvaPulse TotoroBuddy — table-driven gesture → scene / SFX / weather mapper.
  Pure C++17, zero heap: every MotionGesture has a clean lookup, and a
  shake combo of 3+ escalates a mild shake into a vortex payoff.
*/
#pragma once

#include "../app_types.h"

#include <cstdint>

namespace totoro {

struct GestureReactionSpec {
  TrioScene scene;
  SfxId primarySfx;
  SfxId secondarySfx;
  WeatherMood weatherHint;
  bool overrideWeather;
  float shakeCamera;
  const char *banner;
};

inline constexpr GestureReactionSpec kGestureReactionTable[GESTURE_COUNT] = {
    {SCENE_FREE_ROAM, SFX_NONE, SFX_NONE, WEATHER_SUNNY, false, 0.0f, ""},
    {SCENE_FREE_ROAM, SFX_TAP_BOING, SFX_NONE, WEATHER_SUNNY, false, 0.8f, "BOING"},
    {SCENE_PEEKABOO_CHAIN, SFX_DOUBLE_TAP_POP, SFX_CHIBI_SQUEAK, WEATHER_SUNNY, false,
     1.2f, "PEEK-A-BOO!"},
    {SCENE_FREE_ROAM, SFX_SHAKE_MILD, SFX_CHU_CHIRP, WEATHER_SUNNY, false, 2.4f, "SHAKE"},
    {SCENE_EARTHQUAKE, SFX_SHAKE_EARTHQUAKE, SFX_BIG_ROAR_LAUGH, WEATHER_BREEZY, true,
     7.5f, "QUAKE!"},
    {SCENE_FREE_ROAM, SFX_TILT_WHOOSH_L, SFX_NONE, WEATHER_SUNNY, false, 0.4f, "TILT L"},
    {SCENE_FREE_ROAM, SFX_TILT_WHOOSH_R, SFX_NONE, WEATHER_SUNNY, false, 0.4f, "TILT R"},
    {SCENE_UMBRELLA_RAIN, SFX_RAIN_DROP, SFX_NONE, WEATHER_RAINY, true, 0.0f, "UMBRELLA"},
    {SCENE_BALL_PASS, SFX_CHU_CHIRP, SFX_CHIBI_SQUEAK, WEATHER_SUNNY, true, 0.0f,
     "BALL PASS"},
    {SCENE_UPSIDE_DOWN_FLOAT, SFX_FLIP_FLOAT, SFX_NONE, WEATHER_BREEZY, true, 1.6f,
     "FLOAT!"},
    {SCENE_SPIN_VORTEX, SFX_SPIN_TWIRL, SFX_NONE, WEATHER_BREEZY, true, 2.8f, "SPIN!"},
    {SCENE_SPIN_VORTEX, SFX_SPIN_TWIRL, SFX_NONE, WEATHER_BREEZY, true, 2.8f, "SPIN!"},
    {SCENE_FREEFALL_ZERO_G, SFX_FREEFALL_WHEE, SFX_NONE, WEATHER_BREEZY, true, 1.4f,
     "ZERO-G"},
    {SCENE_COZY_NAP, SFX_COZY_PURR, SFX_NONE, WEATHER_TWILIGHT, true, 0.0f, "COZY"},
    {SCENE_COZY_NAP, SFX_COZY_PURR, SFX_NONE, WEATHER_TWILIGHT, true, 0.0f, "NAP"},
};

inline GestureReactionSpec mapGestureReaction(MotionGesture g, uint8_t shakeCombo) {
  const uint8_t idx = static_cast<uint8_t>(g);
  GestureReactionSpec spec =
      (idx < GESTURE_COUNT) ? kGestureReactionTable[idx] : kGestureReactionTable[GESTURE_NONE];

  if (g == GESTURE_SHAKE_MILD) {
    if (shakeCombo >= 3) {
      spec.scene = SCENE_SPIN_VORTEX;
      spec.primarySfx = SFX_SPIN_TWIRL;
      spec.secondarySfx = SFX_SHAKE_MILD;
      spec.weatherHint = WEATHER_BREEZY;
      spec.overrideWeather = true;
      spec.shakeCamera = 6.2f;
      spec.banner = "VORTEX!";
    } else if (shakeCombo >= 2) {
      spec.shakeCamera = 3.4f;
      spec.banner = "SHAKE x2";
    }
  }
  return spec;
}

}  // namespace totoro
