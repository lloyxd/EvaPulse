/*
  Host C++17 tests for TotoroBuddy Wave 4 world FX:
  dirty strips, emotion bubbles, day cycle, ground props, and transition FX.
*/
#include "app_types.h"
#include "board_pins.h"
#include "gfx/day_cycle.h"
#include "gfx/dirty_strip_tracker.h"
#include "gfx/emotion_bubbles.h"
#include "gfx/ground_props.h"
#include "gfx/rle_sprite.h"
#include "gfx/transition_fx.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace totoro;

namespace {

constexpr uint16_t kCanary = 0xA55A;
constexpr int kStripH = DirtyStripTracker::STRIP_H;
constexpr int kStripPixels = SCREEN_W * kStripH;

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

int countDiff(const uint16_t *a, const uint16_t *b, int n) {
  int d = 0;
  for (int i = 0; i < n; ++i) {
    if (a[i] != b[i]) ++d;
  }
  return d;
}

void fill(uint16_t *p, int n, uint16_t c) {
  for (int i = 0; i < n; ++i) p[i] = c;
}

ActorRenderState makeActor(CharId id, float x, float y) {
  ActorRenderState a{};
  a.id = id;
  a.anim = ANIM_IDLE;
  a.x = x;
  a.y = y;
  a.squash_x = 1.0f;
  a.squash_y = 1.0f;
  a.facing_left = false;
  a.grounded = true;
  a.z_order = static_cast<uint8_t>(id);
  return a;
}

MotionState restMotion() {
  MotionState m{};
  m.grav_y = 1.0f;
  m.total_accel_g = 1.0f;
  m.imu_online = true;
  return m;
}

void testDirtyStripTracker() {
  std::printf("CASE dirty_strip_tracker\n");

  check(DirtyStripTracker::STRIP_H == 16, "strip height 16");
  check(DirtyStripTracker::STRIP_COUNT == 15, "15 strips cover 240 px");

  DirtyStripTracker tracker;
  check(tracker.enabled(), "tracker enabled by default");

  std::vector<uint16_t> strip(static_cast<size_t>(kStripPixels), 0x1234);
  std::vector<uint16_t> neighbor(static_cast<size_t>(kStripPixels), 0x1234);
  tracker.beginFrame();
  check(tracker.stripChanged(0, strip.data(), strip.size()),
        "first paint after construct is dirty");
  for (int i = 1; i < DirtyStripTracker::STRIP_COUNT; ++i) {
    check(tracker.stripChanged(i, neighbor.data(), neighbor.size()),
          "forceAll marks every strip");
  }

  tracker.beginFrame();
  int skipped = 0;
  if (!tracker.stripChanged(0, strip.data(), strip.size())) ++skipped;
  for (int i = 1; i < DirtyStripTracker::STRIP_COUNT; ++i) {
    if (!tracker.stripChanged(i, neighbor.data(), neighbor.size())) ++skipped;
  }
  check(skipped == DirtyStripTracker::STRIP_COUNT, "unchanged strips skip");
  tracker.beginFrame();
  check(tracker.skippedLastFrame() == static_cast<uint8_t>(skipped),
        "skippedLastFrame reports previous skip count");

  strip[17] = 0xBEEF;
  tracker.beginFrame();
  check(tracker.stripChanged(0, strip.data(), strip.size()),
        "single-pixel diff triggers dirty");
  check(!tracker.stripChanged(1, neighbor.data(), neighbor.size()),
        "untouched neighbor strip still skips");

  tracker.invalidateAll();
  tracker.beginFrame();
  int forced = 0;
  if (tracker.stripChanged(0, strip.data(), strip.size())) ++forced;
  for (int i = 1; i < DirtyStripTracker::STRIP_COUNT; ++i) {
    if (tracker.stripChanged(i, neighbor.data(), neighbor.size())) ++forced;
  }
  check(forced == DirtyStripTracker::STRIP_COUNT, "invalidateAll forces redraw");

  tracker.beginFrame();
  check(!tracker.stripChanged(0, strip.data(), strip.size()),
        "after forced frame, unchanged strip skips again");

  tracker.setEnabled(false);
  check(!tracker.enabled(), "disable tracker");
  tracker.beginFrame();
  check(tracker.stripChanged(0, strip.data(), strip.size()),
        "disabled tracker never skips");
  tracker.setEnabled(true);
  tracker.beginFrame();
  check(!tracker.stripChanged(0, strip.data(), strip.size()),
        "re-enabled tracker skips unchanged strip");

  check(tracker.stripChanged(-1, strip.data(), strip.size()), "negative index is dirty");
  check(tracker.stripChanged(99, strip.data(), strip.size()), "OOB index is dirty");
  check(tracker.stripChanged(0, nullptr, strip.size()), "null pixels is dirty");
  check(tracker.stripChanged(0, strip.data(), 0), "zero count is dirty");
}

void renderBubblesFull(EmotionBubbles &bubbles, const ActorRenderState *actors, int n,
                       std::vector<uint16_t> &fb) {
  fill(fb.data(), static_cast<int>(fb.size()), kCanary);
  std::vector<uint16_t> strip(static_cast<size_t>(kStripPixels), kCanary);
  for (int s = 0; s < DirtyStripTracker::STRIP_COUNT; ++s) {
    fill(strip.data(), kStripPixels, kCanary);
    const int16_t y = static_cast<int16_t>(s * kStripH);
    bubbles.renderToStrip(strip.data(), y, kStripH, SCREEN_W, actors, n);
    std::memcpy(fb.data() + s * kStripPixels, strip.data(),
                static_cast<size_t>(kStripPixels) * sizeof(uint16_t));
  }
}

void testEmotionBubbles() {
  std::printf("CASE emotion_bubbles\n");

  check(EMOTE_COUNT == 8, "NONE + 7 emotes");
  EmotionBubbles bubbles;
  ActorRenderState actors[CHAR_COUNT] = {
      makeActor(CHAR_BIG, 80.0f, 218.0f),
      makeActor(CHAR_CHU, 160.0f, 218.0f),
      makeActor(CHAR_CHIBI, 240.0f, 218.0f),
  };
  std::vector<uint16_t> fb(static_cast<size_t>(SCREEN_W * SCREEN_H), kCanary);
  std::vector<uint16_t> blank(fb.size(), kCanary);

  const EmotionKind kinds[] = {EMOTE_EXCLAMATION, EMOTE_QUESTION, EMOTE_HEART, EMOTE_NOTE,
                               EMOTE_DIZZY,      EMOTE_SLEEP,    EMOTE_HAPPY_SPARK};
  const char *names[] = {"EXCLAMATION", "QUESTION", "HEART", "NOTE",
                         "DIZZY",       "SLEEP",    "HAPPY_SPARK"};

  for (int k = 0; k < 7; ++k) {
    bubbles.clear();
    bubbles.trigger(CHAR_BIG, kinds[k], 1.2f);
    for (int i = 0; i < 8; ++i) bubbles.update(0.05f);
    renderBubblesFull(bubbles, actors, CHAR_COUNT, fb);
    const int painted = countDiff(fb.data(), blank.data(), SCREEN_W * SCREEN_H);
    char detail[96];
    std::snprintf(detail, sizeof(detail), "%s painted=%d", names[k], painted);
    checkMsg(painted > 20, "emote draws pixels", detail);

    bool inBounds = true;
    for (int y = 0; y < SCREEN_H; ++y) {
      for (int x = 0; x < SCREEN_W; ++x) {
        if (fb[static_cast<size_t>(y * SCREEN_W + x)] != kCanary) {
          if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) inBounds = false;
        }
      }
    }
    check(inBounds, "emote pixels stay on screen");
  }

