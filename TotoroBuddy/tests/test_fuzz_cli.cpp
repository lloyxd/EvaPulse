/*
  Wave 6 adversarial fuzz: Serial CLI dispatchLine.
  500+ hostile inputs; zero crashes; strict boolean validation.
*/
#include "cli/serial_console.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;
int gInputs = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", name);
  }
}

struct CbHits {
  int total = 0;
  int help = 0;
  int info = 0;
  int imu = 0;
  int imuStream = 0;
  int cal = 0;
  int axis = 0;
  int sfx = 0;
  int sfxSweep = 0;
  int vol = 0;
  int mute = 0;
  int gesture = 0;
  int scene = 0;
  int charAnim = 0;
  int weather = 0;
  int spi = 0;
  int rot = 0;
  int inv = 0;
  int hud = 0;
  int test = 0;
  int sens = 0;
  int mount = 0;
  int melody = 0;
  int demo = 0;
  int eq = 0;
  int dirty = 0;
  int metrics = 0;
  int bond = 0;
  int json = 0;
  int save = 0;
  float lastSpi = 0.0f;
  int lastVol = -999;
};

CbHits gHits;

void resetHits() { gHits = CbHits{}; }

void bump() { ++gHits.total; }

void cbHelp(void *) {
  bump();
  ++gHits.help;
}
void cbInfo(void *) {
  bump();
  ++gHits.info;
}
void cbImu(void *) {
  bump();
  ++gHits.imu;
}
void cbImuStream(void *, bool) {
  bump();
  ++gHits.imuStream;
}
void cbCal(void *) {
  bump();
  ++gHits.cal;
}
void cbAxis(void *, int8_t, int8_t, int8_t, bool) {
  bump();
  ++gHits.axis;
}
void cbSfx(void *, SfxId) {
  bump();
  ++gHits.sfx;
}
void cbSfxSweep(void *) {
  bump();
  ++gHits.sfxSweep;
}
void cbVol(void *, int pct) {
  bump();
  ++gHits.vol;
  gHits.lastVol = pct;
}
void cbMute(void *, bool) {
  bump();
  ++gHits.mute;
}
void cbGesture(void *, MotionGesture, float) {
  bump();
  ++gHits.gesture;
}
void cbScene(void *, TrioScene) {
  bump();
  ++gHits.scene;
}
void cbChar(void *, CharId, AnimSlot) {
  bump();
  ++gHits.charAnim;
}
void cbWeather(void *, WeatherMood) {
  bump();
  ++gHits.weather;
}
void cbSpi(void *, float mhz) {
  bump();
  ++gHits.spi;
  gHits.lastSpi = mhz;
}
void cbRot(void *, uint8_t) {
  bump();
  ++gHits.rot;
}
void cbInv(void *, bool) {
  bump();
  ++gHits.inv;
}
void cbHud(void *, bool) {
  bump();
  ++gHits.hud;
}
void cbTest(void *) {
  bump();
  ++gHits.test;
}
void cbSens(void *, SensitivityPreset) {
  bump();
  ++gHits.sens;
}
void cbMount(void *, MountPreset) {
  bump();
  ++gHits.mount;
}
void cbMelody(void *, MelodyId) {
  bump();
  ++gHits.melody;
}
void cbDemo(void *, bool) {
  bump();
  ++gHits.demo;
}
void cbEq(void *, bool) {
  bump();
  ++gHits.eq;
}
void cbDirty(void *, bool) {
  bump();
  ++gHits.dirty;
}
void cbMetrics(void *) {
  bump();
  ++gHits.metrics;
}
void cbBond(void *) {
  bump();
  ++gHits.bond;
}
void cbJson(void *, bool) {
  bump();
  ++gHits.json;
}
void cbSave(void *) {
  bump();
  ++gHits.save;
}

