/*
  Host C++17 tests for TotoroBuddy Wave 4 choreography:
  friendship moods, formations, weather materials, gesture reactions,
  telemetry formatters, and the 11-act demo sequencer.
*/
#include "app_types.h"
#include "cli/demo_sequencer.h"
#include "cli/telemetry_formatter.h"
#include "sim/choreography_patterns.h"
#include "sim/friendship_system.h"
#include "sim/physics_materials.h"
#include "sim/reaction_mapper.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

void checkMsg(bool cond, const char *name, const char *detail) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s  (%s)\n", name, detail);
  }
}

bool in01(float v) { return v >= 0.0f && v <= 1.0f; }

void testFriendship() {
  std::printf("CASE friendship_system\n");

  FriendshipSystem fs;
  check(std::strcmp(fs.moodLabel(), "CURIOUS") == 0, "default mood CURIOUS");
  check(fs.comboStreak() == 0, "combo starts at 0");
  check(std::fabs(fs.bondLevel() - 14.0f) < 0.01f, "bond starts at 14");

  const float play0 = fs.playfulness();
  const float bond0 = fs.bondLevel();
  fs.onGesture(GESTURE_TAP, 0.80f);
  check(fs.playfulness() > play0, "tap raises playfulness");
  check(fs.bondLevel() > bond0, "tap raises bond");
  check(fs.comboStreak() == 1, "tap increments combo");

  fs.onGesture(GESTURE_NONE, 1.0f);
  check(fs.comboStreak() == 1, "NONE gesture ignored");
  fs.onGesture(static_cast<MotionGesture>(40), 1.0f);
  check(fs.comboStreak() == 1, "invalid gesture ignored");

  const float excite0 = fs.excitement();
  fs.onGesture(GESTURE_SHAKE_HARD, 1.0f);
  check(fs.excitement() > excite0, "hard shake raises excitement");
  check(fs.dizzy() > 0.0f, "hard shake raises dizzy");

  const float bond1 = fs.bondLevel();
  fs.onBellyBounce();
  check(fs.bondLevel() > bond1 + 1.0f, "belly bounce raises bond");
  const float play1 = fs.playfulness();
  fs.onBuddyBump();
  check(fs.playfulness() > play1, "buddy bump raises playfulness");

  fs.reset();
  fs.onGesture(GESTURE_STILL_SLEEP, 1.0f);
  check(std::strcmp(fs.moodLabel(), "SLEEPY") == 0, "mood SLEEPY");

  fs.reset();
  fs.onGesture(GESTURE_GENTLE_ROCK, 1.0f);
  check(std::strcmp(fs.moodLabel(), "COZY") == 0, "mood COZY");
  check(fs.comboStreak() == 0, "gentle rock clears combo");

  fs.reset();
  for (int i = 0; i < 3; ++i) fs.onGesture(GESTURE_TAP, 1.0f);
  check(std::strcmp(fs.moodLabel(), "PLAYFUL") == 0, "mood PLAYFUL");

  fs.reset();
  for (int i = 0; i < 6; ++i) fs.onGesture(GESTURE_SHAKE_HARD, 1.0f);
  const char *maybeEcstatic = fs.moodLabel();
  check(std::strcmp(maybeEcstatic, "ECSTATIC") == 0 || std::strcmp(maybeEcstatic, "DIZZY") == 0,
        "hard-shake storm reaches ECSTATIC or DIZZY");
  if (std::strcmp(fs.moodLabel(), "ECSTATIC") != 0) {
    fs.reset();
    for (int i = 0; i < 8; ++i) {
      fs.onGesture(GESTURE_DOUBLE_TAP, 1.0f);
      fs.onBellyBounce();
    }
  }
  if (fs.excitement() >= 0.82f && fs.playfulness() >= 0.52f && fs.dizzy() < 0.55f) {
    check(std::strcmp(fs.moodLabel(), "ECSTATIC") == 0, "mood ECSTATIC");
  } else {
    fs.reset();
    for (int i = 0; i < 10; ++i) fs.onBellyBounce();
    check(fs.excitement() >= 0.82f && fs.playfulness() >= 0.52f, "belly storm fills ecstatic meters");
    check(std::strcmp(fs.moodLabel(), "ECSTATIC") == 0, "mood ECSTATIC");
  }

  fs.reset();
  fs.onGesture(GESTURE_SPIN_CW, 1.0f);
  fs.onGesture(GESTURE_SPIN_CCW, 1.0f);
  check(fs.dizzy() >= 0.55f, "spins fill dizzy");
  check(std::strcmp(fs.moodLabel(), "DIZZY") == 0, "mood DIZZY");

  const char *labels[] = {"DIZZY", "ECSTATIC", "SLEEPY", "PLAYFUL", "COZY", "CURIOUS"};
  bool seen[6] = {};
  auto mark = [&](const char *lab) {
    for (int i = 0; i < 6; ++i) {
      if (std::strcmp(lab, labels[i]) == 0) seen[i] = true;
    }
  };

  fs.reset();
  mark(fs.moodLabel());
  fs.onGesture(GESTURE_STILL_SLEEP, 1.0f);
  mark(fs.moodLabel());
  fs.reset();
  fs.onGesture(GESTURE_GENTLE_ROCK, 1.0f);
  mark(fs.moodLabel());
  fs.reset();
  for (int i = 0; i < 3; ++i) fs.onGesture(GESTURE_TAP, 1.0f);
  mark(fs.moodLabel());
  fs.reset();
  for (int i = 0; i < 10; ++i) fs.onBellyBounce();
  mark(fs.moodLabel());
  fs.reset();
  fs.onGesture(GESTURE_SPIN_CW, 1.0f);
  fs.onGesture(GESTURE_FLIP_UPSIDE_DOWN, 1.0f);
  mark(fs.moodLabel());

  for (int i = 0; i < 6; ++i) {
    check(seen[i], labels[i]);
  }

  fs.reset();
  for (int i = 0; i < 80; ++i) {
    fs.onGesture(GESTURE_SHAKE_HARD, 1.0f);
    fs.onBellyBounce();
    fs.update(0.05f);
  }
  check(in01(fs.excitement()) && in01(fs.coziness()) && in01(fs.playfulness()) &&
            in01(fs.dizzy()),
        "mood meters clamp to [0,1]");
  check(fs.bondLevel() >= 0.0f && fs.bondLevel() <= 100.0f, "bond clamps to [0,100]");

  fs.reset();
  fs.onGesture(GESTURE_TAP, 1.0f);
  check(fs.comboStreak() == 1, "combo armed");
  fs.update(1.0f);
  fs.update(1.0f);
  fs.update(1.0f);
  check(fs.comboStreak() == 0, "idle timeout clears combo");

  fs.onGesture(GESTURE_TILT_LEFT, 0.01f);
  fs.onGesture(GESTURE_TILT_RIGHT, 2.0f);
  fs.onGesture(GESTURE_TILT_FORWARD, 0.5f);
  fs.onGesture(GESTURE_TILT_BACK, 0.5f);
  fs.onGesture(GESTURE_FREEFALL, 0.5f);
  check(in01(fs.excitement()), "remaining gestures keep meters clamped");
}