  bubbles.clear();
  bubbles.trigger(CHAR_CHU, EMOTE_HEART, 1.0f);
  for (int i = 0; i < 8; ++i) bubbles.update(0.05f);

  std::vector<uint16_t> strip(static_cast<size_t>(kStripPixels), kCanary);
  fill(strip.data(), kStripPixels, kCanary);
  bubbles.renderToStrip(strip.data(), 0, kStripH, SCREEN_W, actors, CHAR_COUNT);
  const int topPaint = countDiff(strip.data(), std::vector<uint16_t>(strip.size(), kCanary).data(),
                                 kStripPixels);
  check(topPaint == 0, "bubble clipped out of a distant top strip");

  // Chu feet at y=218, headHeight=82 -> bubble center near y=122, strip 112..127.
  fill(strip.data(), kStripPixels, kCanary);
  bubbles.renderToStrip(strip.data(), 112, kStripH, SCREEN_W, actors, CHAR_COUNT);
  int midPaint = 0;
  for (int i = 0; i < kStripPixels; ++i) {
    if (strip[static_cast<size_t>(i)] != kCanary) ++midPaint;
  }
  check(midPaint > 0, "bubble draws inside the overlapping strip");

  fill(strip.data(), kStripPixels, kCanary);
  bubbles.renderToStrip(nullptr, 80, kStripH, SCREEN_W, actors, CHAR_COUNT);
  bubbles.renderToStrip(strip.data(), 80, 0, SCREEN_W, actors, CHAR_COUNT);
  bubbles.renderToStrip(strip.data(), 80, kStripH, SCREEN_W, nullptr, CHAR_COUNT);
  check(countDiff(strip.data(), std::vector<uint16_t>(strip.size(), kCanary).data(),
                  kStripPixels) == 0,
        "null/empty render args write nothing");