ConsoleCallbacks makeLiveCallbacks() {
  ConsoleCallbacks cb{};
  cb.ctx = &gHits;
  cb.onHelp = cbHelp;
  cb.onInfo = cbInfo;
  cb.onImuSnapshot = cbImu;
  cb.onImuStream = cbImuStream;
  cb.onCalibrate = cbCal;
  cb.onAxisMap = cbAxis;
  cb.onPlaySfx = cbSfx;
  cb.onSfxSweep = cbSfxSweep;
  cb.onVolume = cbVol;
  cb.onMute = cbMute;
  cb.onGesture = cbGesture;
  cb.onScene = cbScene;
  cb.onCharAnim = cbChar;
  cb.onWeather = cbWeather;
  cb.onSpiMhz = cbSpi;
  cb.onRotation = cbRot;
  cb.onInvert = cbInv;
  cb.onHud = cbHud;
  cb.onColorTest = cbTest;
  cb.onSensitivity = cbSens;
  cb.onMount = cbMount;
  cb.onMelody = cbMelody;
  cb.onDemo = cbDemo;
  cb.onEq = cbEq;
  cb.onDirty = cbDirty;
  cb.onMetrics = cbMetrics;
  cb.onBond = cbBond;
  cb.onJsonMode = cbJson;
  cb.onSaveConfig = cbSave;
  return cb;
}

ConsoleCallbacks makeNullCallbacks() {
  ConsoleCallbacks cb{};
  cb.ctx = nullptr;
  return cb;
}

bool isSpaceAscii(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

char lowerAscii(char c) {
  if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
  return c;
}

// Independent tokenizer matching the documented CLI contract.
bool tokenizeOracle(const char *line, std::vector<std::string> &out) {
  out.clear();
  if (line == nullptr) return false;
  const char *p = line;
  while (*p && out.size() < kConsoleMaxTokens) {
    while (*p && isSpaceAscii(*p)) ++p;
    if (!*p) break;
    std::string tok;
    while (*p && !isSpaceAscii(*p) && tok.size() < kConsoleMaxTokenLen) {
      tok.push_back(lowerAscii(*p++));
    }
    while (*p && !isSpaceAscii(*p)) ++p;
    out.push_back(tok);
  }
  return true;
}

bool parseIntOracle(const std::string &s, long &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || (end && *end != '\0')) return false;
  out = v;
  return true;
}

bool parseFloatOracle(const std::string &s, float &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  const float v = std::strtof(s.c_str(), &end);
  if (end == s.c_str() || (end && *end != '\0')) return false;
  out = v;
  return true;
}

bool parseBoolOracle(const std::string &s) {
  return s == "0" || s == "1" || s == "off" || s == "on" || s == "false" ||
         s == "true";
}

bool isSfxOracle(const std::string &n) {
  static const char *kNames[] = {
      "boot",       "shake",      "quake",     "tap",        "dtap",
      "tilt_l",     "tilt_r",     "flip",      "spin",       "freefall",
      "bounce",     "ocarina",    "dance",     "roar",       "chu",
      "chibi",      "purr",       "rain",      "land",       "all",
      "sweep",      "boot_chime", "chime",     "shake_mild", "mild",
      "earthquake", "shake_earthquake", "boing", "tap_boing", "pop",
      "double_tap", "whoosh_l",   "left",      "whoosh_r",   "right",
      "float",      "twirl",      "whee",      "fall",       "belly",
      "trio",       "trio_ocarina", "seed",    "seed_dance", "laugh",
      "big",        "chirp",      "squeak",    "sleep",      "drop",
      "thud"};
  for (const char *name : kNames) {
    if (n == name) return true;
  }
  long v = 0;
  if (parseIntOracle(n, v) && v > 0 && v < static_cast<long>(SFX_COUNT)) return true;
  return false;
}

bool isGestureOracle(const std::string &n) {
  return n == "shake" || n == "mild" || n == "hard" || n == "quake" ||
         n == "earthquake" || n == "tap" || n == "dtap" || n == "double" ||
         n == "doubletap" || n == "left" || n == "right" || n == "fwd" ||
         n == "forward" || n == "back" || n == "flip" || n == "spin" ||
         n == "fall" || n == "freefall" || n == "rock" || n == "sleep" ||
         n == "nap";
}