bool formationInside(const FormationTargets &t) {
  for (int i = 0; i < CHAR_COUNT; ++i) {
    const CharId id = static_cast<CharId>(i);
    const float half = formationHalfW(id);
    const float x = t.targetX[i];
    if (x < half - 0.001f || x > kFormationScreenW - half + 0.001f) return false;
  }
  return true;
}

void testFormations() {
  std::printf("CASE choreography_patterns\n");

  check(formationHalfW(CHAR_BIG) == 28.0f, "Big half width");
  check(formationHalfW(CHAR_CHU) == 20.0f, "Chu half width");
  check(formationHalfW(CHAR_CHIBI) == 16.0f, "Chibi half width");
  check(clampFormationX(CHAR_BIG, -40.0f) == 28.0f, "clamp left");
  check(clampFormationX(CHAR_BIG, 400.0f) == 292.0f, "clamp right");

  const float leaders[] = {-80.0f, 0.0f, 40.0f, 160.0f, 280.0f, 400.0f};
  for (float x : leaders) {
    FormationTargets paradeR = planParade(x, true);
    FormationTargets paradeL = planParade(x, false);
    FormationTargets umb = planUmbrellaShelter(x);
    FormationTargets seed = planSeedDanceCircle(x);
    FormationTargets nap = planNapPile(x);
    char detail[80];
    std::snprintf(detail, sizeof(detail), "leader=%.1f", x);
    checkMsg(formationInside(paradeR), "parade right stays in bounds", detail);
    checkMsg(formationInside(paradeL), "parade left stays in bounds", detail);
    checkMsg(formationInside(umb), "umbrella shelter stays in bounds", detail);
    checkMsg(formationInside(seed), "seed-dance circle stays in bounds", detail);
    checkMsg(formationInside(nap), "nap pile stays in bounds", detail);
    check(!paradeR.faceTowardCenter && !paradeL.faceTowardCenter, "parade faces travel");
    check(umb.faceTowardCenter && seed.faceTowardCenter && nap.faceTowardCenter,
          "huddle formations face center");
  }

  FormationTargets ball = planBallPassRelay();
  check(formationInside(ball), "ball-pass relay stays in bounds");
  check(ball.faceTowardCenter, "ball-pass faces center");
  check(ball.targetX[CHAR_CHU] < ball.targetX[CHAR_BIG] &&
            ball.targetX[CHAR_BIG] < ball.targetX[CHAR_CHIBI],
        "ball-pass Chu left, Big center, Chibi right");

  FormationTargets mid = planSeedDanceCircle(kFormationCenterX);
  check(std::fabs(mid.targetX[CHAR_BIG] - 160.0f) < 0.01f, "seed dance Big at center");
  check(mid.targetX[CHAR_CHU] < mid.targetX[CHAR_BIG] &&
            mid.targetX[CHAR_CHIBI] > mid.targetX[CHAR_BIG],
        "seed dance triangle");
}

