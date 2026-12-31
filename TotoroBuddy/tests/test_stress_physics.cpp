/*
  Wave 6 stress: InteractionDirector + PhysicsWorld, 5000 hostile ticks.
*/
#include "app_types.h"
#include "sim/interaction_director.h"
#include "sim/physics_world.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", name);
  }
}

bool finitef(float v) { return std::isfinite(static_cast<double>(v)) != 0; }

PackedCharDesc gChars[CHAR_COUNT];
PackedAnimDesc gAnims[CHAR_COUNT][ANIM_SLOT_COUNT];

void fillMockTables() {
  gChars[CHAR_BIG] = PackedCharDesc{112, 96, 94, 28, 96, 8, 0};
  gChars[CHAR_CHU] = PackedCharDesc{84, 74, 72, 20, 74, 8, 0};
  gChars[CHAR_CHIBI] = PackedCharDesc{68, 58, 56, 16, 58, 8, 0};
  for (int c = 0; c < CHAR_COUNT; ++c) {
    for (int s = 0; s < ANIM_SLOT_COUNT; ++s) {
      PackedAnimDesc &d = gAnims[c][s];
      d.start_frame = static_cast<uint16_t>(s * 8);
      d.frame_count = 6;
      d.fps_x2 = 16;
      d.loop = 1;
      d.directional = 1;
      d.chain_next = ANIM_IDLE;
      d.reserved = 0;
    }
  }
}

MotionState restMotion() {
  MotionState m{};
  m.grav_z = 1.0f;
  m.total_accel_g = 1.0f;
  m.imu_online = true;
  return m;
}

bool bodyOk(const PhysicsWorld &world, CharId id, char *why, size_t cap) {
  const PhysicsBody &b = world.body(id);
  if (!finitef(b.x) || !finitef(b.y) || !finitef(b.vx) || !finitef(b.vy) ||
      !finitef(b.squashX) || !finitef(b.squashY) || !finitef(b.squashVelX) ||
      !finitef(b.squashVelY) || !finitef(b.halfW) || !finitef(b.bodyH)) {
    std::snprintf(why, cap, "non-finite body field id=%d", static_cast<int>(id));
    return false;
  }
  const float minX = b.halfW;
  const float maxX = static_cast<float>(PhysicsWorld::ScreenW) - b.halfW;
  const float minY = PhysicsWorld::CeilY + b.bodyH;
  const float maxY = PhysicsWorld::GroundY;
  if (b.x < minX - 0.01f || b.x > maxX + 0.01f) {
    std::snprintf(why, cap, "x out of bounds id=%d x=%f", static_cast<int>(id),
                  static_cast<double>(b.x));
    return false;
  }
  if (b.y < minY - 0.01f || b.y > maxY + 0.01f) {
    std::snprintf(why, cap, "y out of bounds id=%d y=%f", static_cast<int>(id),
                  static_cast<double>(b.y));
    return false;
  }
  if (b.squashX < 0.57f || b.squashX > 1.49f || b.squashY < 0.53f ||
      b.squashY > 1.53f) {
    std::snprintf(why, cap, "squash out of range id=%d sx=%f sy=%f",
                  static_cast<int>(id), static_cast<double>(b.squashX),
                  static_cast<double>(b.squashY));
    return false;
  }
  if (std::fabs(b.vx) > 1.0e6f || std::fabs(b.vy) > 1.0e6f) {
    std::snprintf(why, cap, "velocity exploded id=%d", static_cast<int>(id));
    return false;
  }
  return true;
}

bool bondOk(const FriendshipSystem &f, char *why, size_t cap) {
  const float vals[] = {f.excitement(), f.coziness(), f.playfulness(), f.dizzy(),
                        f.bondLevel()};
  for (float v : vals) {
    if (!finitef(v)) {
      std::snprintf(why, cap, "non-finite bond metric");
      return false;
    }
  }
  if (f.excitement() < 0.0f || f.excitement() > 1.0f || f.coziness() < 0.0f ||
      f.coziness() > 1.0f || f.playfulness() < 0.0f || f.playfulness() > 1.0f ||
      f.dizzy() < 0.0f || f.dizzy() > 1.0f) {
    std::snprintf(why, cap, "mood metric outside [0,1]");
    return false;
  }
  if (f.bondLevel() < 0.0f || f.bondLevel() > 100.0f) {
    std::snprintf(why, cap, "bondLevel %f", static_cast<double>(f.bondLevel()));
    return false;
  }
  return true;
}

