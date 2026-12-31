/*
  EvaPulse TotoroBuddy — smooth ambient day-cycle controller.
  Phases DAWN..NIGHT map onto WeatherMood and expose warm/cool tint plus
  firefly intensity in [0..1]. Zero heap, host- and ESP32-portable.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"

namespace totoro {

enum DayPhase : uint8_t {
  DAY_DAWN = 0,
  DAY_MORNING,
  DAY_NOON,
  DAY_GOLDEN_HOUR,
  DAY_TWILIGHT,
  DAY_NIGHT,
  DAY_PHASE_COUNT
};

class DayCycle {
public:
  DayCycle()
      : cycleSec_(90.0f),
        timeSec_(18.0f),
        paused_(false) {}

  void setCycleSeconds(float sec) {
    if (sec < 8.0f) sec = 8.0f;
    if (sec > 86400.0f) sec = 86400.0f;
    cycleSec_ = sec;
  }

  float cycleSeconds() const { return cycleSec_; }

  void setPaused(bool paused) { paused_ = paused; }
  bool paused() const { return paused_; }

  void setTime01(float t01) {
    if (t01 < 0.0f) t01 = 0.0f;
    if (t01 > 1.0f) t01 = 1.0f;
    timeSec_ = t01 * cycleSec_;
  }

  void setPhase(DayPhase phase) {
    if (phase >= DAY_PHASE_COUNT) phase = DAY_NOON;
    setTime01(phaseCenter01(phase));
  }

  void update(float dtSec) {
    if (paused_) return;
    if (dtSec < 0.0f) dtSec = 0.0f;
    timeSec_ += dtSec;
    while (timeSec_ >= cycleSec_) timeSec_ -= cycleSec_;
    while (timeSec_ < 0.0f) timeSec_ += cycleSec_;
  }

  float time01() const {
    if (cycleSec_ <= 0.0f) return 0.0f;
    float t = timeSec_ / cycleSec_;
    if (t < 0.0f) t = 0.0f;
    if (t >= 1.0f) t = 0.0f;
    return t;
  }

  DayPhase phase() const {
    const float t = time01();
    if (t < 0.10f) return DAY_DAWN;
    if (t < 0.28f) return DAY_MORNING;
    if (t < 0.50f) return DAY_NOON;
    if (t < 0.66f) return DAY_GOLDEN_HOUR;
    if (t < 0.80f) return DAY_TWILIGHT;
    return DAY_NIGHT;
  }

  // Dominant WeatherMood for the current phase, with a smooth neighbor blend.
  WeatherMood weatherMood() const {
    return (phaseBlend() < 0.5f) ? moodFor(phase()) : moodFor(nextPhase());
  }

  WeatherMood blendMood() const { return moodFor(nextPhase()); }

  float phaseBlend() const {
    const DayPhase p = phase();
    const float t = time01();
    const float a = phaseStart01(p);
    const float b = phaseStart01(nextPhase());
    float span = b - a;
    if (span <= 0.0f) span += 1.0f;
    float u = t - a;
    if (u < 0.0f) u += 1.0f;
    float blend = u / span;
    if (blend < 0.0f) blend = 0.0f;
    if (blend > 1.0f) blend = 1.0f;
    // Smoothstep so mood changes ease rather than snap.
    return blend * blend * (3.0f - 2.0f * blend);
  }

  // Warm/cool ambient tint factor in [-1..+1]: +1 golden/dawn, -1 night.
  float ambientWarmth() const {
    const float t = time01();
    // Piecewise cosine-like day curve, evaluated without a LUT.
    if (t < 0.10f) return lerp(-0.15f, 0.55f, t / 0.10f);          // dawn
    if (t < 0.28f) return lerp(0.55f, 0.20f, (t - 0.10f) / 0.18f);  // morning
    if (t < 0.50f) return lerp(0.20f, 0.05f, (t - 0.28f) / 0.22f);  // noon
    if (t < 0.66f) return lerp(0.05f, 0.85f, (t - 0.50f) / 0.16f);  // golden
    if (t < 0.80f) return lerp(0.85f, 0.25f, (t - 0.66f) / 0.14f);  // twilight
    return lerp(0.25f, -0.85f, (t - 0.80f) / 0.20f);                // night
  }

  // Firefly intensity [0..1]: off at noon, ramps through twilight, peaks at night.
  float fireflyIntensity() const {
    const float t = time01();
    if (t < 0.62f) return 0.0f;
    if (t < 0.80f) return smooth01((t - 0.62f) / 0.18f) * 0.70f;
    if (t < 0.96f) return 0.70f + 0.30f * smooth01((t - 0.80f) / 0.16f);
    return 1.0f - 0.35f * smooth01((t - 0.96f) / 0.04f);
  }

  // RGB multipliers around 1.0 for optional post-tint of a composed strip.
  void ambientTintRgb(float &r, float &g, float &b) const {
    const float w = ambientWarmth();
    r = 1.0f + 0.18f * w;
    g = 1.0f + 0.04f * w;
    b = 1.0f - 0.16f * w;
    if (r < 0.70f) r = 0.70f;
    if (g < 0.70f) g = 0.70f;
    if (b < 0.70f) b = 0.70f;
    if (r > 1.25f) r = 1.25f;
    if (g > 1.25f) g = 1.25f;
    if (b > 1.25f) b = 1.25f;
  }

  static const char *phaseName(DayPhase p) {
    switch (p) {
      case DAY_DAWN: return "DAWN";
      case DAY_MORNING: return "MORNING";
      case DAY_NOON: return "NOON";
      case DAY_GOLDEN_HOUR: return "GOLDEN_HOUR";
      case DAY_TWILIGHT: return "TWILIGHT";
      case DAY_NIGHT: return "NIGHT";
      default: return "UNKNOWN";
    }
  }

private:
  float cycleSec_;
  float timeSec_;
  bool paused_;

  DayPhase nextPhase() const {
    const uint8_t n = (uint8_t)((uint8_t)phase() + 1u);
    return (n >= DAY_PHASE_COUNT) ? DAY_DAWN : (DayPhase)n;
  }

  static float phaseStart01(DayPhase p) {
    switch (p) {
      case DAY_DAWN: return 0.00f;
      case DAY_MORNING: return 0.10f;
      case DAY_NOON: return 0.28f;
      case DAY_GOLDEN_HOUR: return 0.50f;
      case DAY_TWILIGHT: return 0.66f;
      case DAY_NIGHT: return 0.80f;
      default: return 0.00f;
    }
  }

  static float phaseCenter01(DayPhase p) {
    const float a = phaseStart01(p);
    const DayPhase n =
        ((uint8_t)p + 1u >= DAY_PHASE_COUNT) ? DAY_DAWN : (DayPhase)((uint8_t)p + 1u);
    float b = phaseStart01(n);
    if (b <= a) b += 1.0f;
    float c = 0.5f * (a + b);
    if (c >= 1.0f) c -= 1.0f;
    return c;
  }

  static WeatherMood moodFor(DayPhase p) {
    switch (p) {
      case DAY_DAWN: return WEATHER_TWILIGHT;
      case DAY_MORNING: return WEATHER_SUNNY;
      case DAY_NOON: return WEATHER_BREEZY;
      case DAY_GOLDEN_HOUR: return WEATHER_SUNNY;
      case DAY_TWILIGHT: return WEATHER_TWILIGHT;
      case DAY_NIGHT: return WEATHER_STARRY_NIGHT;
      default: return WEATHER_SUNNY;
    }
  }

  static float lerp(float a, float b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return a + (b - a) * t;
  }

  static float smooth01(float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
  }
};

}  // namespace totoro