void testMaterials() {
  std::printf("CASE physics_materials\n");

  const SurfaceMaterial rainy = materialForWeather(WEATHER_RAINY);
  const SurfaceMaterial sunny = materialForWeather(WEATHER_SUNNY);
  const SurfaceMaterial breezy = materialForWeather(WEATHER_BREEZY);
  const SurfaceMaterial twilight = materialForWeather(WEATHER_TWILIGHT);
  const SurfaceMaterial night = materialForWeather(WEATHER_STARRY_NIGHT);
  const SurfaceMaterial fallback = materialForWeather(static_cast<WeatherMood>(20));

  char detail[80];
  std::snprintf(detail, sizeof(detail), "rainy=%.2f sunny=%.2f", rainy.groundFriction,
                sunny.groundFriction);
  checkMsg(rainy.groundFriction < sunny.groundFriction, "rainy friction < sunny friction",
           detail);
  check(rainy.tiltAccelScale > sunny.tiltAccelScale, "rain couples tilt more");
  check(breezy.airDrag < sunny.airDrag, "breeze reduces air drag");
  check(twilight.groundFriction == night.groundFriction, "night shares twilight grip");
  check(fallback.groundFriction == sunny.groundFriction, "unknown weather uses sunny");
  check(sunny.bounceRestitution > 0.0f && rainy.bounceRestitution > 0.0f,
        "bounce restitution positive");
}

