/*
  EvaPulse RoboEyesBuddy — shared FluxGarage RoboEyes-inspired types, moods,
  motion events (including pickup/putdown/shake/tilt/flip), themes, and SFX IDs.
  100% portable C++17 (compiles cleanly on ESP32 and host g++).
*/
#pragma once

#include <stdint.h>
#include <stddef.h>

namespace roboeyes {

enum EyeMood : uint8_t {
  MOOD_DEFAULT = 0,
  MOOD_HAPPY,
  MOOD_ANGRY,
  MOOD_TIRED,
  MOOD_SURPRISED,
  MOOD_LOVE,
  MOOD_DIZZY,
  MOOD_SCARED,
  MOOD_CURIOUS,
  MOOD_SLEEPY,
  MOOD_COUNT
};

enum GazePos : uint8_t {
  POS_CENTER = 0,
  POS_N,
  POS_NE,
  POS_E,
  POS_SE,
  POS_S,
  POS_SW,
  POS_W,
  POS_NW,
  POS_COUNT
};

enum EyeTheme : uint8_t {
  THEME_CYAN_NEON = 0,
  THEME_EMERALD_BOT,
  THEME_AMBER_RETRO,
  THEME_SAKURA_PINK,
  THEME_PLASMA_VIOLET,
  THEME_ICE_WHITE,
  THEME_COUNT
};

enum MotionEvent : uint8_t {
  EVT_NONE = 0,
  EVT_PICKED_UP,
  EVT_PUT_DOWN,
  EVT_TAP,
  EVT_DOUBLE_TAP,
  EVT_SHAKE_MILD,
  EVT_SHAKE_HARD,
  EVT_TILT_LEFT,
  EVT_TILT_RIGHT,
  EVT_TILT_FORWARD,
  EVT_TILT_BACK,
  EVT_UPSIDE_DOWN,
  EVT_FREEFALL,
  EVT_SPIN,
  EVT_GENTLE_ROCK,
  EVT_STILL_SLEEP,
  EVT_COUNT
};

enum RoboSfx : uint8_t {
  SFX_NONE = 0,
  SFX_BOOT,
  SFX_PICKUP,
  SFX_PUTDOWN,
  SFX_TAP_BOOP,
  SFX_HAPPY_GIGGLE,
  SFX_CONFUSED_WARBLE,
  SFX_DIZZY_SWIRL,
  SFX_ANGRY_GRUMBLE,
  SFX_SCARED_TRILL,
  SFX_LOVE_PURR,
  SFX_SLEEP_SIGH,
  SFX_FREEFALL_WHEE,
  SFX_COUNT
};

struct ImuRawSample {
  float ax_g;
  float ay_g;
  float az_g;
  float gx_dps;
  float gy_dps;
  float gz_dps;
  float temp_c;
  uint32_t timestamp_ms;
  bool valid;
};

struct ImuMotionState {
  float grav_x;
  float grav_y;
  float grav_z;
  float lin_ax;
  float lin_ay;
  float lin_az;
  float lin_mag;
  float total_accel_g;
  float jerk_g_per_s;
  float gx_dps;
  float gy_dps;
  float gz_dps;
  float pitch_deg;
  float roll_deg;
  float tilt_x_norm;   // [-1..+1] left/right for live gaze tracking
  float tilt_y_norm;   // [-1..+1] up/down for live gaze tracking
  float shake_energy;  // [0..1]
  bool upside_down;
  bool hand_held;      // true while lifted / held in hand off desk
  bool imu_online;
  uint32_t still_ms;
  uint32_t held_ms;
  MotionEvent event;
  float event_intensity;
  uint32_t event_seq;
};

inline const char *moodName(EyeMood m) {
  switch (m) {
    case MOOD_DEFAULT:   return "DEFAULT";
    case MOOD_HAPPY:     return "HAPPY";
    case MOOD_ANGRY:     return "ANGRY";
    case MOOD_TIRED:     return "TIRED";
    case MOOD_SURPRISED: return "SURPRISED";
    case MOOD_LOVE:      return "LOVE";
    case MOOD_DIZZY:     return "DIZZY";
    case MOOD_SCARED:    return "SCARED";
    case MOOD_CURIOUS:   return "CURIOUS";
    case MOOD_SLEEPY:    return "SLEEPY";
    default:             return "UNKNOWN";
  }
}

inline const char *themeName(EyeTheme t) {
  switch (t) {
    case THEME_CYAN_NEON:     return "cyan";
    case THEME_EMERALD_BOT:   return "emerald";
    case THEME_AMBER_RETRO:   return "amber";
    case THEME_SAKURA_PINK:   return "sakura";
    case THEME_PLASMA_VIOLET: return "violet";
    case THEME_ICE_WHITE:     return "white";
    default:                  return "unknown";
  }
}

inline const char *eventName(MotionEvent e) {
  switch (e) {
    case EVT_NONE:         return "NONE";
    case EVT_PICKED_UP:    return "PICKED_UP";
    case EVT_PUT_DOWN:     return "PUT_DOWN";
    case EVT_TAP:          return "TAP";
    case EVT_DOUBLE_TAP:   return "DOUBLE_TAP";
    case EVT_SHAKE_MILD:   return "SHAKE_MILD";
    case EVT_SHAKE_HARD:   return "SHAKE_HARD";
    case EVT_TILT_LEFT:    return "TILT_LEFT";
    case EVT_TILT_RIGHT:   return "TILT_RIGHT";
    case EVT_TILT_FORWARD: return "TILT_FWD";
    case EVT_TILT_BACK:    return "TILT_BACK";
    case EVT_UPSIDE_DOWN:  return "UPSIDE_DOWN";
    case EVT_FREEFALL:     return "FREEFALL";
    case EVT_SPIN:         return "SPIN";
    case EVT_GENTLE_ROCK:  return "GENTLE_ROCK";
    case EVT_STILL_SLEEP:  return "SLEEP";
    default:               return "UNKNOWN";
  }
}

inline const char *sfxName(RoboSfx s) {
  switch (s) {
    case SFX_NONE:            return "none";
    case SFX_BOOT:            return "boot";
    case SFX_PICKUP:          return "pickup";
    case SFX_PUTDOWN:         return "putdown";
    case SFX_TAP_BOOP:        return "boop";
    case SFX_HAPPY_GIGGLE:    return "giggle";
    case SFX_CONFUSED_WARBLE: return "confused";
    case SFX_DIZZY_SWIRL:     return "dizzy";
    case SFX_ANGRY_GRUMBLE:   return "angry";
    case SFX_SCARED_TRILL:    return "scared";
    case SFX_LOVE_PURR:       return "love";
    case SFX_SLEEP_SIGH:      return "sleep";
    case SFX_FREEFALL_WHEE:   return "whee";
    default:                  return "unknown";
  }
}

inline uint16_t rgb565BE(uint8_t r, uint8_t g, uint8_t b) {
  const uint16_t c = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
  return (uint16_t)((c >> 8) | (c << 8));
}

}  // namespace roboeyes