  bubbles.trigger(CHAR_CHIBI, EMOTE_NONE, 1.0f);
  bubbles.trigger(static_cast<CharId>(9), EMOTE_NOTE, 1.0f);
  bubbles.trigger(CHAR_BIG, static_cast<EmotionKind>(20), 1.0f);

  bubbles.clear();
  bubbles.trigger(CHAR_BIG, EMOTE_SLEEP, 0.40f);
  for (int i = 0; i < 6; ++i) bubbles.update(0.05f);
  renderBubblesFull(bubbles, actors, CHAR_COUNT, fb);
  check(countDiff(fb.data(), blank.data(), SCREEN_W * SCREEN_H) > 0, "sleep bubble visible");
  for (int i = 0; i < 6; ++i) bubbles.update(0.05f);
  renderBubblesFull(bubbles, actors, CHAR_COUNT, fb);
  check(countDiff(fb.data(), blank.data(), SCREEN_W * SCREEN_H) == 0, "emote expires");
}

void testDayCycle() {
  std::printf("CASE day_cycle\n");

  DayCycle day;
  check(day.cycleSeconds() == 90.0f, "default cycle 90 s");
  day.setCycleSeconds(2.0f);
  check(day.cycleSeconds() == 8.0f, "cycle seconds clamp low");
  day.setCycleSeconds(100000.0f);
  check(day.cycleSeconds() == 86400.0f, "cycle seconds clamp high");
  day.setCycleSeconds(90.0f);

  const DayPhase phases[] = {DAY_DAWN,     DAY_MORNING,  DAY_NOON,
                             DAY_GOLDEN_HOUR, DAY_TWILIGHT, DAY_NIGHT};
  const char *phaseNames[] = {"DAWN", "MORNING", "NOON", "GOLDEN_HOUR", "TWILIGHT", "NIGHT"};
  const float starts[] = {0.00f, 0.10f, 0.28f, 0.50f, 0.66f, 0.80f};
  const WeatherMood moods[] = {WEATHER_TWILIGHT, WEATHER_SUNNY, WEATHER_BREEZY,
                               WEATHER_SUNNY,    WEATHER_TWILIGHT, WEATHER_STARRY_NIGHT};

  check(DAY_PHASE_COUNT == 6, "six day phases");
  for (int i = 0; i < 6; ++i) {
    day.setPhase(phases[i]);
    char detail[80];
    std::snprintf(detail, sizeof(detail), "%s phase=%d", phaseNames[i],
                  static_cast<int>(day.phase()));
    checkMsg(day.phase() == phases[i], "setPhase lands in requested phase", detail);
    check(std::strcmp(DayCycle::phaseName(phases[i]), phaseNames[i]) == 0, phaseNames[i]);

    day.setTime01(starts[i] + 0.005f);
    std::snprintf(detail, sizeof(detail), "%s mood=%d expect=%d blend=%.3f", phaseNames[i],
                  static_cast<int>(day.weatherMood()), static_cast<int>(moods[i]),
                  day.phaseBlend());
    checkMsg(day.phase() == phases[i], "phase start stays in phase", detail);
    checkMsg(day.weatherMood() == moods[i], "mood mapping at phase start", detail);
  }
  check(std::strcmp(DayCycle::phaseName(static_cast<DayPhase>(9)), "UNKNOWN") == 0,
        "unknown phase name");
  day.setPhase(static_cast<DayPhase>(9));
  check(day.phase() == DAY_NOON, "invalid setPhase falls back to NOON");

  day.setTime01(0.40f);
  check(day.phase() == DAY_NOON, "t=0.40 is NOON");
  check(day.fireflyIntensity() == 0.0f, "fireflies off at noon");

  day.setTime01(0.62f);
  check(day.fireflyIntensity() == 0.0f, "fireflies still off at curve start");
  day.setTime01(0.71f);
  const float fireTwilight = day.fireflyIntensity();
  check(fireTwilight > 0.0f && fireTwilight < 0.70f, "fireflies ramp through twilight");
  day.setTime01(0.88f);
  const float fireNight = day.fireflyIntensity();
  check(fireNight > fireTwilight && fireNight <= 1.0f, "fireflies peak toward night");
  day.setTime01(0.99f);
  const float fireLate = day.fireflyIntensity();
  check(fireLate < 1.0f && fireLate > 0.60f, "late-night fireflies ease down");
  check(fireNight >= fireLate, "night fireflies brighter than late fade");

  day.setTime01(0.0f);
  const float t0 = day.time01();
  day.setPaused(true);
  check(day.paused(), "pause flag");
  day.update(1.5f);
  check(std::fabs(day.time01() - t0) < 1.0e-6f, "paused cycle does not advance");
  day.setPaused(false);
  day.update(9.0f);
  check(day.time01() > t0, "unpaused cycle advances");

  float r = 0, g = 0, b = 0;
  day.setPhase(DAY_NIGHT);
  day.ambientTintRgb(r, g, b);
  check(r >= 0.70f && r <= 1.25f && g >= 0.70f && g <= 1.25f && b >= 0.70f && b <= 1.25f,
        "ambient tint stays in clamp range");
  check(day.ambientWarmth() < 0.0f, "night warmth is cool");
  day.setPhase(DAY_GOLDEN_HOUR);
  check(day.ambientWarmth() > 0.3f, "golden hour warmth is high");
  check(day.blendMood() == WEATHER_TWILIGHT || day.blendMood() == WEATHER_SUNNY ||
            day.blendMood() == WEATHER_BREEZY || day.blendMood() == WEATHER_STARRY_NIGHT,
        "blendMood returns a valid weather");
}