void testReactionMapper() {
  std::printf("CASE reaction_mapper\n");

  for (uint8_t i = 0; i < GESTURE_COUNT; ++i) {
    const MotionGesture g = static_cast<MotionGesture>(i);
    const GestureReactionSpec spec = mapGestureReaction(g, 0);
    char detail[96];
    std::snprintf(detail, sizeof(detail), "%s scene=%u sfx=%u", gestureName(g),
                  static_cast<unsigned>(spec.scene), static_cast<unsigned>(spec.primarySfx));
    checkMsg(spec.scene < SCENE_COUNT, "gesture maps to valid scene", detail);
    checkMsg(spec.primarySfx < SFX_COUNT, "gesture maps to valid primary SFX", detail);
    checkMsg(spec.secondarySfx < SFX_COUNT, "gesture maps to valid secondary SFX", detail);
    checkMsg(spec.weatherHint < WEATHER_COUNT, "gesture maps to valid weather", detail);
    check(spec.banner != nullptr, "banner pointer is non-null");
    check(spec.shakeCamera >= 0.0f, "camera shake non-negative");
  }

  const GestureReactionSpec none = mapGestureReaction(GESTURE_NONE, 0);
  check(none.scene == SCENE_FREE_ROAM && none.primarySfx == SFX_NONE, "NONE is idle");

  const GestureReactionSpec invalid =
      mapGestureReaction(static_cast<MotionGesture>(40), 0);
  check(invalid.scene == none.scene && invalid.primarySfx == none.primarySfx,
        "invalid gesture falls back to NONE");

  const GestureReactionSpec shake0 = mapGestureReaction(GESTURE_SHAKE_MILD, 0);
  const GestureReactionSpec shake1 = mapGestureReaction(GESTURE_SHAKE_MILD, 1);
  const GestureReactionSpec shake2 = mapGestureReaction(GESTURE_SHAKE_MILD, 2);
  const GestureReactionSpec shake3 = mapGestureReaction(GESTURE_SHAKE_MILD, 3);
  const GestureReactionSpec shake9 = mapGestureReaction(GESTURE_SHAKE_MILD, 9);

  check(shake0.scene == SCENE_FREE_ROAM && std::strcmp(shake0.banner, "SHAKE") == 0,
        "combo 0 keeps mild shake");
  check(shake1.scene == SCENE_FREE_ROAM, "combo 1 keeps mild shake");
  check(shake2.shakeCamera > shake0.shakeCamera, "combo 2 escalates camera shake");
  check(std::strcmp(shake2.banner, "SHAKE x2") == 0, "combo 2 banner");
  check(shake3.scene == SCENE_SPIN_VORTEX, "combo 3 escalates to vortex");
  check(shake3.primarySfx == SFX_SPIN_TWIRL, "combo 3 uses spin SFX");
  check(std::strcmp(shake3.banner, "VORTEX!") == 0, "combo 3 banner");
  check(shake9.scene == SCENE_SPIN_VORTEX && shake9.overrideWeather, "combo 9 stays vortex");

  const GestureReactionSpec hard = mapGestureReaction(GESTURE_SHAKE_HARD, 0);
  check(hard.scene == SCENE_EARTHQUAKE, "hard shake is earthquake");
  const GestureReactionSpec hardCombo = mapGestureReaction(GESTURE_SHAKE_HARD, 5);
  check(hardCombo.scene == SCENE_EARTHQUAKE, "hard shake ignores mild combo table");
}