bool isSceneOracle(const std::string &n) {
  return n == "roam" || n == "free" || n == "free_roam" || n == "parade" ||
         n == "bounce" || n == "belly" || n == "rain" || n == "umbrella" ||
         n == "quake" || n == "earthquake" || n == "dance" || n == "seed" ||
         n == "peekaboo" || n == "peek" || n == "ball" || n == "float" ||
         n == "spin" || n == "zerog" || n == "zero" || n == "zero_g" ||
         n == "nap" || n == "sleep";
}

bool isCharOracle(const std::string &n) {
  return n == "big" || n == "totoro" || n == "chu" || n == "chibi";
}

bool isWeatherOracle(const std::string &n) {
  return n == "sunny" || n == "sun" || n == "breezy" || n == "breeze" ||
         n == "wind" || n == "rainy" || n == "rain" || n == "twilight" ||
         n == "dusk" || n == "night" || n == "starry" || n == "starry_night";
}

bool isSensOracle(const std::string &n) {
  return n == "gentle" || n == "normal" || n == "hyper";
}

bool isMountOracle(const std::string &n) {
  return n == "flat" || n == "rot90" || n == "rot180" || n == "rot270" ||
         n == "vfront" || n == "vback";
}

bool isMelodyOracle(const std::string &n) {
  return n == "boot" || n == "seed" || n == "rain" || n == "parade" ||
         n == "celebrate" || n == "stop";
}

// Strict documented grammar. Non-finite SPI values are invalid.
bool oracleAccept(const char *line) {
  if (line == nullptr) return false;
  std::vector<std::string> tok;
  tokenizeOracle(line, tok);
  if (tok.empty()) return true;
  const std::string &cmd = tok[0];
  const size_t n = tok.size();

  if (cmd == "help" || cmd == "?") return n == 1;
  if (cmd == "info") return n == 1;
  if (cmd == "imu") {
    if (n == 1) return true;
    return n == 3 && tok[1] == "stream" && parseBoolOracle(tok[2]);
  }
  if (cmd == "cal" || cmd == "calibrate") return n == 1;
  if (cmd == "axis") {
    if (n != 4 && n != 5) return false;
    long sx = 0, sy = 0, sz = 0;
    if (!parseIntOracle(tok[1], sx) || !parseIntOracle(tok[2], sy) ||
        !parseIntOracle(tok[3], sz)) {
      return false;
    }
    if (sx < -128 || sx > 127 || sy < -128 || sy > 127 || sz < -128 || sz > 127) {
      return false;
    }
    if (n == 5) {
      return tok[4] == "swap" || tok[4] == "xy" || parseBoolOracle(tok[4]);
    }
    return true;
  }
  if (cmd == "sfx") return n == 2 && isSfxOracle(tok[1]);
  if (cmd == "vol" || cmd == "volume") {
    long pct = 0;
    return n == 2 && parseIntOracle(tok[1], pct) && pct >= 0 && pct <= 100;
  }
  if (cmd == "mute") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "gesture") return n == 2 && isGestureOracle(tok[1]);
  if (cmd == "scene") return n == 2 && isSceneOracle(tok[1]);
  if (cmd == "char" || cmd == "anim") {
    long slot = 0;
    return n == 3 && isCharOracle(tok[1]) && parseIntOracle(tok[2], slot) &&
           slot >= 0 && slot < static_cast<long>(ANIM_SLOT_COUNT);
  }
  if (cmd == "weather") return n == 2 && isWeatherOracle(tok[1]);
  if (cmd == "spi") {
    float mhz = 0.0f;
    if (n != 2 || !parseFloatOracle(tok[1], mhz)) return false;
    return std::isfinite(static_cast<double>(mhz)) && mhz > 0.0f;
  }
  if (cmd == "rot" || cmd == "rotation") {
    long rot = 0;
    return n == 2 && parseIntOracle(tok[1], rot) && rot >= 0 && rot <= 3;
  }
  if (cmd == "inv" || cmd == "invert") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "hud") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "test") return n == 1;
  if (cmd == "sens") return n == 2 && isSensOracle(tok[1]);
  if (cmd == "mount") return n == 2 && isMountOracle(tok[1]);
  if (cmd == "melody") return n == 2 && isMelodyOracle(tok[1]);
  if (cmd == "demo") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "eq") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "dirty") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "metrics") return n == 1;
  if (cmd == "bond") return n == 1;
  if (cmd == "json") return n == 2 && parseBoolOracle(tok[1]);
  if (cmd == "save") return n == 1;
  return false;
}