void testGroundProps() {
  std::printf("CASE ground_props\n");

  GroundProps props;
  check(std::fabs(props.ballX() - 160.0f) < 0.01f, "ball starts centered");
  check(std::fabs(props.sproutGrow() - 0.18f) < 0.001f, "sprouts start as nubs");
  check(!props.acornActive(), "acorn idle at reset");

  const float x0 = props.ballX();
  for (int i = 0; i < 20; ++i) {
    props.update(0.05f, 0.85f, SCENE_FREE_ROAM, nullptr);
  }
  char detail[96];
  std::snprintf(detail, sizeof(detail), "x0=%.2f x1=%.2f", x0, props.ballX());
  checkMsg(props.ballX() > x0 + 4.0f, "positive tilt rolls ball right", detail);

  props.reset();
  const float x1 = props.ballX();
  for (int i = 0; i < 20; ++i) {
    props.update(0.05f, -0.85f, SCENE_FREE_ROAM, nullptr);
  }
  std::snprintf(detail, sizeof(detail), "x0=%.2f x1=%.2f", x1, props.ballX());
  checkMsg(props.ballX() < x1 - 4.0f, "negative tilt rolls ball left", detail);

  props.reset();
  props.kickBall(180.0f, 0.0f);
  bool hitRight = false;
  bool bounced = false;
  float prevX = props.ballX();
  for (int i = 0; i < 80; ++i) {
    props.update(0.05f, 0.0f, SCENE_FREE_ROAM, nullptr);
    const float x = props.ballX();
    check(x >= GroundProps::BALL_RADIUS - 0.01f &&
              x <= static_cast<float>(SCREEN_W) - GroundProps::BALL_RADIUS + 0.01f,
          "ball stays inside walls");
    if (x >= static_cast<float>(SCREEN_W) - GroundProps::BALL_RADIUS - 0.2f) hitRight = true;
    if (hitRight && x < prevX - 0.05f) bounced = true;
    prevX = x;
  }
  check(hitRight, "hard kick reaches the right wall");
  check(bounced, "wall bounce reverses travel");

  auto kickDelta = [](CharId id) {
    GroundProps a;
    GroundProps b;
    ActorRenderState actors[CHAR_COUNT] = {
        makeActor(CHAR_BIG, 40.0f, 218.0f),
        makeActor(CHAR_CHU, 40.0f, 218.0f),
        makeActor(CHAR_CHIBI, 40.0f, 218.0f),
    };
    actors[id].x = a.ballX();
    actors[id].y = 218.0f;
    for (int i = 0; i < 6; ++i) {
      a.update(0.05f, 0.0f, SCENE_FREE_ROAM, nullptr);
      b.update(0.05f, 0.0f, SCENE_FREE_ROAM, actors);
    }
    const float dx = b.ballX() - a.ballX();
    const float dy = b.ballY() - a.ballY();
    return std::sqrt(dx * dx + dy * dy);
  };
  const float chuKick = kickDelta(CHAR_CHU);
  const float chibiKick = kickDelta(CHAR_CHIBI);
  std::snprintf(detail, sizeof(detail), "chu=%.3f chibi=%.3f", chuKick, chibiKick);
  checkMsg(chuKick > 0.4f, "Chu overlap kicks the ball", detail);
  checkMsg(chibiKick > 0.4f, "Chibi overlap kicks the ball", detail);

  props.reset();
  const float grow0 = props.sproutGrow();
  for (int i = 0; i < 40; ++i) {
    props.update(0.05f, 0.0f, SCENE_SEED_DANCE, nullptr);
  }
  std::snprintf(detail, sizeof(detail), "grow0=%.3f grow1=%.3f", grow0, props.sproutGrow());
  checkMsg(props.sproutGrow() > grow0 + 0.30f, "seed sprouts grow in SCENE_SEED_DANCE",
           detail);
  check(props.sproutGrow() <= 1.0f, "sprout growth clamps at 1");

  props.reset();
  props.update(0.05f, 0.0f, SCENE_FREE_ROAM, nullptr);
  check(!props.acornActive(), "free roam does not drop an acorn");
  props.update(0.05f, 0.2f, SCENE_EARTHQUAKE, nullptr);
  check(props.acornActive(), "earthquake drops an acorn");
  for (int i = 0; i < 80; ++i) {
    props.update(0.05f, 0.0f, SCENE_EARTHQUAKE, nullptr);
  }
  check(!props.acornActive(), "earthquake acorn expires");

  std::vector<uint16_t> strip(static_cast<size_t>(kStripPixels), kCanary);
  props.reset();
  props.renderToStrip(strip.data(), 208, kStripH, SCREEN_W);
  int painted = 0;
  for (uint16_t px : strip) {
    if (px != kCanary) ++painted;
  }
  check(painted > 10, "ground props paint the floor strip");
  props.renderToStrip(nullptr, 208, kStripH, SCREEN_W);
}

