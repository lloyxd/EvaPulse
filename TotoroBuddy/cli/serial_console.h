/*
  EvaPulse TotoroBuddy — Serial CLI command parser.

  Pure C++17 line dispatcher (`dispatchLine`) for host unit tests, plus an
  optional Arduino Serial polling wrapper. Callbacks are plain function
  pointers + `void *ctx` so the console never allocates on the heap.
*/
#pragma once

#include "../app_types.h"
#include "../audio/music_box.h"
#include "../motion/axis_orientations.h"
#include "../motion/motion_profiles.h"

#include <cmath>
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace totoro {

static constexpr uint8_t kConsoleMaxTokens = 8;
static constexpr uint8_t kConsoleMaxTokenLen = 23;
static constexpr uint8_t kConsoleLineCap = 96;

struct ConsoleCallbacks {
  void *ctx;

  void (*onInfo)(void *ctx);
  void (*onImuSnapshot)(void *ctx);
  void (*onImuStream)(void *ctx, bool enable);
  void (*onCalibrate)(void *ctx);
  void (*onAxisMap)(void *ctx, int8_t sx, int8_t sy, int8_t sz, bool swapXY);
  void (*onPlaySfx)(void *ctx, SfxId id);
  void (*onSfxSweep)(void *ctx);
  void (*onVolume)(void *ctx, int pct);
  void (*onMute)(void *ctx, bool mute);
  void (*onGesture)(void *ctx, MotionGesture g, float intensity);
  void (*onScene)(void *ctx, TrioScene s);
  void (*onCharAnim)(void *ctx, CharId id, AnimSlot anim);
  void (*onWeather)(void *ctx, WeatherMood w);
  void (*onSpiMhz)(void *ctx, float mhz);
  void (*onRotation)(void *ctx, uint8_t rot);
  void (*onInvert)(void *ctx, bool inv);
  void (*onHud)(void *ctx, bool enable);
  void (*onColorTest)(void *ctx);
  void (*onHelp)(void *ctx);
  void (*onSensitivity)(void *ctx, SensitivityPreset preset);
  void (*onMount)(void *ctx, MountPreset mount);
  void (*onMelody)(void *ctx, MelodyId melody);
  void (*onDemo)(void *ctx, bool enable);
  void (*onEq)(void *ctx, bool enable);
  void (*onDirty)(void *ctx, bool enable);
  void (*onMetrics)(void *ctx);
  void (*onBond)(void *ctx);
  void (*onJsonMode)(void *ctx, bool enable);
  void (*onSaveConfig)(void *ctx);
};

inline const char *consoleHelpText() {
  return
      "TotoroBuddy Serial CLI (115200, case-insensitive)\n"
      "  help | info | imu | imu stream <0|1> | cal\n"
      "  axis <sx> <sy> <sz> [swap]\n"
      "  sfx <boot|shake|quake|tap|dtap|tilt_l|tilt_r|flip|spin|freefall|"
      "bounce|ocarina|dance|roar|chu|chibi|purr|rain|land|all>\n"
      "  vol <0..100> | mute <0|1>\n"
      "  gesture <shake|hard|tap|dtap|left|right|fwd|back|flip|spin|fall|rock|sleep>\n"
      "  scene <roam|parade|bounce|rain|quake|dance|peekaboo|ball|float|spin|zerog|nap>\n"
      "  char <big|chu|chibi> <0..24>\n"
      "  weather <sunny|breezy|rainy|twilight|night>\n"
      "  spi <MHz> | rot <0..3> | inv <0|1> | hud <0|1> | test\n"
      "  sens <gentle|normal|hyper>\n"
      "  mount <flat|rot90|rot180|rot270|vfront|vback>\n"
      "  melody <boot|seed|rain|parade|celebrate|stop>\n"
      "  demo <0|1> | eq <0|1> | dirty <0|1> | json <0|1>\n"
      "  metrics | bond | save\n";
}

namespace console_detail {

inline char toLowerAscii(char c) {
  if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
  return c;
}

inline bool eq(const char *a, const char *b) {
  return a && b && strcmp(a, b) == 0;
}

inline bool parseInt32(const char *s, int32_t &out) {
  if (!s || !*s) return false;
  char *end = nullptr;
  const long v = strtol(s, &end, 10);
  if (end == s || (end && *end != '\0')) return false;
  out = (int32_t)v;
  return true;
}

inline bool parseFloat(const char *s, float &out) {
  if (!s || !*s) return false;
  // strtof skips leading whitespace; reject it so the token is a clean number.
  if (isspace((unsigned char)*s)) return false;
  char *end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || (end && *end != '\0')) return false;
  if (!std::isfinite(v)) return false;
  out = v;
  return true;
}

inline bool parseBool01(const char *s, bool &out) {
  if (eq(s, "0") || eq(s, "off") || eq(s, "false")) {
    out = false;
    return true;
  }
  if (eq(s, "1") || eq(s, "on") || eq(s, "true")) {
    out = true;
    return true;
  }
  return false;
}

inline bool parseI8(const char *s, int8_t &out) {
  int32_t v = 0;
  if (!parseInt32(s, v)) return false;
  if (v < -128 || v > 127) return false;
  out = (int8_t)v;
  return true;
}

inline SfxId parseSfxName(const char *name) {
  if (!name) return SFX_NONE;
  for (uint8_t i = 1; i < (uint8_t)SFX_COUNT; ++i) {
    const SfxId id = (SfxId)i;
    if (eq(name, sfxName(id))) return id;
  }
  if (eq(name, "boot_chime") || eq(name, "chime")) return SFX_BOOT_CHIME;
  if (eq(name, "shake_mild") || eq(name, "mild")) return SFX_SHAKE_MILD;
  if (eq(name, "earthquake") || eq(name, "shake_earthquake")) return SFX_SHAKE_EARTHQUAKE;
  if (eq(name, "boing") || eq(name, "tap_boing")) return SFX_TAP_BOING;
  if (eq(name, "pop") || eq(name, "double_tap")) return SFX_DOUBLE_TAP_POP;
  if (eq(name, "whoosh_l") || eq(name, "left")) return SFX_TILT_WHOOSH_L;
  if (eq(name, "whoosh_r") || eq(name, "right")) return SFX_TILT_WHOOSH_R;
  if (eq(name, "float")) return SFX_FLIP_FLOAT;
  if (eq(name, "twirl")) return SFX_SPIN_TWIRL;
  if (eq(name, "whee") || eq(name, "fall")) return SFX_FREEFALL_WHEE;
  if (eq(name, "belly")) return SFX_BELLY_BOUNCE;
  if (eq(name, "trio") || eq(name, "trio_ocarina")) return SFX_TRIO_OCARINA;
  if (eq(name, "seed") || eq(name, "seed_dance")) return SFX_SEED_DANCE;
  if (eq(name, "laugh") || eq(name, "big")) return SFX_BIG_ROAR_LAUGH;
  if (eq(name, "chirp")) return SFX_CHU_CHIRP;
  if (eq(name, "squeak")) return SFX_CHIBI_SQUEAK;
  if (eq(name, "sleep")) return SFX_COZY_PURR;
  if (eq(name, "drop")) return SFX_RAIN_DROP;
  if (eq(name, "thud")) return SFX_LAND_THUD;

  int32_t n = 0;
  if (parseInt32(name, n) && n > 0 && n < (int32_t)SFX_COUNT) return (SfxId)n;
  return SFX_NONE;
}

inline bool parseGestureName(const char *name, MotionGesture &out) {
  if (eq(name, "shake") || eq(name, "mild")) {
    out = GESTURE_SHAKE_MILD;
    return true;
  }
  if (eq(name, "hard") || eq(name, "quake") || eq(name, "earthquake")) {
    out = GESTURE_SHAKE_HARD;
    return true;
  }
  if (eq(name, "tap")) {
    out = GESTURE_TAP;
    return true;
  }
  if (eq(name, "dtap") || eq(name, "double") || eq(name, "doubletap")) {
    out = GESTURE_DOUBLE_TAP;
    return true;
  }
  if (eq(name, "left")) {
    out = GESTURE_TILT_LEFT;
    return true;
  }
  if (eq(name, "right")) {
    out = GESTURE_TILT_RIGHT;
    return true;
  }
  if (eq(name, "fwd") || eq(name, "forward")) {
    out = GESTURE_TILT_FORWARD;
    return true;
  }
  if (eq(name, "back")) {
    out = GESTURE_TILT_BACK;
    return true;
  }
  if (eq(name, "flip")) {
    out = GESTURE_FLIP_UPSIDE_DOWN;
    return true;
  }
  if (eq(name, "spin")) {
    out = GESTURE_SPIN_CW;
    return true;
  }
  if (eq(name, "fall") || eq(name, "freefall")) {
    out = GESTURE_FREEFALL;
    return true;
  }
  if (eq(name, "rock")) {
    out = GESTURE_GENTLE_ROCK;
    return true;
  }
  if (eq(name, "sleep") || eq(name, "nap")) {
    out = GESTURE_STILL_SLEEP;
    return true;
  }
  return false;
}

inline bool parseSceneName(const char *name, TrioScene &out) {
  if (eq(name, "roam") || eq(name, "free") || eq(name, "free_roam")) {
    out = SCENE_FREE_ROAM;
    return true;
  }
  if (eq(name, "parade")) {
    out = SCENE_PARADE;
    return true;
  }
  if (eq(name, "bounce") || eq(name, "belly")) {
    out = SCENE_BELLY_BOUNCE;
    return true;
  }
  if (eq(name, "rain") || eq(name, "umbrella")) {
    out = SCENE_UMBRELLA_RAIN;
    return true;
  }
  if (eq(name, "quake") || eq(name, "earthquake")) {
    out = SCENE_EARTHQUAKE;
    return true;
  }
  if (eq(name, "dance") || eq(name, "seed")) {
    out = SCENE_SEED_DANCE;
    return true;
  }
  if (eq(name, "peekaboo") || eq(name, "peek")) {
    out = SCENE_PEEKABOO_CHAIN;
    return true;
  }
  if (eq(name, "ball")) {
    out = SCENE_BALL_PASS;
    return true;
  }
  if (eq(name, "float")) {
    out = SCENE_UPSIDE_DOWN_FLOAT;
    return true;
  }
  if (eq(name, "spin")) {
    out = SCENE_SPIN_VORTEX;
    return true;
  }
  if (eq(name, "zerog") || eq(name, "zero") || eq(name, "zero_g")) {
    out = SCENE_FREEFALL_ZERO_G;
    return true;
  }
  if (eq(name, "nap") || eq(name, "sleep")) {
    out = SCENE_COZY_NAP;
    return true;
  }
  return false;
}

inline bool parseCharName(const char *name, CharId &out) {
  if (eq(name, "big") || eq(name, "totoro")) {
    out = CHAR_BIG;
    return true;
  }
  if (eq(name, "chu")) {
    out = CHAR_CHU;
    return true;
  }
  if (eq(name, "chibi")) {
    out = CHAR_CHIBI;
    return true;
  }
  return false;
}

inline bool parseSensitivityName(const char *name, SensitivityPreset &out) {
  if (eq(name, "gentle")) {
    out = SENS_GENTLE;
    return true;
  }
  if (eq(name, "normal")) {
    out = SENS_NORMAL;
    return true;
  }
  if (eq(name, "hyper")) {
    out = SENS_HYPER;
    return true;
  }
  return false;
}

inline bool parseMountName(const char *name, MountPreset &out) {
  if (eq(name, "flat")) {
    out = MOUNT_FLAT;
    return true;
  }
  if (eq(name, "rot90")) {
    out = MOUNT_ROT90;
    return true;
  }
  if (eq(name, "rot180")) {
    out = MOUNT_ROT180;
    return true;
  }
  if (eq(name, "rot270")) {
    out = MOUNT_ROT270;
    return true;
  }
  if (eq(name, "vfront")) {
    out = MOUNT_VERTICAL_FRONT;
    return true;
  }
  if (eq(name, "vback")) {
    out = MOUNT_VERTICAL_BACK;
    return true;
  }
  return false;
}

inline bool parseMelodyName(const char *name, MelodyId &out) {
  if (eq(name, "boot")) {
    out = MELODY_BOOT_MEADOW;
    return true;
  }
  if (eq(name, "seed")) {
    out = MELODY_SEED_RITUAL;
    return true;
  }
  if (eq(name, "rain")) {
    out = MELODY_RAIN_LULLABY;
    return true;
  }
  if (eq(name, "parade")) {
    out = MELODY_TRIO_PARADE;
    return true;
  }
  if (eq(name, "celebrate")) {
    out = MELODY_CELEBRATION;
    return true;
  }
  if (eq(name, "stop")) {
    out = MELODY_NONE;
    return true;
  }
  return false;
}

inline bool parseWeatherName(const char *name, WeatherMood &out) {
  if (eq(name, "sunny") || eq(name, "sun")) {
    out = WEATHER_SUNNY;
    return true;
  }
  if (eq(name, "breezy") || eq(name, "breeze") || eq(name, "wind")) {
    out = WEATHER_BREEZY;
    return true;
  }
  if (eq(name, "rainy") || eq(name, "rain")) {
    out = WEATHER_RAINY;
    return true;
  }
  if (eq(name, "twilight") || eq(name, "dusk")) {
    out = WEATHER_TWILIGHT;
    return true;
  }
  if (eq(name, "night") || eq(name, "starry") || eq(name, "starry_night")) {
    out = WEATHER_STARRY_NIGHT;
    return true;
  }
  return false;
}

inline uint8_t tokenize(const char *line, char tokens[][kConsoleMaxTokenLen + 1]) {
  uint8_t n = 0;
  const char *p = line;
  while (*p && n < kConsoleMaxTokens) {
    while (*p && isspace((unsigned char)*p)) ++p;
    if (!*p) break;
    uint8_t len = 0;
    while (*p && !isspace((unsigned char)*p) && len < kConsoleMaxTokenLen) {
      tokens[n][len++] = toLowerAscii(*p++);
    }
    tokens[n][len] = '\0';
    while (*p && !isspace((unsigned char)*p)) ++p;  // drop overflow tail
    ++n;
  }
  return n;
}

}  // namespace console_detail