void fuzzOne(const ConsoleCallbacks &live, const ConsoleCallbacks &nullCb,
             const char *line, const char *tag) {
  ++gInputs;
  const bool expect = oracleAccept(line);
  resetHits();
  const bool gotLive = dispatchLine(line, live);
  const int hits = gHits.total;
  const bool gotNull = dispatchLine(line, nullCb);

  char buf[192];
  std::snprintf(buf, sizeof(buf), "%s live-bool [%s]", tag, line ? line : "(null)");
  check(gotLive == expect, buf);
  std::snprintf(buf, sizeof(buf), "%s nullcb-bool [%s]", tag, line ? line : "(null)");
  check(gotNull == expect, buf);
  std::snprintf(buf, sizeof(buf), "%s callback-strict [%s]", tag, line ? line : "(null)");
  if (expect) {
    // Empty / whitespace fire no callbacks; recognized commands fire >= 1.
    std::vector<std::string> tok;
    tokenizeOracle(line, tok);
    if (tok.empty()) {
      check(hits == 0, buf);
    } else {
      check(hits >= 1, buf);
    }
  } else {
    check(hits == 0, buf);
  }

  if (gotLive && gHits.spi > 0) {
    check(std::isfinite(static_cast<double>(gHits.lastSpi)) && gHits.lastSpi > 0.0f,
          "SPI callback received a finite positive MHz");
  }
  if (gotLive && gHits.vol > 0) {
    check(gHits.lastVol >= 0 && gHits.lastVol <= 100, "volume callback in 0..100");
  }
}

void addOwned(std::vector<std::string> &owned, const std::string &s) {
  owned.push_back(s);
}

}  // namespace

