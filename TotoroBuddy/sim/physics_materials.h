/*
  EvaPulse TotoroBuddy — weather-driven meadow surface materials.
  Pure C++17, zero heap: friction, tilt coupling, bounce, and air drag
  scale with WeatherMood so rain, breeze, sun, and night feel distinct.
*/
#pragma once

#include "../app_types.h"

namespace totoro {

struct SurfaceMaterial {
  float groundFriction;
  float tiltAccelScale;
  float bounceRestitution;
  float airDrag;
};

inline SurfaceMaterial materialForWeather(WeatherMood w) {
  switch (w) {
    case WEATHER_RAINY:
      // Slick wet meadow grass: lower friction, more playful sliding on tilt.
      return SurfaceMaterial{2.10f, 1.28f, 0.42f, 0.38f};
    case WEATHER_BREEZY:
      // Light wind boost: a bit more tilt coupling and less air drag.
      return SurfaceMaterial{4.20f, 1.18f, 0.62f, 0.26f};
    case WEATHER_TWILIGHT:
    case WEATHER_STARRY_NIGHT:
      // Soft cozy cushioned grass: grippier, quieter bounce.
      return SurfaceMaterial{6.20f, 0.82f, 0.38f, 0.44f};
    case WEATHER_SUNNY:
    default:
      // Crisp balanced meadow.
      return SurfaceMaterial{4.80f, 1.00f, 0.58f, 0.35f};
  }
}

}  // namespace totoro