bool renderOk(const InteractionDirector &dir, CharId id, char *why, size_t cap) {
  const ActorRenderState &r = dir.renderState(id);
  if (!finitef(r.x) || !finitef(r.y) || !finitef(r.vx) || !finitef(r.vy) ||
      !finitef(r.squash_x) || !finitef(r.squash_y) || !finitef(r.visual_off_y)) {
    std::snprintf(why, cap, "non-finite render state id=%d", static_cast<int>(id));
    return false;
  }
  if (r.x < 0.0f || r.x > static_cast<float>(PhysicsWorld::ScreenW) || r.y < 0.0f ||
      r.y > static_cast<float>(PhysicsWorld::ScreenH)) {
    std::snprintf(why, cap, "render pos off-screen id=%d x=%f y=%f",
                  static_cast<int>(id), static_cast<double>(r.x),
                  static_cast<double>(r.y));
    return false;
  }
  return true;
}

bool worldOk(const InteractionDirector &dir, char *why, size_t cap) {
  for (int i = 0; i < CHAR_COUNT; ++i) {
    const CharId id = static_cast<CharId>(i);
    if (!bodyOk(dir.world(), id, why, cap)) return false;
    if (!renderOk(dir, id, why, cap)) return false;
  }
  if (!bondOk(dir.friendship(), why, cap)) return false;
  if (!finitef(dir.world().timeSec())) {
    std::snprintf(why, cap, "world time non-finite");
    return false;
  }
  if (static_cast<uint8_t>(dir.activeScene()) >= SCENE_COUNT) {
    std::snprintf(why, cap, "scene enum out of range");
    return false;
  }
  return true;
}

}  // namespace

