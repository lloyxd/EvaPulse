/*
  EvaPulse RoboEyesBuddy — zero-heap Serial CLI.
  LineCollector drops overflowed lines; parseFloat rejects NaN/Inf.
  Pure C++17 host-portable; Arduino Serial wrapper is behind ARDUINO.
*/
#pragma once

#include "../eyes_types.h"

#include <cmath>
#include <cstdint>
#include <cstring>

#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace roboeyes {

enum CliAnim : uint8_t {
  CLI_ANIM_BLINK = 0,
  CLI_ANIM_WINK_L,
  CLI_ANIM_WINK_R,
  CLI_ANIM_LAUGH,
  CLI_ANIM_CONFUSED,
  CLI_ANIM_DIZZY,
  CLI_ANIM_STARTLED
};

enum CliStatus : uint8_t {
  CLI_OK = 0,
  CLI_EMPTY,
  CLI_UNKNOWN,
  CLI_BAD_ARGS,
  CLI_OVERFLOW
};

struct RoboCliCallbacks {
  void *ctx = nullptr;
  void (*write)(void *ctx, const char *text) = nullptr;
  void (*help)(void *ctx) = nullptr;
  void (*info)(void *ctx) = nullptr;
  void (*imu)(void *ctx) = nullptr;
  void (*imuStream)(void *ctx, int on) = nullptr;
  void (*cal)(void *ctx) = nullptr;
  void (*mood)(void *ctx, EyeMood mood) = nullptr;
  void (*anim)(void *ctx, CliAnim anim) = nullptr;
  void (*pos)(void *ctx, GazePos pos) = nullptr;
  void (*theme)(void *ctx, EyeTheme theme) = nullptr;
  void (*cyclops)(void *ctx, int on) = nullptr;
  void (*sweat)(void *ctx, int on) = nullptr;
  void (*curious)(void *ctx, int on) = nullptr;
  void (*event)(void *ctx, MotionEvent event) = nullptr;
  void (*sfx)(void *ctx, RoboSfx id, int playAll) = nullptr;
  void (*vol)(void *ctx, int percent) = nullptr;
  void (*mute)(void *ctx, int on) = nullptr;
  void (*hud)(void *ctx, int on) = nullptr;
  void (*spi)(void *ctx, float mhz) = nullptr;
  void (*rot)(void *ctx, int rot) = nullptr;
  void (*inv)(void *ctx, int on) = nullptr;
};

inline void cliWrite(const RoboCliCallbacks &cb, const char *text) {
  if (cb.write != nullptr && text != nullptr) {
    cb.write(cb.ctx, text);
  }
}

inline bool cliIsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline char cliToLower(char c) {
  if (c >= 'A' && c <= 'Z') {
    return static_cast<char>(c - 'A' + 'a');
  }
  return c;
}