// Portable Serial/host line collector. Buffers up to kConsoleLineCap - 1 chars.
// If a line exceeds capacity, overflowed_ is set and the truncated line is
// discarded on '\n' instead of being dispatched.
struct LineCollector {
  char buf_[kConsoleLineCap];
  uint8_t len_;
  bool overflowed_;

  LineCollector() { reset(); }

  void reset() {
    len_ = 0;
    overflowed_ = false;
    buf_[0] = '\0';
  }

  const char *line() const { return buf_; }
  uint8_t length() const { return len_; }
  bool overflowed() const { return overflowed_; }

  // Feed one character. Returns true when '\n' completes (or discards) a line.
  // After a true return, inspect overflowed() before using line(); then reset().
  bool feed(char c) {
    if (c == '\r') {
      return false;
    }
    if (c == '\n') {
      buf_[len_] = '\0';
      return true;
    }
    if (overflowed_) {
      return false;
    }
    if (len_ + 1 < kConsoleLineCap) {
      buf_[len_++] = c;
      return false;
    }
    overflowed_ = true;
    return false;
  }
};

// Parse one command line and invoke the matching callback.
// Returns true when the line is empty or a recognized command with valid args.
inline bool dispatchLine(const char *line, const ConsoleCallbacks &cb) {
  using namespace console_detail;
  if (!line) return false;

  char tokens[kConsoleMaxTokens][kConsoleMaxTokenLen + 1];
  const uint8_t n = tokenize(line, tokens);
  if (n == 0) return true;

  const char *cmd = tokens[0];

  if (eq(cmd, "help") || eq(cmd, "?")) {
    if (n != 1) return false;
    if (cb.onHelp) cb.onHelp(cb.ctx);
    return true;
  }
  if (eq(cmd, "info")) {
    if (n != 1) return false;
    if (cb.onInfo) cb.onInfo(cb.ctx);
    return true;
  }
  if (eq(cmd, "imu")) {
    if (n == 1) {
      if (cb.onImuSnapshot) cb.onImuSnapshot(cb.ctx);
      return true;
    }
    if (n == 3 && eq(tokens[1], "stream")) {
      bool enable = false;
      if (!parseBool01(tokens[2], enable)) return false;
      if (cb.onImuStream) cb.onImuStream(cb.ctx, enable);
      return true;
    }
    return false;
  }
  if (eq(cmd, "cal") || eq(cmd, "calibrate")) {
    if (n != 1) return false;
    if (cb.onCalibrate) cb.onCalibrate(cb.ctx);
    return true;
  }
  if (eq(cmd, "axis")) {
    if (n != 4 && n != 5) return false;
    int8_t sx = 0, sy = 0, sz = 0;
    if (!parseI8(tokens[1], sx) || !parseI8(tokens[2], sy) || !parseI8(tokens[3], sz)) {
      return false;
    }
    bool swapXY = false;
    if (n == 5) {
      if (eq(tokens[4], "swap") || eq(tokens[4], "xy")) {
        swapXY = true;
      } else if (!parseBool01(tokens[4], swapXY)) {
        return false;
      }
    }
    if (cb.onAxisMap) cb.onAxisMap(cb.ctx, sx, sy, sz, swapXY);
    return true;
  }
  if (eq(cmd, "sfx")) {
    if (n != 2) return false;
    if (eq(tokens[1], "all") || eq(tokens[1], "sweep")) {
      if (cb.onSfxSweep) cb.onSfxSweep(cb.ctx);
      return true;
    }
    const SfxId id = parseSfxName(tokens[1]);
    if (id == SFX_NONE) return false;
    if (cb.onPlaySfx) cb.onPlaySfx(cb.ctx, id);
    return true;
  }
  if (eq(cmd, "vol") || eq(cmd, "volume")) {
    if (n != 2) return false;
    int32_t pct = 0;
    if (!parseInt32(tokens[1], pct) || pct < 0 || pct > 100) return false;
    if (cb.onVolume) cb.onVolume(cb.ctx, (int)pct);
    return true;
  }
  if (eq(cmd, "mute")) {
    if (n != 2) return false;
    bool mute = false;
    if (!parseBool01(tokens[1], mute)) return false;
    if (cb.onMute) cb.onMute(cb.ctx, mute);
    return true;
  }
  if (eq(cmd, "gesture")) {
    if (n != 2) return false;
    MotionGesture g = GESTURE_NONE;
    if (!parseGestureName(tokens[1], g)) return false;
    if (cb.onGesture) cb.onGesture(cb.ctx, g, 1.0f);
    return true;
  }
  if (eq(cmd, "scene")) {
    if (n != 2) return false;
    TrioScene s = SCENE_FREE_ROAM;
    if (!parseSceneName(tokens[1], s)) return false;
    if (cb.onScene) cb.onScene(cb.ctx, s);
    return true;
  }
  if (eq(cmd, "char") || eq(cmd, "anim")) {
    if (n != 3) return false;
    CharId id = CHAR_BIG;
    int32_t slot = 0;
    if (!parseCharName(tokens[1], id)) return false;
    if (!parseInt32(tokens[2], slot) || slot < 0 || slot >= (int32_t)ANIM_SLOT_COUNT) {
      return false;
    }
    if (cb.onCharAnim) cb.onCharAnim(cb.ctx, id, (AnimSlot)slot);
    return true;
  }
  if (eq(cmd, "weather")) {
    if (n != 2) return false;
    WeatherMood w = WEATHER_SUNNY;
    if (!parseWeatherName(tokens[1], w)) return false;
    if (cb.onWeather) cb.onWeather(cb.ctx, w);
    return true;
  }
  if (eq(cmd, "spi")) {
    if (n != 2) return false;
    float mhz = 0.0f;
    if (!parseFloat(tokens[1], mhz) || !std::isfinite(mhz) || mhz <= 0.0f) {
      return false;
    }
    if (cb.onSpiMhz) cb.onSpiMhz(cb.ctx, mhz);
    return true;
  }
  if (eq(cmd, "rot") || eq(cmd, "rotation")) {
    if (n != 2) return false;
    int32_t rot = 0;
    if (!parseInt32(tokens[1], rot) || rot < 0 || rot > 3) return false;
    if (cb.onRotation) cb.onRotation(cb.ctx, (uint8_t)rot);
    return true;
  }
  if (eq(cmd, "inv") || eq(cmd, "invert")) {
    if (n != 2) return false;
    bool inv = false;
    if (!parseBool01(tokens[1], inv)) return false;
    if (cb.onInvert) cb.onInvert(cb.ctx, inv);
    return true;
  }
  if (eq(cmd, "hud")) {
    if (n != 2) return false;
    bool enable = false;
    if (!parseBool01(tokens[1], enable)) return false;
    if (cb.onHud) cb.onHud(cb.ctx, enable);
    return true;
  }
  if (eq(cmd, "test")) {
    if (n != 1) return false;
    if (cb.onColorTest) cb.onColorTest(cb.ctx);
    return true;
  }
  if (eq(cmd, "sens")) {
    if (n != 2) return false;
    SensitivityPreset preset = SENS_NORMAL;
    if (!parseSensitivityName(tokens[1], preset)) return false;
    if (cb.onSensitivity) cb.onSensitivity(cb.ctx, preset);
    return true;
  }
  if (eq(cmd, "mount")) {
    if (n != 2) return false;
    MountPreset mount = MOUNT_FLAT;
    if (!parseMountName(tokens[1], mount)) return false;
    if (cb.onMount) cb.onMount(cb.ctx, mount);
    return true;
  }
  if (eq(cmd, "melody")) {
    if (n != 2) return false;
    MelodyId melody = MELODY_NONE;
    if (!parseMelodyName(tokens[1], melody)) return false;
    if (cb.onMelody) cb.onMelody(cb.ctx, melody);
    return true;
  }
  if (eq(cmd, "demo")) {
    if (n != 2) return false;
    bool enable = false;
    if (!parseBool01(tokens[1], enable)) return false;
    if (cb.onDemo) cb.onDemo(cb.ctx, enable);
    return true;
  }
  if (eq(cmd, "eq")) {
    if (n != 2) return false;
    bool enable = false;
    if (!parseBool01(tokens[1], enable)) return false;
    if (cb.onEq) cb.onEq(cb.ctx, enable);
    return true;
  }
  if (eq(cmd, "dirty")) {
    if (n != 2) return false;
    bool enable = false;
    if (!parseBool01(tokens[1], enable)) return false;
    if (cb.onDirty) cb.onDirty(cb.ctx, enable);
    return true;
  }
  if (eq(cmd, "metrics")) {
    if (n != 1) return false;
    if (cb.onMetrics) cb.onMetrics(cb.ctx);
    return true;
  }
  if (eq(cmd, "bond")) {
    if (n != 1) return false;
    if (cb.onBond) cb.onBond(cb.ctx);
    return true;
  }
  if (eq(cmd, "json")) {
    if (n != 2) return false;
    bool enable = false;
    if (!parseBool01(tokens[1], enable)) return false;
    if (cb.onJsonMode) cb.onJsonMode(cb.ctx, enable);
    return true;
  }
  if (eq(cmd, "save")) {
    if (n != 1) return false;
    if (cb.onSaveConfig) cb.onSaveConfig(cb.ctx);
    return true;
  }

  return false;
}

#ifdef ARDUINO

// Non-blocking Serial line collector. Call `poll()` from `loop()`.
class SerialConsole {
public:
  explicit SerialConsole(const ConsoleCallbacks &cb)
      : cb_(cb), overflowed_(false) {}

  void begin(unsigned long baud = 115200) {
    Serial.begin(baud);
  }

  void setCallbacks(const ConsoleCallbacks &cb) { cb_ = cb; }

  const ConsoleCallbacks &callbacks() const { return cb_; }

  void poll() {
    while (Serial.available() > 0) {
      const int raw = Serial.read();
      if (raw < 0) break;
      const char c = (char)raw;
      if (!collector_.feed(c)) {
        continue;
      }
      overflowed_ = collector_.overflowed();
      if (overflowed_) {
        Serial.println(F("ERR line too long"));
      } else if (collector_.length() > 0) {
        if (!dispatchLine(collector_.line(), cb_)) {
          Serial.print(F("ERR unknown or bad args: "));
          Serial.println(collector_.line());
        }
      }
      collector_.reset();
      overflowed_ = false;
    }
  }

private:
  ConsoleCallbacks cb_;
  LineCollector collector_;
  bool overflowed_;
};

#endif  // ARDUINO

}  // namespace totoro