int main() {
  fillMockTables();
  InteractionDirector dir;
  dir.init(gChars, gAnims, 0xA11CE5EEDull);

  constexpr int kTicks = 5000;
  int okTicks = 0;
  uint32_t seq = 0;
  char why[128];
  DirectorOutputs out{};

  const MotionGesture kGestures[] = {
      GESTURE_TAP,          GESTURE_DOUBLE_TAP, GESTURE_SHAKE_MILD,
      GESTURE_SHAKE_HARD,   GESTURE_TILT_LEFT,  GESTURE_TILT_RIGHT,
      GESTURE_TILT_FORWARD, GESTURE_TILT_BACK,  GESTURE_FLIP_UPSIDE_DOWN,
      GESTURE_SPIN_CW,      GESTURE_SPIN_CCW,   GESTURE_FREEFALL,
      GESTURE_GENTLE_ROCK,  GESTURE_STILL_SLEEP};

  for (int i = 0; i < kTicks; ++i) {
    MotionState m = restMotion();
    float dt = 1.0f / 60.0f;
    if (i % 17 == 0) dt = 0.0f;
    if (i % 19 == 0) dt = 0.5f;

    const float tilt = ((i / 7) & 1) ? 1.0f : -1.0f;
    m.tilt_x_norm = tilt * ((i % 5 == 0) ? 1.0f : 0.85f);
    m.tilt_y_norm = -tilt * 0.9f;
    m.lin_ax = tilt * 4.0f;
    m.lin_ay = -tilt * 3.5f;
    m.lin_az = ((i / 11) & 1) ? 2.5f : -2.5f;
    m.lin_mag = std::sqrt(m.lin_ax * m.lin_ax + m.lin_ay * m.lin_ay + m.lin_az * m.lin_az);
    m.shake_energy = (i % 9 == 0) ? 1.0f : 0.4f;
    m.jerk_g_per_s = (i % 6 == 0) ? 40.0f : 2.0f;
    m.upside_down = (i % 23 == 0);
    m.total_accel_g = (i % 29 == 0) ? 0.05f : 1.0f;
    m.grav_z = m.upside_down ? -1.0f : 1.0f;

    if (i % 3 == 0) {
      const MotionGesture g = kGestures[i % 14];
      ++seq;
      m.gesture = g;
      m.gesture_intensity = (i % 2) ? 1.0f : 0.35f;
      m.gesture_seq = seq;
      dir.triggerGesture(g, m.gesture_intensity);
    } else {
      m.gesture = GESTURE_NONE;
      m.gesture_seq = seq;
    }

    if (i % 8 == 0) {
      dir.triggerScene(static_cast<TrioScene>(i % SCENE_COUNT));
    }
    if (i % 41 == 0) {
      dir.forceCharAnim(static_cast<CharId>(i % CHAR_COUNT),
                        static_cast<AnimSlot>(i % ANIM_SLOT_COUNT));
    }

    dir.tick(dt, m, out);

    if (!finitef(out.screenShakeMag) || !finitef(out.windFx)) {
      if (gFail < 10) std::printf("FAIL tick %d: non-finite director output\n", i);
      ++gFail;
    }
    for (uint8_t s = 0; s < out.sfxCount && s < 4; ++s) {
      if (!finitef(out.sfxPitch[s])) {
        if (gFail < 10) std::printf("FAIL tick %d: non-finite sfx pitch\n", i);
        ++gFail;
      }
    }

    if (worldOk(dir, why, sizeof(why))) {
      ++okTicks;
    } else if (gFail < 12) {
      std::printf("FAIL tick %d: %s\n", i, why);
      ++gFail;
    } else {
      ++gFail;
    }
  }

  check(okTicks == kTicks, "all 5000 physics/director ticks stayed finite and in-bounds");

  // Direct PhysicsWorld hammer: dt=0, dt=0.5, extreme tilt, impulses.
  {
    PhysicsWorld world;
    world.init(gChars);
    PhysicsEvents ev{};
    bool ok = true;
    for (int i = 0; i < 800; ++i) {
      MotionState m = restMotion();
      m.tilt_x_norm = (i & 1) ? 1.0f : -1.0f;
      m.tilt_y_norm = (i & 2) ? 1.0f : -1.0f;
      m.lin_ax = (i & 1) ? 8.0f : -8.0f;
      m.lin_ay = (i & 2) ? 8.0f : -8.0f;
      m.lin_az = (i & 4) ? 8.0f : -8.0f;
      m.upside_down = (i % 13) == 0;
      m.total_accel_g = (i % 17) == 0 ? 0.01f : 1.2f;
      const float dt = (i % 5 == 0) ? 0.0f : ((i % 7 == 0) ? 0.5f : 0.016f);
      if (i % 11 == 0) {
        world.applyImpulse(static_cast<CharId>(i % CHAR_COUNT),
                           (i & 1) ? 400.0f : -400.0f, -500.0f);
      }
      world.step(dt, m, ev);
      for (int c = 0; c < CHAR_COUNT; ++c) {
        if (!bodyOk(world, static_cast<CharId>(c), why, sizeof(why))) ok = false;
      }
    }
    check(ok, "standalone PhysicsWorld stayed finite and in-bounds for 800 ticks");
  }

  // Out-of-range scene / gesture ids must be ignored without corrupting state.
  dir.triggerScene(static_cast<TrioScene>(255));
  dir.triggerGesture(static_cast<MotionGesture>(255), 1.0f);
  dir.forceCharAnim(static_cast<CharId>(255), static_cast<AnimSlot>(255));
  MotionState idle = restMotion();
  dir.tick(0.016f, idle, out);
  check(worldOk(dir, why, sizeof(why)), "out-of-range triggers did not corrupt world");

  // Extra: NaN / Inf motion and intensity must not poison physics or bond.
  {
    bool leaked = false;
    MotionState poison = restMotion();
    poison.tilt_x_norm = std::nanf("");
    poison.tilt_y_norm = HUGE_VALF;
    poison.lin_ax = std::nanf("");
    poison.lin_ay = -HUGE_VALF;
    poison.lin_az = std::nanf("");
    poison.total_accel_g = std::nanf("");
    poison.shake_energy = HUGE_VALF;
    poison.gesture = GESTURE_SHAKE_HARD;
    poison.gesture_intensity = std::nanf("");
    poison.gesture_seq = seq + 1;
    dir.triggerGesture(GESTURE_TAP, std::nanf(""));
    for (int i = 0; i < 30; ++i) {
      poison.gesture_seq = seq + 1 + static_cast<uint32_t>(i);
      dir.tick((i % 2) ? 0.0f : 0.5f, poison, out);
      if (!worldOk(dir, why, sizeof(why))) leaked = true;
      if (!finitef(out.screenShakeMag) || !finitef(out.windFx)) leaked = true;
    }
    check(!leaked, "NaN/Inf motion and intensity do not leak into physics/bond");
  }

  std::printf("test_stress_physics: ticks=%d pass=%d fail=%d\n", kTicks, gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