void testTransitionFx() {
  std::printf("CASE transition_fx\n");

  TransitionFx fx;
  check(fx.windIntensity() == 0.0f && fx.flashIntensity() == 0.0f &&
            fx.zeroGIntensity() == 0.0f,
        "FX idle at construct");

  MotionState motion = restMotion();
  motion.tilt_x_norm = 0.90f;
  for (int i = 0; i < 12; ++i) {
    fx.update(0.05f, motion, SCENE_FREE_ROAM);
  }
  char detail[80];
  std::snprintf(detail, sizeof(detail), "wind=%.3f", fx.windIntensity());
  checkMsg(fx.windIntensity() > 0.20f, "tilt raises wind intensity", detail);

  std::vector<uint16_t> strip(static_cast<size_t>(kStripPixels), kCanary);
  std::vector<uint16_t> blank(strip.size(), kCanary);
  bool sawWind = false;
  for (int s = 0; s < DirtyStripTracker::STRIP_COUNT; ++s) {
    fill(strip.data(), kStripPixels, kCanary);
    fx.renderToStrip(strip.data(), static_cast<int16_t>(s * kStripH), kStripH, SCREEN_W);
    if (countDiff(strip.data(), blank.data(), kStripPixels) > 0) sawWind = true;
  }
  check(sawWind, "wind streaks paint at least one strip");

  fx.pulseFlash(1.0f);
  check(fx.flashIntensity() > 0.95f, "pulseFlash sets intensity");
  fill(strip.data(), kStripPixels, kCanary);
  fx.renderToStrip(strip.data(), 0, kStripH, SCREEN_W);
  check(countDiff(strip.data(), blank.data(), kStripPixels) > 0, "flash paints the strip");

  motion = restMotion();
  const float flash0 = fx.flashIntensity();
  for (int i = 0; i < 16; ++i) {
    fx.update(0.05f, motion, SCENE_FREE_ROAM);
  }
  std::snprintf(detail, sizeof(detail), "flash0=%.3f flash1=%.3f", flash0, fx.flashIntensity());
  checkMsg(fx.flashIntensity() < flash0 * 0.25f, "flash decays", detail);

  TransitionFx zg;
  motion = restMotion();
  for (int i = 0; i < 14; ++i) {
    zg.update(0.05f, motion, SCENE_FREEFALL_ZERO_G);
  }
  std::snprintf(detail, sizeof(detail), "zeroG=%.3f", zg.zeroGIntensity());
  checkMsg(zg.zeroGIntensity() > 0.40f, "zero-G scene raises star intensity", detail);

  fill(strip.data(), kStripPixels, kCanary);
  zg.renderToStrip(strip.data(), 0, kStripH, SCREEN_W);
  int borderHits = 0;
  for (int y = 0; y < kStripH; ++y) {
    for (int x = 0; x < SCREEN_W; ++x) {
      if (strip[static_cast<size_t>(y * SCREEN_W + x)] == kCanary) continue;
      if (y <= 8 || x <= 8 || x >= SCREEN_W - 9) ++borderHits;
    }
  }
  std::snprintf(detail, sizeof(detail), "borderHits=%d", borderHits);
  checkMsg(borderHits > 0, "zero-G star borders paint near the rim", detail);

  fill(strip.data(), kStripPixels, kCanary);
  zg.renderToStrip(strip.data(), 112, kStripH, SCREEN_W);
  int midHits = 0;
  int midBorder = 0;
  for (int y = 0; y < kStripH; ++y) {
    for (int x = 0; x < SCREEN_W; ++x) {
      if (strip[static_cast<size_t>(y * SCREEN_W + x)] == kCanary) continue;
      ++midHits;
      if (x <= 8 || x >= SCREEN_W - 9) ++midBorder;
    }
  }
  check(midHits == 0 || midBorder > 0, "mid-screen zero-G marks stay on side borders");

  TransitionFx tap;
  motion = restMotion();
  motion.gesture = GESTURE_DOUBLE_TAP;
  tap.update(0.016f, motion, SCENE_FREE_ROAM);
  check(tap.flashIntensity() > 0.20f, "double-tap pulses flash");

  fx.renderToStrip(nullptr, 0, kStripH, SCREEN_W);
}

}  // namespace

int main() {
  std::printf("TotoroBuddy dirty strips / bubbles / day cycle / props / transition tests\n");
  testDirtyStripTracker();
  testEmotionBubbles();
  testDayCycle();
  testGroundProps();
  testTransitionFx();
  std::printf("\n==== SUMMARY  pass=%d  fail=%d  total=%d ====\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