inline bool cliEq(const char *a, const char *b) {
  if (a == nullptr || b == nullptr) {
    return false;
  }
  while (*a != '\0' && *b != '\0') {
    if (cliToLower(*a) != cliToLower(*b)) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

inline const char *cliSkipSpace(const char *s) {
  if (s == nullptr) {
    return "";
  }
  while (*s != '\0' && cliIsSpace(*s)) {
    ++s;
  }
  return s;
}

inline bool cliNextToken(const char *&cursor, char *out, size_t outCap) {
  if (out == nullptr || outCap == 0) {
    return false;
  }
  cursor = cliSkipSpace(cursor);
  if (*cursor == '\0') {
    out[0] = '\0';
    return false;
  }
  size_t n = 0;
  while (*cursor != '\0' && !cliIsSpace(*cursor)) {
    if (n + 1 < outCap) {
      out[n++] = *cursor;
    }
    ++cursor;
  }
  out[n] = '\0';
  return n > 0;
}

inline bool parseInt(const char *s, int &out) {
  s = cliSkipSpace(s);
  if (*s == '\0') {
    return false;
  }
  int sign = 1;
  if (*s == '+' || *s == '-') {
    sign = (*s == '-') ? -1 : 1;
    ++s;
  }
  if (*s < '0' || *s > '9') {
    return false;
  }
  long v = 0;
  while (*s >= '0' && *s <= '9') {
    v = v * 10 + (*s - '0');
    if (v > 1000000L) {
      return false;
    }
    ++s;
  }
  s = cliSkipSpace(s);
  if (*s != '\0') {
    return false;
  }
  out = static_cast<int>(sign * v);
  return true;
}

inline bool parseFloat(const char *s, float &out) {
  s = cliSkipSpace(s);
  if (*s == '\0') {
    return false;
  }

  // Reject textual NaN/Inf before numeric parse.
  char head[8];
  size_t hi = 0;
  const char *probe = s;
  if (*probe == '+' || *probe == '-') {
    ++probe;
  }
  while (*probe != '\0' && hi + 1 < sizeof(head) && !cliIsSpace(*probe)) {
    head[hi++] = cliToLower(*probe);
    ++probe;
  }
  head[hi] = '\0';
  if (cliEq(head, "nan") || cliEq(head, "inf") || cliEq(head, "infinity")) {
    return false;
  }

  int sign = 1;
  if (*s == '+' || *s == '-') {
    sign = (*s == '-') ? -1 : 1;
    ++s;
  }

  bool anyDigit = false;
  double value = 0.0;
  while (*s >= '0' && *s <= '9') {
    anyDigit = true;
    value = value * 10.0 + static_cast<double>(*s - '0');
    ++s;
  }
  if (*s == '.') {
    ++s;
    double place = 0.1;
    while (*s >= '0' && *s <= '9') {
      anyDigit = true;
      value += static_cast<double>(*s - '0') * place;
      place *= 0.1;
      ++s;
    }
  }
  if (!anyDigit) {
    return false;
  }

  if (*s == 'e' || *s == 'E') {
    ++s;
    int expSign = 1;
    if (*s == '+' || *s == '-') {
      expSign = (*s == '-') ? -1 : 1;
      ++s;
    }
    if (*s < '0' || *s > '9') {
      return false;
    }
    int exp = 0;
    while (*s >= '0' && *s <= '9') {
      exp = exp * 10 + (*s - '0');
      if (exp > 38) {
        return false;
      }
      ++s;
    }
    double scale = 1.0;
    for (int i = 0; i < exp; ++i) {
      scale *= 10.0;
    }
    if (expSign < 0) {
      value /= scale;
    } else {
      value *= scale;
    }
  }

  s = cliSkipSpace(s);
  if (*s != '\0') {
    return false;
  }

  const float f = static_cast<float>(sign < 0 ? -value : value);
  if (!std::isfinite(f)) {
    return false;
  }
  out = f;
  return true;
}

class LineCollector {
 public:
  static constexpr size_t kCap = 96;

  LineCollector() { reset(); }

  void reset() {
    len_ = 0;
    overflow_ = false;
    buf_[0] = '\0';
  }

  bool overflowed() const { return overflow_; }
  size_t length() const { return len_; }

  // Returns true when a complete, non-overflowed line is ready in `lineOut`.
  // Overflowed lines are dropped until newline; `dropped` is set true.
  bool feed(char c, char *lineOut, size_t lineCap, bool *dropped = nullptr) {
    if (dropped != nullptr) {
      *dropped = false;
    }
    if (c == '\r') {
      return false;
    }
    if (c == '\n') {
      const bool wasOverflow = overflow_;
      if (wasOverflow) {
        if (dropped != nullptr) {
          *dropped = true;
        }
        reset();
        return false;
      }
      if (lineOut != nullptr && lineCap > 0) {
        const size_t n = (len_ < lineCap - 1) ? len_ : (lineCap - 1);
        if (n > 0) {
          std::memcpy(lineOut, buf_, n);
        }
        lineOut[n] = '\0';
      }
      reset();
      return true;
    }

    if (overflow_) {
      return false;
    }
    if (len_ + 1 >= kCap) {
      overflow_ = true;
      return false;
    }
    buf_[len_++] = c;
    buf_[len_] = '\0';
    return false;
  }

 private:
  char buf_[kCap];
  size_t len_ = 0;
  bool overflow_ = false;
};

inline bool parseMoodToken(const char *tok, EyeMood &out) {
  if (cliEq(tok, "default")) {
    out = MOOD_DEFAULT;
    return true;
  }
  if (cliEq(tok, "happy")) {
    out = MOOD_HAPPY;
    return true;
  }
  if (cliEq(tok, "angry")) {
    out = MOOD_ANGRY;
    return true;
  }
  if (cliEq(tok, "tired")) {
    out = MOOD_TIRED;
    return true;
  }
  if (cliEq(tok, "surprised")) {
    out = MOOD_SURPRISED;
    return true;
  }
  if (cliEq(tok, "love")) {
    out = MOOD_LOVE;
    return true;
  }
  if (cliEq(tok, "dizzy")) {
    out = MOOD_DIZZY;
    return true;
  }
  if (cliEq(tok, "scared")) {
    out = MOOD_SCARED;
    return true;
  }
  if (cliEq(tok, "curious")) {
    out = MOOD_CURIOUS;
    return true;
  }
  if (cliEq(tok, "sleepy")) {
    out = MOOD_SLEEPY;
    return true;
  }
  return false;
}

inline bool parseAnimToken(const char *tok, const char *tok2, CliAnim &out) {
  if (cliEq(tok, "blink")) {
    out = CLI_ANIM_BLINK;
    return true;
  }
  if (cliEq(tok, "wink") || cliEq(tok, "winkl") || cliEq(tok, "wink_l")) {
    if (cliEq(tok2, "r") || cliEq(tok2, "right")) {
      out = CLI_ANIM_WINK_R;
    } else {
      out = CLI_ANIM_WINK_L;
    }
    return true;
  }
  if (cliEq(tok, "winkr") || cliEq(tok, "wink_r")) {
    out = CLI_ANIM_WINK_R;
    return true;
  }
  if (cliEq(tok, "laugh")) {
    out = CLI_ANIM_LAUGH;
    return true;
  }
  if (cliEq(tok, "confused")) {
    out = CLI_ANIM_CONFUSED;
    return true;
  }
  if (cliEq(tok, "dizzy")) {
    out = CLI_ANIM_DIZZY;
    return true;
  }
  if (cliEq(tok, "startled")) {
    out = CLI_ANIM_STARTLED;
    return true;
  }
  return false;
}

inline bool parsePosToken(const char *tok, GazePos &out) {
  if (cliEq(tok, "c") || cliEq(tok, "center")) {
    out = POS_CENTER;
    return true;
  }
  if (cliEq(tok, "n")) {
    out = POS_N;
    return true;
  }
  if (cliEq(tok, "ne")) {
    out = POS_NE;
    return true;
  }
  if (cliEq(tok, "e")) {
    out = POS_E;
    return true;
  }
  if (cliEq(tok, "se")) {
    out = POS_SE;
    return true;
  }
  if (cliEq(tok, "s")) {
    out = POS_S;
    return true;
  }
  if (cliEq(tok, "sw")) {
    out = POS_SW;
    return true;
  }
  if (cliEq(tok, "w")) {
    out = POS_W;
    return true;
  }
  if (cliEq(tok, "nw")) {
    out = POS_NW;
    return true;
  }
  return false;
}

inline bool parseThemeToken(const char *tok, EyeTheme &out) {
  if (cliEq(tok, "cyan")) {
    out = THEME_CYAN_NEON;
    return true;
  }
  if (cliEq(tok, "emerald")) {
    out = THEME_EMERALD_BOT;
    return true;
  }
  if (cliEq(tok, "amber")) {
    out = THEME_AMBER_RETRO;
    return true;
  }
  if (cliEq(tok, "sakura")) {
    out = THEME_SAKURA_PINK;
    return true;
  }
  if (cliEq(tok, "violet")) {
    out = THEME_PLASMA_VIOLET;
    return true;
  }
  if (cliEq(tok, "white")) {
    out = THEME_ICE_WHITE;
    return true;
  }
  return false;
}

inline bool parseEventToken(const char *tok, MotionEvent &out) {
  if (cliEq(tok, "pickup")) {
    out = EVT_PICKED_UP;
    return true;
  }
  if (cliEq(tok, "putdown")) {
    out = EVT_PUT_DOWN;
    return true;
  }
  if (cliEq(tok, "shake")) {
    out = EVT_SHAKE_MILD;
    return true;
  }
  if (cliEq(tok, "hard")) {
    out = EVT_SHAKE_HARD;
    return true;
  }
  if (cliEq(tok, "tap")) {
    out = EVT_TAP;
    return true;
  }
  if (cliEq(tok, "dtap")) {
    out = EVT_DOUBLE_TAP;
    return true;
  }
  if (cliEq(tok, "left")) {
    out = EVT_TILT_LEFT;
    return true;
  }
  if (cliEq(tok, "right")) {
    out = EVT_TILT_RIGHT;
    return true;
  }
  if (cliEq(tok, "flip")) {
    out = EVT_UPSIDE_DOWN;
    return true;
  }
  if (cliEq(tok, "spin")) {
    out = EVT_SPIN;
    return true;
  }
  if (cliEq(tok, "freefall")) {
    out = EVT_FREEFALL;
    return true;
  }
  if (cliEq(tok, "rock")) {
    out = EVT_GENTLE_ROCK;
    return true;
  }
  if (cliEq(tok, "sleep")) {
    out = EVT_STILL_SLEEP;
    return true;
  }
  return false;
}

inline bool parseSfxToken(const char *tok, RoboSfx &out, int &playAll) {
  playAll = 0;
  if (cliEq(tok, "all")) {
    out = SFX_NONE;
    playAll = 1;
    return true;
  }
  for (uint8_t i = 1; i < static_cast<uint8_t>(SFX_COUNT); ++i) {
    const RoboSfx id = static_cast<RoboSfx>(i);
    if (cliEq(tok, sfxName(id))) {
      out = id;
      return true;
    }
  }
  return false;
}

inline bool parseFlag01(const char *tok, int &out) {
  int v = 0;
  if (!parseInt(tok, v) || (v != 0 && v != 1)) {
    return false;
  }
  out = v;
  return true;
}

inline void printDefaultHelp(const RoboCliCallbacks &cb) {
  cliWrite(cb,
           "help | info | imu | imu stream <0|1> | cal\n"
           "mood <default|happy|angry|tired|surprised|love|dizzy|scared|curious|sleepy>\n"
           "anim <blink|wink|laugh|confused|dizzy|startled>\n"
           "pos <c|n|ne|e|se|s|sw|w|nw>\n"
           "theme <cyan|emerald|amber|sakura|violet|white>\n"
           "cyclops <0|1> | sweat <0|1> | curious <0|1>\n"
           "event <pickup|putdown|shake|hard|tap|dtap|left|right|flip|spin|freefall|rock|sleep>\n"
           "sfx <name|all> | vol <0..100> | mute <0|1> | hud <0|1>\n"
           "spi <MHz> | rot <0..3> | inv <0|1>\n");
}

inline CliStatus dispatchRoboLine(const char *line, const RoboCliCallbacks &cb) {
  if (line == nullptr) {
    return CLI_EMPTY;
  }
  const char *cur = cliSkipSpace(line);
  if (*cur == '\0') {
    return CLI_EMPTY;
  }

  char cmd[24];
  char a1[24];
  char a2[24];
  char a3[24];
  if (!cliNextToken(cur, cmd, sizeof(cmd))) {
    return CLI_EMPTY;
  }
  const bool has1 = cliNextToken(cur, a1, sizeof(a1));
  const bool has2 = cliNextToken(cur, a2, sizeof(a2));
  const bool has3 = cliNextToken(cur, a3, sizeof(a3));
  (void)has3;

  if (cliEq(cmd, "help") || cliEq(cmd, "?")) {
    if (cb.help != nullptr) {
      cb.help(cb.ctx);
    } else {
      printDefaultHelp(cb);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "info")) {
    if (cb.info != nullptr) {
      cb.info(cb.ctx);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "cal")) {
    if (cb.cal != nullptr) {
      cb.cal(cb.ctx);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "imu")) {
    if (!has1) {
      if (cb.imu != nullptr) {
        cb.imu(cb.ctx);
      }
      return CLI_OK;
    }
    if (cliEq(a1, "stream")) {
      int on = 0;
      if (!has2 || !parseFlag01(a2, on)) {
        cliWrite(cb, "ERR imu stream <0|1>\n");
        return CLI_BAD_ARGS;
      }
      if (cb.imuStream != nullptr) {
        cb.imuStream(cb.ctx, on);
      }
      return CLI_OK;
    }
    cliWrite(cb, "ERR imu [stream <0|1>]\n");
    return CLI_BAD_ARGS;
  }
  if (cliEq(cmd, "mood")) {
    EyeMood mood = MOOD_DEFAULT;
    if (!has1 || !parseMoodToken(a1, mood)) {
      cliWrite(cb, "ERR mood <name>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.mood != nullptr) {
      cb.mood(cb.ctx, mood);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "anim")) {
    CliAnim anim = CLI_ANIM_BLINK;
    if (!has1 || !parseAnimToken(a1, has2 ? a2 : "", anim)) {
      cliWrite(cb, "ERR anim <name>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.anim != nullptr) {
      cb.anim(cb.ctx, anim);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "pos")) {
    GazePos pos = POS_CENTER;
    if (!has1 || !parsePosToken(a1, pos)) {
      cliWrite(cb, "ERR pos <c|n|ne|e|se|s|sw|w|nw>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.pos != nullptr) {
      cb.pos(cb.ctx, pos);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "theme")) {
    EyeTheme theme = THEME_CYAN_NEON;
    if (!has1 || !parseThemeToken(a1, theme)) {
      cliWrite(cb, "ERR theme <name>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.theme != nullptr) {
      cb.theme(cb.ctx, theme);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "cyclops") || cliEq(cmd, "sweat") || cliEq(cmd, "curious") ||
      cliEq(cmd, "mute") || cliEq(cmd, "hud") || cliEq(cmd, "inv")) {
    int on = 0;
    if (!has1 || !parseFlag01(a1, on)) {
      cliWrite(cb, "ERR flag <0|1>\n");
      return CLI_BAD_ARGS;
    }
    if (cliEq(cmd, "cyclops") && cb.cyclops != nullptr) {
      cb.cyclops(cb.ctx, on);
    } else if (cliEq(cmd, "sweat") && cb.sweat != nullptr) {
      cb.sweat(cb.ctx, on);
    } else if (cliEq(cmd, "curious") && cb.curious != nullptr) {
      cb.curious(cb.ctx, on);
    } else if (cliEq(cmd, "mute") && cb.mute != nullptr) {
      cb.mute(cb.ctx, on);
    } else if (cliEq(cmd, "hud") && cb.hud != nullptr) {
      cb.hud(cb.ctx, on);
    } else if (cliEq(cmd, "inv") && cb.inv != nullptr) {
      cb.inv(cb.ctx, on);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "event")) {
    MotionEvent ev = EVT_NONE;
    if (!has1 || !parseEventToken(a1, ev)) {
      cliWrite(cb, "ERR event <name>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.event != nullptr) {
      cb.event(cb.ctx, ev);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "sfx")) {
    RoboSfx id = SFX_NONE;
    int playAll = 0;
    if (!has1 || !parseSfxToken(a1, id, playAll)) {
      cliWrite(cb, "ERR sfx <name|all>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.sfx != nullptr) {
      cb.sfx(cb.ctx, id, playAll);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "vol")) {
    int pct = 0;
    if (!has1 || !parseInt(a1, pct) || pct < 0 || pct > 100) {
      cliWrite(cb, "ERR vol <0..100>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.vol != nullptr) {
      cb.vol(cb.ctx, pct);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "spi")) {
    float mhz = 0.0f;
    if (!has1 || !parseFloat(a1, mhz) || mhz < 1.0f || mhz > 80.0f) {
      cliWrite(cb, "ERR spi <MHz>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.spi != nullptr) {
      cb.spi(cb.ctx, mhz);
    }
    return CLI_OK;
  }
  if (cliEq(cmd, "rot")) {
    int rot = 0;
    if (!has1 || !parseInt(a1, rot) || rot < 0 || rot > 3) {
      cliWrite(cb, "ERR rot <0..3>\n");
      return CLI_BAD_ARGS;
    }
    if (cb.rot != nullptr) {
      cb.rot(cb.ctx, rot);
    }
    return CLI_OK;
  }

  cliWrite(cb, "ERR unknown command (help)\n");
  return CLI_UNKNOWN;
}

#ifdef ARDUINO
class RoboSerialConsole {
 public:
  void begin(const RoboCliCallbacks &cb) {
    cb_ = cb;
    collector_.reset();
  }

  void poll() {
    char line[LineCollector::kCap];
    while (Serial.available() > 0) {
      const int raw = Serial.read();
      if (raw < 0) {
        break;
      }
      bool dropped = false;
      if (collector_.feed(static_cast<char>(raw), line, sizeof(line), &dropped)) {
        dispatchRoboLine(line, cb_);
      } else if (dropped) {
        cliWrite(cb_, "ERR line overflow\n");
      }
    }
  }

  LineCollector &collector() { return collector_; }

 private:
  RoboCliCallbacks cb_{};
  LineCollector collector_{};
};
#endif

}  // namespace roboeyes
