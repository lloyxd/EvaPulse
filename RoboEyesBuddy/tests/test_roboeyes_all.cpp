/*
  EvaPulse RoboEyesBuddy — unified host C++17 verification suite.
  Tests RoboEyesEngine, EyesRenderer, PickupMotionClassifier, EyesBehaviorBrain,
  RoboAudio/RoboSfxBank, and RoboCli end-to-end with zero warnings.
*/

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "board_pins.h"
#include "eyes_types.h"
#include "display_driver.h"
#include "eyes/robo_eyes_engine.h"
#include "gfx/eyes_renderer.h"
#include "motion/mpu6050_driver.h"
#include "motion/pickup_detector.h"
#include "motion/motion_engine.h"
#include "audio/robo_sfx_bank.h"
#include "audio/robo_audio.h"
#include "sim/eyes_behavior.h"
#include "cli/robo_cli.h"

using namespace roboeyes;

static int gPass = 0;
static int gFail = 0;

static void check(bool ok, const char *msg) {
  if (ok) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", msg);
  }
}

static void testEyesEngineAndRenderer() {
  RoboEyesEngine eng;
  EyesRenderer ren;
  std::vector<uint16_t> fb(SCREEN_W * SCREEN_H, 0);

  for (uint8_t m = 0; m < MOOD_COUNT; ++m) {
    eng.begin();
    eng.setMood(static_cast<EyeMood>(m));
    eng.setSweat(m == MOOD_SURPRISED || m == MOOD_DIZZY || m == MOOD_SCARED);
    for (int i = 0; i < 20; ++i) eng.update(0.02f);
    ren.renderFullFrame(fb.data(), eng.state());
    int lit = 0;
    for (uint16_t px : fb) if (px != 0) ++lit;
    check(lit > 5000, "each RoboEyes mood renders crisp lit eyes");
  }

  // Test curiosity outer-eye boost when gazing right
  eng.begin();
  eng.setCuriosity(true);
  eng.setAnalogGaze(1.0f, 0.0f);
  for (int i = 0; i < 30; ++i) eng.update(0.02f);
  check(eng.state().right.h > eng.state().left.h + 4.0f, "curiosity enlarges outer eye on right gaze");

  // Test Cyclops merge
  eng.setCyclops(true);
  for (int i = 0; i < 40; ++i) eng.update(0.02f);
  check(eng.state().cyclops > 0.9f, "cyclops mode converges smoothly");

  // Test all one-shot anims stay finite
  eng.setCyclops(false);
  eng.animLaugh();
  eng.animConfused();
  eng.animDizzy();
  eng.animStartled();
  eng.blink();
  for (int i = 0; i < 30; ++i) eng.update(0.02f);
  check(std::isfinite(eng.state().left.cx) && std::isfinite(eng.state().right.h), "one-shot anims finite");
}

static void testPickupShakeAndBehavior() {
  PickupMotionClassifier clf;
  EyesBehaviorBrain brain;
  uint32_t tMs = 0;

  // 1) Rest on desk for 1.2s -> establishes onDesk_
  for (int i = 0; i < 120; ++i) {
    ImuRawSample s{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 34.0f, tMs, true};
    clf.update(s, 0.01f);
    tMs += 10;
  }
  check(!clf.state().hand_held, "starts resting on desk");

  // 2) Lift upward off desk (vertical acceleration + hand tilt) -> EVT_PICKED_UP!
  bool sawPickup = false;
  for (int i = 0; i < 35; ++i) {
    float az = (i < 15) ? 1.35f : 0.92f;
    float ax = (i >= 10) ? 0.30f : 0.05f;
    ImuRawSample s{ax, 0.05f, az, 35.0f, 20.0f, 10.0f, 34.0f, tMs, true};
    clf.update(s, 0.01f);
    BehaviorCommands cmd = brain.tick(clf.state(), 0.01f);
    if (clf.state().event == EVT_PICKED_UP) {
      sawPickup = true;
      check(cmd.targetMood == MOOD_SURPRISED, "pickup triggers SURPRISED mood");
      check(cmd.sfx == SFX_PICKUP, "pickup triggers SFX_PICKUP");
    }
    tMs += 10;
  }
  check(sawPickup && clf.state().hand_held, "pickup detected and hand_held latched");

  // 3) Put back down gently on desk for 1.0s -> EVT_PUT_DOWN!
  bool sawPutdown = false;
  for (int i = 0; i < 120; ++i) {
    ImuRawSample s{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 34.0f, tMs, true};
    clf.update(s, 0.01f);
    BehaviorCommands cmd = brain.tick(clf.state(), 0.01f);
    if (clf.state().event == EVT_PUT_DOWN) {
      sawPutdown = true;
      check(cmd.sfx == SFX_PUTDOWN, "putdown triggers SFX_PUTDOWN");
    }
    tMs += 10;
  }
  check(sawPutdown && !clf.state().hand_held, "putdown detected and hand_held cleared");

  // 4) Hard shake -> DIZZY -> repeated shake escalates to ANGRY!
  ImuMotionState mock{};
  mock.event = EVT_SHAKE_HARD;
  mock.event_intensity = 1.0f;
  mock.event_seq = 99;
  BehaviorCommands c1 = brain.tick(mock, 0.02f);
  check(c1.targetMood == MOOD_DIZZY && c1.sfx == SFX_DIZZY_SWIRL, "hard shake triggers DIZZY + swirl SFX");

  mock.event_seq = 100;
  BehaviorCommands c2 = brain.tick(mock, 0.02f);
  check(c2.targetMood == MOOD_ANGRY && c2.sfx == SFX_ANGRY_GRUMBLE, "repeated hard shake escalates to ANGRY");

  // 5) Upside down -> SCARED
  mock.event = EVT_UPSIDE_DOWN;
  mock.upside_down = true;
  mock.event_seq = 101;
  BehaviorCommands c3 = brain.tick(mock, 0.02f);
  check(c3.targetMood == MOOD_SCARED && c3.sweat && c3.sfx == SFX_SCARED_TRILL, "upside down triggers SCARED");
}

static void testAudioAndCli() {
  RoboAudio audio;
  audio.begin();
  std::vector<int16_t> pcm(512, 0);
  for (uint8_t s = 1; s < SFX_COUNT; ++s) {
    audio.play(static_cast<RoboSfx>(s), 1.0f);
    audio.renderBlock(pcm.data(), 256);
    int32_t peak = 0;
    for (int16_t v : pcm) {
      int32_t a = v < 0 ? -v : v;
      if (a > peak) peak = a;
    }
    check(peak > 100 && peak <= 32767, "every RoboSfx renders audible bounded PCM");
  }

  // CLI validation including NaN rejection
  RoboCliCallbacks cb{};
  int moodHits = 0;
  cb.ctx = &moodHits;
  cb.mood = [](void *c, EyeMood) { ++(*static_cast<int *>(c)); };
  check(dispatchRoboLine("mood happy", cb) == CLI_OK && moodHits == 1, "CLI mood happy");
  check(dispatchRoboLine("event pickup", cb) == CLI_OK, "CLI event pickup");
  check(dispatchRoboLine("spi nan", cb) == CLI_BAD_ARGS, "CLI rejects spi nan");
  check(dispatchRoboLine("spi inf", cb) == CLI_BAD_ARGS, "CLI rejects spi inf");
  check(dispatchRoboLine("unknown_cmd", cb) == CLI_UNKNOWN, "CLI rejects unknown cmd");
}

int main() {
  testEyesEngineAndRenderer();
  testPickupShakeAndBehavior();
  testAudioAndCli();
  std::printf("ROBOEYES_TEST pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