void testTelemetry() {
  std::printf("CASE telemetry_formatter\n");

  InfoTelemetry info{};
  info.fps = 29.7f;
  info.drawMs = 12;
  info.freeHeap = 180000;
  info.displayW = 320;
  info.displayH = 240;
  info.rot = 1;
  info.inv = 1;
  info.spiMhz = 27.0f;
  info.frames = 521;
  info.bytes = 123456;
  info.imuOnline = true;
  info.imuAddr = 0x68;
  info.imuWho = 0x68;
  info.volPercent = 42;
  info.muted = false;
  info.scene = SCENE_PARADE;
  info.skippedStrips = 7;
  info.bigState = 1;
  info.chuState = 2;
  info.chibiState = 3;

  char buf[512];
  int n = formatInfoLine(buf, sizeof(buf), info);
  check(n > 0, "INFO format returns length");
  check(std::strstr(buf, "INFO ") == buf, "INFO prefix");
  check(std::strstr(buf, "fps=") != nullptr, "INFO has fps");
  check(std::strstr(buf, "freeHeap=180000") != nullptr, "INFO has freeHeap");
  check(std::strstr(buf, "display=320x240") != nullptr, "INFO has display");
  check(std::strstr(buf, "frames=521") != nullptr, "INFO has frames");
  check(std::strstr(buf, "spi=") != nullptr, "INFO has spi");
  check(std::strstr(buf, "imu=ONLINE") != nullptr, "INFO has imu");
  check(std::strstr(buf, "vol=42%") != nullptr, "INFO has vol");
  check(std::strstr(buf, "scene=PARADE") != nullptr, "INFO has scene");
  check(std::strstr(buf, "skippedStrips=7") != nullptr, "INFO has skippedStrips");

  n = formatInfoLine(buf, sizeof(buf), 30.0f, 111u, 320, 240, 9, 27.0f, false, 10,
                     SCENE_FREE_ROAM, 2);
  check(n > 0 && std::strstr(buf, "imu=OFFLINE") != nullptr, "compact INFO overload");

  ImuTelemetry imu{};
  imu.online = true;
  imu.addr = 0x68;
  imu.who = 0x68;
  imu.err = 0;
  imu.ax = 0.01f;
  imu.ay = -0.02f;
  imu.az = 0.99f;
  imu.mag = 1.00f;
  imu.gx = 1.5f;
  imu.gy = -2.5f;
  imu.gz = 0.25f;
  imu.pitch = 3.0f;
  imu.roll = -4.0f;
  imu.tiltX = 0.10f;
  imu.tiltY = -0.20f;
  imu.energy = 0.33f;
  imu.tempC = 26.5f;
  imu.upsideDown = false;
  imu.gesture = GESTURE_TAP;

  n = formatImuLine(buf, sizeof(buf), imu);
  check(n > 0 && std::strstr(buf, "IMU ") == buf, "IMU prefix");
  check(std::strstr(buf, "online=1") != nullptr, "IMU online");
  check(std::strstr(buf, "addr=0x68") != nullptr, "IMU addr");
  check(std::strstr(buf, "who=0x68") != nullptr, "IMU who");
  check(std::strstr(buf, "ax=") != nullptr && std::strstr(buf, "ay=") != nullptr &&
            std::strstr(buf, "az=") != nullptr,
        "IMU axes");
  check(std::strstr(buf, "|a|=") != nullptr, "IMU magnitude");
  check(std::strstr(buf, "gx=") != nullptr, "IMU gyro");
  check(std::strstr(buf, "temp=") != nullptr, "IMU temp");
  check(std::strstr(buf, "gesture=TAP") != nullptr, "IMU gesture");

  n = formatImuLine(buf, sizeof(buf), true, 0x69, 0x68, 0, 0, 1, 1, 0, 0, 0, 25.0f,
                    GESTURE_NONE);
  check(n > 0 && std::strstr(buf, "addr=0x69") != nullptr, "compact IMU overload");

  n = formatJsonTelemetry(buf, sizeof(buf), info, imu);
  check(n > 0 && buf[0] == '{' && buf[std::strlen(buf) - 1] == '}', "JSON object braces");
  check(std::strstr(buf, "\"fps\":") != nullptr, "JSON fps");
  check(std::strstr(buf, "\"scene\":\"PARADE\"") != nullptr, "JSON scene");
  check(std::strstr(buf, "\"gesture\":\"TAP\"") != nullptr, "JSON gesture");
  check(std::strstr(buf, "\"imu\":1") != nullptr, "JSON imu flag");

  char tiny[8];
  volatile size_t tinyCap = sizeof(tiny);
  std::memset(tiny, 'X', sizeof(tiny));
  n = formatInfoLine(tiny, tinyCap, info);
  check(n > 0, "truncated INFO still reports needed length");
  check(tiny[sizeof(tiny) - 1] == '\0', "truncated INFO is NUL-terminated");
  check(std::strlen(tiny) < sizeof(tiny), "truncated INFO fits buffer");

  std::memset(tiny, 'X', sizeof(tiny));
  n = formatImuLine(tiny, tinyCap, imu);
  check(tiny[sizeof(tiny) - 1] == '\0', "truncated IMU is NUL-terminated");

  std::memset(tiny, 'X', sizeof(tiny));
  n = formatJsonTelemetry(tiny, tinyCap, info, imu);
  check(tiny[sizeof(tiny) - 1] == '\0', "truncated JSON is NUL-terminated");

  check(formatInfoLine(nullptr, 16, info) == -1, "INFO null buffer rejected");
  check(formatImuLine(buf, 0, imu) == -1, "IMU zero capacity rejected");
  check(formatJsonTelemetry(nullptr, 8, info, imu) == -1, "JSON null buffer rejected");

  char one[1];
  one[0] = 'Z';
  volatile size_t oneCap = 1;
  n = formatInfoLine(one, oneCap, info);
  check(one[0] == '\0', "capacity-1 buffer becomes empty string");
}