int main() {
  const ConsoleCallbacks live = makeLiveCallbacks();
  const ConsoleCallbacks nullCb = makeNullCallbacks();

  std::vector<std::string> owned;
  owned.reserve(800);

  // Null pointer line.
  fuzzOne(live, nullCb, nullptr, "null-line");

  const char *kFixed[] = {
      "",
      " ",
      "   ",
      "\t",
      "\t\t  \t",
      "\r",
      "\n",
      " \t \r \n ",
      "help",
      "HELP",
      "HeLp",
      "?",
      "info",
      "INFO",
      "imu",
      "imu stream 0",
      "imu stream 1",
      "IMU STREAM ON",
      "imu stream off",
      "imu stream true",
      "imu stream false",
      "cal",
      "CALIBRATE",
      "axis -1 1 1",
      "axis -1 1 1 swap",
      "axis 1 -1 1 xy",
      "axis 0 0 0 0",
      "axis 127 -128 1 1",
      "sfx boot",
      "sfx SHAKE",
      "sfx all",
      "sfx sweep",
      "sfx 1",
      "sfx 19",
      "vol 0",
      "vol 100",
      "vol 42",
      "VOLUME 7",
      "mute 0",
      "mute 1",
      "mute on",
      "mute OFF",
      "gesture shake",
      "gesture hard",
      "gesture tap",
      "gesture dtap",
      "gesture left",
      "gesture right",
      "gesture fwd",
      "gesture back",
      "gesture flip",
      "gesture spin",
      "gesture fall",
      "gesture rock",
      "gesture sleep",
      "scene roam",
      "scene parade",
      "scene bounce",
      "scene rain",
      "scene quake",
      "scene dance",
      "scene peekaboo",
      "scene ball",
      "scene float",
      "scene spin",
      "scene zerog",
      "scene nap",
      "char big 0",
      "char chu 12",
      "char chibi 24",
      "anim totoro 3",
      "weather sunny",
      "weather breezy",
      "weather rainy",
      "weather twilight",
      "weather night",
      "spi 27",
      "spi 0.5",
      "spi 80",
      "rot 0",
      "rot 3",
      "rotation 2",
      "inv 0",
      "inv 1",
      "invert true",
      "hud 0",
      "hud 1",
      "test",
      "sens gentle",
      "sens normal",
      "sens hyper",
      "mount flat",
      "mount rot90",
      "mount rot180",
      "mount rot270",
      "mount vfront",
      "mount vback",
      "melody boot",
      "melody seed",
      "melody rain",
      "melody parade",
      "melody celebrate",
      "melody stop",
      "demo 0",
      "demo 1",
      "eq 0",
      "eq 1",
      "dirty 0",
      "dirty 1",
      "metrics",
      "bond",
      "json 0",
      "json 1",
      "save",
      // Rejects: extra tokens, partial prefixes, bad args.
      "help me",
      "info extra",
      "imu stream",
      "imu stream 2",
      "imu stream maybe",
      "imu snapshot",
      "cal now",
      "axis 1 1",
      "axis 1 1 1 1 1",
      "axis 128 1 1",
      "axis -129 1 1",
      "axis 1.5 1 1",
      "axis 1 1 1 maybe",
      "sfx",
      "sfx none",
      "sfx 0",
      "sfx 20",
      "sfx boot extra",
      "vol",
      "vol -1",
      "vol 101",
      "vol 50 extra",
      "vol 3.5",
      "vol +",
      "mute",
      "mute 2",
      "mute yes",
      "gesture",
      "gesture nope",
      "gesture tap extra",
      "scene",
      "scene moon",
      "scene roam extra",
      "char big",
      "char big -1",
      "char big 25",
      "char dog 1",
      "weather",
      "weather hail",
      "spi",
      "spi 0",
      "spi -4",
      "spi nan",
      "spi NaN",
      "spi inf",
      "spi Inf",
      "spi -inf",
      "spi +inf",
      "spi 1e999",
      "spi abc",
      "spi 27 extra",
      "rot -1",
      "rot 4",
      "rot 1 extra",
      "inv 2",
      "hud maybe",
      "test now",
      "sens",
      "sens wild",
      "mount sideways",
      "melody",
      "melody pause",
      "demo 2",
      "eq maybe",
      "dirty 9",
      "metrics now",
      "bond extra",
      "json",
      "save now",
      "hel",
      "inf",
      "in",
      "volum",
      "gestur",
      "scen",
      "weathe",
      "melod",
      "sav",
      "unknown",
      "??",
      "help?",
      "vol 2147483647",
      "vol -2147483648",
      "vol 999999999999",
      "rot 2147483647",
      "char big 2147483647",
      "axis 2147483647 1 1",
      "sfx -1",
      "sfx 999999",
  };

  for (const char *line : kFixed) {
    fuzzOne(live, nullCb, line, "fixed");
  }

  // 1000-char overflow lines.
  addOwned(owned, std::string(1000, 'a'));
  addOwned(owned, std::string(1000, ' '));
  addOwned(owned, std::string("help ") + std::string(1000, 'x'));
  addOwned(owned, std::string("vol ") + std::string(1000, '9'));
  addOwned(owned, std::string("spi ") + std::string(1000, '1'));
  addOwned(owned, std::string(23, 'h') + "elp");
  addOwned(owned, std::string("help") + std::string(996, '!'));
  addOwned(owned, std::string(1000, '\t'));
  {
    std::string mixed(1000, 'A');
    mixed.replace(0, 4, "HELP");
    addOwned(owned, mixed);
  }
  {
    std::string cmd = "gesture ";
    cmd += std::string(992, 't');
    addOwned(owned, cmd);
  }

  // Control characters embedded in otherwise plausible commands.
  addOwned(owned, std::string("help") + '\x01');
  addOwned(owned, std::string("\x01help"));
  addOwned(owned, std::string("vol\x02 10"));
  addOwned(owned, std::string("vol 1\x03"));
  addOwned(owned, std::string("mute 1\x7f"));
  addOwned(owned, std::string("scene roam\x1b"));
  addOwned(owned, std::string(1, '\x01'));
  addOwned(owned, std::string(8, '\x02'));
  addOwned(owned, std::string("sfx ") + '\0' + "boot");  // embedded NUL truncates C string
  {
    std::string s = "info";
    s.push_back('\0');
    s += "extra";
    // dispatchLine sees C string up to first NUL: "info" which is valid.
    addOwned(owned, s);
  }
  for (int c = 1; c < 32; ++c) {
    if (c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r') continue;
    std::string s = "hud ";
    s.push_back(static_cast<char>(c));
    addOwned(owned, s);
  }

  // Mixed-case valid and invalid families.
  const char *kVerbs[] = {"help", "info", "imu", "cal", "axis", "sfx", "vol",
                          "mute", "gesture", "scene", "char", "weather", "spi",
                          "rot", "inv", "hud", "test", "sens", "mount", "melody",
                          "demo", "eq", "dirty", "metrics", "bond", "json", "save"};
  for (const char *verb : kVerbs) {
    std::string up = verb;
    for (char &ch : up) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    addOwned(owned, up);
    addOwned(owned, up + " extra");
    std::string partial(verb);
    if (!partial.empty()) partial.pop_back();
    addOwned(owned, partial);
    addOwned(owned, std::string(verb) + "\t1");
  }

  // Numeric sweeps for range-checked commands.
  for (int v = -8; v <= 110; ++v) {
    addOwned(owned, "vol " + std::to_string(v));
    addOwned(owned, "rot " + std::to_string(v));
    addOwned(owned, "char big " + std::to_string(v));
    addOwned(owned, "sfx " + std::to_string(v));
    addOwned(owned, "axis " + std::to_string(v) + " 1 1");
  }
  const char *kFloats[] = {"0",     "-0",    "0.0",   "-1",     "1",
                           "27.5",  "1e2",   "1e-3",  "nan",    "NaN",
                           "inf",   "-inf",  "+inf",  "1e999",  "abc",
                           "27mhz", "++1",   ".",     "1.2.3",  "0x10"};
  for (const char *f : kFloats) {
    addOwned(owned, std::string("spi ") + f);
  }

  // Boolean token fuzz.
  const char *kBools[] = {"0", "1", "on", "off", "true", "false", "yes", "no",
                          "2", "-1", "ON", "True", "FALSE", ""};
  const char *kBoolCmds[] = {"mute", "hud", "inv", "demo", "eq", "dirty", "json"};
  for (const char *cmd : kBoolCmds) {
    for (const char *b : kBools) {
      if (b[0] == '\0') {
        addOwned(owned, cmd);
      } else {
        addOwned(owned, std::string(cmd) + " " + b);
        addOwned(owned, std::string(cmd) + " " + b + " extra");
      }
    }
  }

  // Extra-token and whitespace padding around valid commands.
  const char *kPad[] = {"help", "info", "cal", "test", "metrics", "bond", "save",
                        "vol 10", "mute 0", "spi 20", "scene roam"};
  for (const char *cmd : kPad) {
    addOwned(owned, std::string("  ") + cmd + "  ");
    addOwned(owned, std::string("\t") + cmd + "\t");
    addOwned(owned, std::string(cmd) + " leftover");
  }

  // Token-cap overflow: more than 8 tokens.
  addOwned(owned, "help a b c d e f g h i");
  addOwned(owned, "axis 1 1 1 swap extra extra extra");
  addOwned(owned, "imu stream 1 extra");

  for (const std::string &s : owned) {
    fuzzOne(live, nullCb, s.c_str(), "gen");
  }

  check(gInputs >= 500, "fuzz dispatched at least 500 adversarial inputs");

  std::printf("test_fuzz_cli: inputs=%d pass=%d fail=%d\n", gInputs, gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