void testDemoSequencer() {
  std::printf("CASE demo_sequencer\n");

  check(DemoSequencer::kActCount == 11, "11 demo acts");
  check(kDemoActSeconds == 3.5f, "act duration 3.5 s");

  DemoSequencer demo;
  check(!demo.isActive(), "idle before start");
  DemoStep step{};
  check(!demo.update(0.1f, step), "inactive update returns false");
  check(step.title != nullptr && std::strcmp(step.title, "idle") == 0, "inactive title idle");

  demo.start();
  check(demo.isActive(), "start activates sequencer");
  bool entered = demo.update(0.0f, step);
  check(entered, "first update enters act 0");
  check(step.actIndex == 0 && step.actCount == 11, "act 0 metadata");
  check(std::strcmp(step.title, "Boot Chime") == 0, "act 0 title");
  check(demo.currentAct() == 0, "currentAct 0");

  bool seen[11] = {};
  seen[0] = true;
  int enterCount = 1;
  for (int i = 0; i < 10; ++i) {
    entered = demo.update(kDemoActSeconds, step);
    check(entered, "act boundary returns entered");
    check(step.actIndex < 11, "act index in range");
    seen[step.actIndex] = true;
    ++enterCount;
    check(demo.currentAct() == step.actIndex, "currentAct tracks step");
    check(step.title != nullptr && step.title[0] != '\0', "act title present");
    check(step.scene < SCENE_COUNT, "act scene valid");
    check(step.sfx < SFX_COUNT, "act sfx valid");
    check(step.gesture < GESTURE_COUNT, "act gesture valid");
    check(step.weather < WEATHER_COUNT, "act weather valid");
  }
  check(enterCount == 11, "cycled through 11 acts");
  for (int i = 0; i < 11; ++i) check(seen[i], "every act index visited");

  entered = demo.update(kDemoActSeconds, step);
  check(entered && step.actIndex == 0, "sequencer loops cleanly to act 0");
  check(std::strcmp(demo.currentStep().title, "Boot Chime") == 0, "loop restores boot act");

  const DemoStep *acts = DemoSequencer::acts();
  check(acts != nullptr, "acts table exposed");
  for (uint8_t i = 0; i < DemoSequencer::kActCount; ++i) {
    check(acts[i].actIndex == i, "table actIndex matches slot");
    check(acts[i].actCount == 11, "table actCount is 11");
  }
  check(acts[4].injectGesture && acts[4].gesture == GESTURE_TAP, "tap act injects gesture");
  check(acts[10].scene == SCENE_COZY_NAP, "final act is cozy nap");

  demo.stop();
  check(!demo.isActive(), "stop deactivates");
  check(!demo.update(1.0f, step), "update after stop is idle");

  demo.start();
  demo.update(0.0f, step);
  demo.update(1.0f, step);
  check(!demo.update(1.0f, step) || demo.elapsedSec() < kDemoActSeconds,
        "partial act time does not enter next act");
  check(demo.currentAct() == 0, "still on act 0 before 3.5 s");
}

}  // namespace

int main() {
  std::printf("TotoroBuddy friendship / formations / materials / reactions / telemetry / demo tests\n");
  testFriendship();
  testFormations();
  testMaterials();
  testReactionMapper();
  testTelemetry();
  testDemoSequencer();
  std::printf("\n==== SUMMARY  pass=%d  fail=%d  total=%d ====\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
