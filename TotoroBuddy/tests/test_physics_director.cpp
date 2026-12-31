/*
  Host C++17 tests for PhysicsWorld + InteractionDirector.
  Compile:
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I TotoroBuddy \
        TotoroBuddy/tests/test_physics_director.cpp -o TotoroBuddy/tests/test_physics_director.exe
*/
#include "app_types.h"
#include "sim/character_actor.h"
#include "sim/interaction_director.h"
#include "sim/physics_world.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

int gFails = 0;
int gPasses = 0;
int gCases = 0;

void pass(const char *name) {
  ++gPasses;
  std::printf("  PASS  %s\n", name);
}

void fail(const char *name, const char *detail) {
  ++gFails;
  std::printf("  FAIL  %s  --  %s\n", name, detail);
}

void beginCase(const char *name) {
  ++gCases;
  std::printf("\n[%d] %s\n", gCases, name);
}

#define CHECK(cond, name, detail) \
  do {                            \
    if (cond) {                   \
      pass(name);                 \
    } else {                      \
      fail(name, detail);         \
    }                             \
  } while (0)

constexpr float kDt = 1.0f / 20.0f;
constexpr int kScreenW = totoro::PhysicsWorld::ScreenW;
constexpr float kGroundY = totoro::PhysicsWorld::GroundY;
constexpr float kCeilY = totoro::PhysicsWorld::CeilY;

totoro::PackedCharDesc gChars[totoro::CHAR_COUNT];
totoro::PackedAnimDesc gAnims[totoro::CHAR_COUNT][totoro::ANIM_SLOT_COUNT];

void fillMockTables() {
  gChars[totoro::CHAR_BIG] = totoro::PackedCharDesc{112, 96, 94, 28, 96, 8, 0};
  gChars[totoro::CHAR_CHU] = totoro::PackedCharDesc{84, 74, 72, 20, 74, 8, 0};
  gChars[totoro::CHAR_CHIBI] = totoro::PackedCharDesc{68, 58, 56, 16, 58, 8, 0};

  for (int c = 0; c < totoro::CHAR_COUNT; ++c) {
    for (int s = 0; s < totoro::ANIM_SLOT_COUNT; ++s) {
      totoro::PackedAnimDesc &d = gAnims[c][s];
      d.start_frame = static_cast<uint16_t>(s * 8);
      d.frame_count = 6;
      d.fps_x2 = 16;  // 8 fps
      d.loop = 1;
      d.directional = 1;
      d.chain_next = totoro::ANIM_IDLE;
      d.reserved = 0;
      if (s == totoro::ANIM_JUMP_PRIMARY || s == totoro::ANIM_LAND ||
          s == totoro::ANIM_REACT || s == totoro::ANIM_FALL) {
        d.loop = 0;
        d.frame_count = 4;
        d.chain_next = totoro::ANIM_IDLE;
      }
    }
  }
}

totoro::MotionState restMotion() {
  totoro::MotionState m{};
  m.grav_y = 1.0f;
  m.total_accel_g = 1.0f;
  m.imu_online = true;
  m.gesture = totoro::GESTURE_NONE;
  m.gesture_intensity = 0.0f;
  m.gesture_seq = 0;
  return m;
}

bool finite3(float a, float b, float c) {
  return std::isfinite(a) && std::isfinite(b) && std::isfinite(c);
}

bool bodyFinite(const totoro::PhysicsBody &b) {
  return finite3(b.x, b.y, b.vx) && finite3(b.vy, b.squashX, b.squashY) &&
         std::isfinite(b.mass) && std::isfinite(b.halfW) && std::isfinite(b.bodyH);
}

bool inPlayfield(const totoro::PhysicsBody &b) {
  const float minX = b.halfW;
  const float maxX = static_cast<float>(kScreenW) - b.halfW;
  const float minY = kCeilY;
  const float maxY = kGroundY;
  return b.x >= minX - 0.01f && b.x <= maxX + 0.01f && b.y >= minY - 0.01f &&
         b.y <= maxY + 0.01f;
}

bool trioFiniteAndBounded(const totoro::PhysicsWorld &world) {
  for (int i = 0; i < totoro::CHAR_COUNT; ++i) {
    const totoro::PhysicsBody &b = world.body(static_cast<totoro::CharId>(i));
    if (!bodyFinite(b) || !inPlayfield(b)) return false;
  }
  return true;
}

bool hasSfx(const totoro::DirectorOutputs &out, totoro::SfxId id) {
  for (uint8_t i = 0; i < out.sfxCount; ++i) {
    if (out.sfxQueue[i] == id) return true;
  }
  return false;
}

void initDirector(totoro::InteractionDirector &dir) {
  dir.init(gChars, gAnims, 0x544F544F524F3031ULL);
}

void tickDirector(totoro::InteractionDirector &dir, totoro::MotionState &motion,
                  totoro::DirectorOutputs &out) {
  dir.tick(kDt, motion, out);
}

void fireGesture(totoro::InteractionDirector &dir, totoro::MotionState &motion,
                 totoro::DirectorOutputs &out, totoro::MotionGesture g,
                 float intensity, uint32_t seq) {
  motion.gesture = g;
  motion.gesture_intensity = intensity;
  motion.gesture_seq = seq;
  tickDirector(dir, motion, out);
  motion.gesture = totoro::GESTURE_NONE;
  motion.gesture_intensity = 0.0f;
}

void parkAwayFromBig(totoro::PhysicsWorld &world) {
  world.body(totoro::CHAR_BIG).x = 40.0f;
  world.body(totoro::CHAR_BIG).vx = 0.0f;
  world.body(totoro::CHAR_CHU).x = 200.0f;
  world.body(totoro::CHAR_CHU).vx = 0.0f;
  world.body(totoro::CHAR_CHIBI).x = 260.0f;
  world.body(totoro::CHAR_CHIBI).vx = 0.0f;
}

// ---------------------------------------------------------------------------
// 1. Screen boundary clamping
// ---------------------------------------------------------------------------
void testScreenClamp() {
  beginCase("Screen boundary clamping under sustained tilt");

  totoro::PhysicsWorld world;
  world.init(gChars);
  totoro::MotionState motion = restMotion();
  totoro::PhysicsEvents ev{};

  motion.tilt_x_norm = 1.0f;
  bool allInsideRight = true;
  bool allFiniteRight = true;
  for (int t = 0; t < 400; ++t) {
    world.step(kDt, motion, ev);
    if (!trioFiniteAndBounded(world)) {
      allFiniteRight = false;
      allInsideRight = false;
      break;
    }
  }
  CHECK(allFiniteRight, "right tilt: finite x/y/v for all 3",
        "NaN/Inf or out-of-range sample during right tilt");
  CHECK(allInsideRight, "right tilt: trio stays in [halfW .. W-halfW] x [CeilY .. GroundY]",
        "a character left the playfield under right tilt");

  motion.tilt_x_norm = -1.0f;
  bool allInsideLeft = true;
  bool allFiniteLeft = true;
  for (int t = 0; t < 400; ++t) {
    world.step(kDt, motion, ev);
    if (!trioFiniteAndBounded(world)) {
      allFiniteLeft = false;
      allInsideLeft = false;
      break;
    }
  }
  CHECK(allFiniteLeft, "left tilt: finite x/y/v for all 3",
        "NaN/Inf or out-of-range sample during left tilt");
  CHECK(allInsideLeft, "left tilt: trio stays in [halfW .. W-halfW] x [CeilY .. GroundY]",
        "a character left the playfield under left tilt");

  // Director path: same clamp through InteractionDirector::tick.
  totoro::InteractionDirector dir;
  initDirector(dir);
  motion = restMotion();
  motion.tilt_x_norm = 1.0f;
  totoro::DirectorOutputs out{};
  bool dirOk = true;
  for (int t = 0; t < 240; ++t) {
    tickDirector(dir, motion, out);
    if (!trioFiniteAndBounded(dir.world())) {
      dirOk = false;
      break;
    }
    for (int i = 0; i < totoro::CHAR_COUNT; ++i) {
      const totoro::ActorRenderState &rs =
          dir.renderState(static_cast<totoro::CharId>(i));
      if (!finite3(rs.x, rs.y, rs.vx) || !std::isfinite(rs.vy)) {
        dirOk = false;
        break;
      }
    }
    if (!dirOk) break;
  }
  CHECK(dirOk, "director tick: sustained right tilt keeps render+physics in bounds",
        "director allowed NaN/Inf or escaped the playfield");
}

// ---------------------------------------------------------------------------
// 2. Mass differentiation
// ---------------------------------------------------------------------------
void testMassDifferentiation() {
  beginCase("Mass differentiation under equal right tilt");

  totoro::PhysicsWorld world;
  world.init(gChars);
  // Separate the trio so collisions cannot scramble the velocity sample.
  world.body(totoro::CHAR_BIG).x = 70.0f;
  world.body(totoro::CHAR_CHU).x = 160.0f;
  world.body(totoro::CHAR_CHIBI).x = 250.0f;
  for (int i = 0; i < totoro::CHAR_COUNT; ++i) {
    totoro::PhysicsBody &b = world.body(static_cast<totoro::CharId>(i));
    b.vx = 0.0f;
    b.vy = 0.0f;
    b.y = kGroundY;
    b.grounded = true;
    b.walkDrive = false;
  }

  CHECK(std::fabs(world.body(totoro::CHAR_CHIBI).mass - 0.7f) < 1e-5f,
        "Chibi mass is 0.7", "unexpected Chibi mass");
  CHECK(std::fabs(world.body(totoro::CHAR_CHU).mass - 1.2f) < 1e-5f, "Chu mass is 1.2",
        "unexpected Chu mass");
  CHECK(std::fabs(world.body(totoro::CHAR_BIG).mass - 3.0f) < 1e-5f, "Big mass is 3.0",
        "unexpected Big mass");

  totoro::MotionState motion = restMotion();
  motion.tilt_x_norm = 1.0f;
  totoro::PhysicsEvents ev{};
  for (int t = 0; t < 4; ++t) {
    world.step(kDt, motion, ev);
  }

  const float vxBig = world.body(totoro::CHAR_BIG).vx;
  const float vxChu = world.body(totoro::CHAR_CHU).vx;
  const float vxChibi = world.body(totoro::CHAR_CHIBI).vx;

  CHECK(std::isfinite(vxBig) && std::isfinite(vxChu) && std::isfinite(vxChibi),
        "tilt velocities are finite", "non-finite vx after equal tilt");
  CHECK(vxChibi > vxChu, "Chibi vx > Chu vx under equal right tilt",
        "Chibi did not out-accelerate Chu");
  CHECK(vxChu > vxBig, "Chu vx > Big vx under equal right tilt",
        "Chu did not out-accelerate Big");
  CHECK(vxChibi > 0.0f && vxChu > 0.0f && vxBig > 0.0f,
        "all three accelerate rightward", "a character failed to gain +vx");
}

// ---------------------------------------------------------------------------
// 3. Belly bounce
// ---------------------------------------------------------------------------
bool steerUntilBelly(totoro::InteractionDirector &dir, totoro::CharId small,
                     float tiltX, totoro::DirectorOutputs &out) {
  totoro::MotionState motion = restMotion();
  motion.tilt_x_norm = tiltX;
  bool sawEventScene = false;
  bool sawSfx = false;
  bool sawUp = false;
  for (int t = 0; t < 240; ++t) {
    tickDirector(dir, motion, out);
    if (dir.activeScene() == totoro::SCENE_BELLY_BOUNCE) sawEventScene = true;
    if (hasSfx(out, totoro::SFX_BELLY_BOUNCE)) sawSfx = true;
    if (dir.world().body(small).vy < 0.0f) sawUp = true;
    if (sawEventScene && sawSfx && sawUp) return true;
  }
  return sawEventScene && sawSfx && sawUp;
}

void testBellyBounce() {
  beginCase("Belly bounce: steer Chu / Chibi into Big");

  // Physics-level event: overlap Chu into Big.
  {
    totoro::PhysicsWorld world;
    world.init(gChars);
    world.body(totoro::CHAR_BIG).x = 168.0f;
    world.body(totoro::CHAR_CHU).x = 150.0f;
    world.body(totoro::CHAR_CHIBI).x = 280.0f;
    world.body(totoro::CHAR_CHU).vx = 80.0f;
    totoro::MotionState motion = restMotion();
    totoro::PhysicsEvents ev{};
    bool bounced = false;
    bool up = false;
    for (int t = 0; t < 40; ++t) {
      world.step(kDt, motion, ev);
      if (ev.bellyBounceEvent) {
        bounced = true;
        if (world.body(ev.bellyBounceSmall).vy < 0.0f) up = true;
        break;
      }
    }
    CHECK(bounced, "physics bellyBounceEvent when Chu overlaps Big",
          "bellyBounceEvent never fired");
    CHECK(up, "Chu upward rebound vy < 0 after belly bounce",
          "small character vy was not negative");
  }

  // Director: right tilt from spawn steers Chu (left of Big) into Big.
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::DirectorOutputs out{};
    const bool ok = steerUntilBelly(dir, totoro::CHAR_CHU, 1.0f, out);
    CHECK(ok, "steer Chu into Big -> SCENE_BELLY_BOUNCE + SFX_BELLY_BOUNCE + vy<0",
          "Chu-into-Big belly bounce did not complete");
    CHECK(dir.activeScene() == totoro::SCENE_BELLY_BOUNCE ||
              dir.actor(totoro::CHAR_BIG).currentState() == totoro::ANIM_SPECIAL_A,
          "Big reacts on belly bounce", "Big did not enter bounce reaction");
  }

  // Director: left tilt from spawn steers Chibi (right of Big) into Big.
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::DirectorOutputs out{};
    const bool ok = steerUntilBelly(dir, totoro::CHAR_CHIBI, -1.0f, out);
    CHECK(ok, "steer Chibi into Big -> SCENE_BELLY_BOUNCE + SFX_BELLY_BOUNCE + vy<0",
          "Chibi-into-Big belly bounce did not complete");
  }
}

// ---------------------------------------------------------------------------
// 4. Buddy bump
// ---------------------------------------------------------------------------
void testBuddyBump() {
  beginCase("Buddy bump: Chu collides with Chibi away from Big");

  {
    totoro::PhysicsWorld world;
    world.init(gChars);
    parkAwayFromBig(world);
    world.body(totoro::CHAR_CHU).x = 210.0f;
    world.body(totoro::CHAR_CHIBI).x = 236.0f;
    world.body(totoro::CHAR_CHU).vx = 90.0f;
    world.body(totoro::CHAR_CHIBI).vx = -90.0f;
    totoro::MotionState motion = restMotion();
    totoro::PhysicsEvents ev{};
    bool bumped = false;
    for (int t = 0; t < 40; ++t) {
      world.step(kDt, motion, ev);
      if (ev.buddyBumpEvent) {
        bumped = true;
        break;
      }
    }
    CHECK(bumped, "physics buddyBumpEvent when Chu meets Chibi away from Big",
          "buddyBumpEvent never fired");
    CHECK(!ev.bellyBounceEvent, "buddy bump is distinct from belly bounce",
          "belly bounce fired during isolated buddy bump");
  }

  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    parkAwayFromBig(dir.world());
    dir.world().body(totoro::CHAR_CHU).x = 208.0f;
    dir.world().body(totoro::CHAR_CHIBI).x = 238.0f;
    dir.world().applyImpulse(totoro::CHAR_CHU, 120.0f, 0.0f);
    dir.world().applyImpulse(totoro::CHAR_CHIBI, -120.0f, 0.0f);

    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    bool interacted = false;
    bool chirp = false;
    bool chuPlay = false;
    bool chibiSpecial = false;
    for (int t = 0; t < 40; ++t) {
      tickDirector(dir, motion, out);
      if (hasSfx(out, totoro::SFX_CHU_CHIRP)) chirp = true;
      if (dir.actor(totoro::CHAR_CHU).currentState() == totoro::ANIM_PLAY_A) {
        chuPlay = true;
      }
      if (dir.actor(totoro::CHAR_CHIBI).currentState() == totoro::ANIM_SPECIAL_A) {
        chibiSpecial = true;
      }
      if (chirp && chuPlay && chibiSpecial) {
        interacted = true;
        break;
      }
    }
    CHECK(interacted, "director buddy bump: Chu/Chibi interaction anims + chirp",
          "buddy bump did not produce character interaction");
    CHECK(dir.activeScene() != totoro::SCENE_BELLY_BOUNCE,
          "isolated buddy bump does not enter BELLY_BOUNCE",
          "scene incorrectly became BELLY_BOUNCE");
    CHECK(trioFiniteAndBounded(dir.world()), "buddy bump keeps trio finite/in-bounds",
          "post-bump state left the playfield or went non-finite");
  }
}

// ---------------------------------------------------------------------------
// 5. Gesture wiring
// ---------------------------------------------------------------------------
void testGestures() {
  beginCase("MPU-6050 gestures through InteractionDirector::tick");

  // SHAKE_HARD
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_SHAKE_HARD, 1.0f, 1);
    const bool airborne = !dir.world().body(totoro::CHAR_BIG).grounded &&
                          !dir.world().body(totoro::CHAR_CHU).grounded &&
                          !dir.world().body(totoro::CHAR_CHIBI).grounded;
    CHECK(dir.activeScene() == totoro::SCENE_EARTHQUAKE, "SHAKE_HARD -> SCENE_EARTHQUAKE",
          "scene was not EARTHQUAKE");
    CHECK(airborne, "SHAKE_HARD: all 3 airborne", "a character stayed grounded");
    CHECK(hasSfx(out, totoro::SFX_SHAKE_EARTHQUAKE), "SHAKE_HARD -> SFX_SHAKE_EARTHQUAKE",
          "earthquake SFX missing");
    CHECK(out.screenShakeMag > 0.0f, "SHAKE_HARD: screenShakeMag > 0",
          "screen shake magnitude was 0");
    CHECK(out.leafBurst && out.acornBurst, "SHAKE_HARD: leaves + acorns",
          "leafBurst/acornBurst not both set");
  }

  // SHAKE_MILD
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_SHAKE_MILD, 0.7f, 1);
    CHECK(hasSfx(out, totoro::SFX_SHAKE_MILD), "SHAKE_MILD -> SFX_SHAKE_MILD",
          "mild shake SFX missing");
    CHECK(dir.actor(totoro::CHAR_BIG).currentState() == totoro::ANIM_REACT,
          "SHAKE_MILD: Big ANIM_REACT", "Big did not react");
    CHECK(dir.actor(totoro::CHAR_CHU).currentState() == totoro::ANIM_JUMP_PRIMARY,
          "SHAKE_MILD: Chu ANIM_JUMP_PRIMARY", "Chu did not jump");
    CHECK(dir.actor(totoro::CHAR_CHIBI).currentState() == totoro::ANIM_JUMP_LEAF_DELAY,
          "SHAKE_MILD: Chibi ANIM_JUMP_LEAF_DELAY", "Chibi did not react");
  }

  // TAP
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_TAP, 0.8f, 1);
    CHECK(hasSfx(out, totoro::SFX_TAP_BOING), "TAP -> SFX_TAP_BOING", "tap SFX missing");
    CHECK(dir.actor(totoro::CHAR_BIG).currentState() == totoro::ANIM_JUMP_PRIMARY,
          "TAP: Big jump", "Big did not jump");
    CHECK(dir.actor(totoro::CHAR_CHU).currentState() == totoro::ANIM_PLAY_B,
          "TAP: Chu toss (ANIM_PLAY_B)", "Chu did not toss");
    CHECK(dir.actor(totoro::CHAR_CHIBI).currentState() == totoro::ANIM_JUMP_PRIMARY,
          "TAP: Chibi jump", "Chibi did not jump");
  }

  // DOUBLE_TAP
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_DOUBLE_TAP, 0.9f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_PEEKABOO_CHAIN,
          "DOUBLE_TAP -> SCENE_PEEKABOO_CHAIN", "scene was not PEEKABOO_CHAIN");
    CHECK(hasSfx(out, totoro::SFX_DOUBLE_TAP_POP), "DOUBLE_TAP -> SFX_DOUBLE_TAP_POP",
          "double-tap SFX missing");
    CHECK(dir.actor(totoro::CHAR_CHIBI).currentState() == totoro::ANIM_SPIN_DIZZY,
          "DOUBLE_TAP: Chibi ANIM_SPIN_DIZZY", "Chibi was not dizzy");
  }

  // TILT_LEFT / TILT_RIGHT distinct whooshes
  {
    totoro::InteractionDirector dirL;
    initDirector(dirL);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs outL{};
    fireGesture(dirL, motion, outL, totoro::GESTURE_TILT_LEFT, 0.8f, 1);
    CHECK(hasSfx(outL, totoro::SFX_TILT_WHOOSH_L), "TILT_LEFT -> SFX_TILT_WHOOSH_L",
          "left whoosh missing");
    CHECK(!hasSfx(outL, totoro::SFX_TILT_WHOOSH_R), "TILT_LEFT does not emit right whoosh",
          "right whoosh leaked into left tilt");

    totoro::InteractionDirector dirR;
    initDirector(dirR);
    motion = restMotion();
    totoro::DirectorOutputs outR{};
    fireGesture(dirR, motion, outR, totoro::GESTURE_TILT_RIGHT, 0.8f, 1);
    CHECK(hasSfx(outR, totoro::SFX_TILT_WHOOSH_R), "TILT_RIGHT -> SFX_TILT_WHOOSH_R",
          "right whoosh missing");
    CHECK(!hasSfx(outR, totoro::SFX_TILT_WHOOSH_L), "TILT_RIGHT does not emit left whoosh",
          "left whoosh leaked into right tilt");
    CHECK(totoro::SFX_TILT_WHOOSH_L != totoro::SFX_TILT_WHOOSH_R,
          "left/right whoosh SFX ids are distinct", "whoosh ids collided");
  }

  // TILT_FORWARD
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_TILT_FORWARD, 0.8f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_UMBRELLA_RAIN,
          "TILT_FORWARD -> SCENE_UMBRELLA_RAIN", "scene was not UMBRELLA_RAIN");
    CHECK(out.weather == totoro::WEATHER_RAINY, "TILT_FORWARD -> WEATHER_RAINY",
          "weather was not rainy");
    CHECK(out.rainActive, "TILT_FORWARD -> rainActive", "rainActive was false");
    CHECK(hasSfx(out, totoro::SFX_RAIN_DROP), "TILT_FORWARD -> SFX_RAIN_DROP",
          "rain SFX missing");
  }

  // FLIP_UPSIDE_DOWN
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    motion.upside_down = true;
    motion.grav_y = -1.0f;
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_FLIP_UPSIDE_DOWN, 1.0f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_UPSIDE_DOWN_FLOAT,
          "FLIP -> SCENE_UPSIDE_DOWN_FLOAT", "scene was not UPSIDE_DOWN_FLOAT");
    CHECK(hasSfx(out, totoro::SFX_FLIP_FLOAT), "FLIP -> SFX_FLIP_FLOAT",
          "flip SFX missing");

    bool floatedUp = false;
    for (int t = 0; t < 20; ++t) {
      tickDirector(dir, motion, out);
      const bool anyUp = dir.world().body(totoro::CHAR_BIG).vy < 0.0f ||
                         dir.world().body(totoro::CHAR_CHU).vy < 0.0f ||
                         dir.world().body(totoro::CHAR_CHIBI).vy < 0.0f ||
                         dir.world().body(totoro::CHAR_BIG).y < kGroundY - 1.0f;
      if (anyUp) {
        floatedUp = true;
        break;
      }
    }
    CHECK(floatedUp, "FLIP: upward float (vy < 0 or y leaves ground)",
          "trio did not float upward while upside down");
  }

  // SPIN_CW -> VORTEX -> SEED_DANCE
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_SPIN_CW, 1.0f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_SPIN_VORTEX, "SPIN_CW -> SCENE_SPIN_VORTEX",
          "scene was not SPIN_VORTEX");
    CHECK(hasSfx(out, totoro::SFX_SPIN_TWIRL), "SPIN_CW -> SFX_SPIN_TWIRL",
          "spin twirl SFX missing");

    bool sawDance = false;
    for (int t = 0; t < 60; ++t) {  // 3.0 s > 2.0 s chain delay
      tickDirector(dir, motion, out);
      if (dir.activeScene() == totoro::SCENE_SEED_DANCE) {
        sawDance = true;
        break;
      }
    }
    CHECK(sawDance, "SPIN_CW vortex chains into SCENE_SEED_DANCE",
          "seed dance never started after spin");
  }

  // FREEFALL
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    motion.total_accel_g = 0.12f;
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_FREEFALL, 1.0f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_FREEFALL_ZERO_G,
          "FREEFALL -> SCENE_FREEFALL_ZERO_G", "scene was not ZERO_G");
    CHECK(hasSfx(out, totoro::SFX_FREEFALL_WHEE), "FREEFALL -> SFX_FREEFALL_WHEE",
          "freefall SFX missing");
  }

  // GENTLE_ROCK
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_GENTLE_ROCK, 0.5f, 1);
    CHECK(hasSfx(out, totoro::SFX_COZY_PURR), "GENTLE_ROCK -> SFX_COZY_PURR",
          "cozy purr SFX missing");
  }

  // STILL_SLEEP
  {
    totoro::InteractionDirector dir;
    initDirector(dir);
    totoro::MotionState motion = restMotion();
    motion.still_ms = 8000;
    totoro::DirectorOutputs out{};
    fireGesture(dir, motion, out, totoro::GESTURE_STILL_SLEEP, 1.0f, 1);
    CHECK(dir.activeScene() == totoro::SCENE_COZY_NAP, "STILL_SLEEP -> SCENE_COZY_NAP",
          "scene was not COZY_NAP");

    bool zzz = false;
    bool allSleep = false;
    for (int t = 0; t < 200; ++t) {  // up to 10 s to gather
      tickDirector(dir, motion, out);
      const bool sleepNow =
          dir.actor(totoro::CHAR_BIG).currentState() == totoro::ANIM_SLEEP &&
          dir.actor(totoro::CHAR_CHU).currentState() == totoro::ANIM_SLEEP &&
          dir.actor(totoro::CHAR_CHIBI).currentState() == totoro::ANIM_SLEEP;
      if (out.zzzActive) zzz = true;
      if (sleepNow) allSleep = true;
      if (zzz && allSleep) break;
    }
    CHECK(allSleep, "STILL_SLEEP: all 3 enter ANIM_SLEEP",
          "trio did not all reach ANIM_SLEEP");
    CHECK(zzz, "STILL_SLEEP: zzzActive == true", "zzzActive never became true");
  }
}

// ---------------------------------------------------------------------------
// 6. Autonomous 120 s stress
// ---------------------------------------------------------------------------
void testAutonomousStress() {
  beginCase("Autonomous LinkClick choreography: 120 s / 2400 ticks at 20 FPS");

  totoro::InteractionDirector dir;
  initDirector(dir);
  totoro::MotionState motion = restMotion();
  motion.still_ms = 0;
  totoro::DirectorOutputs out{};

  bool finiteOk = true;
  bool boundsOk = true;
  bool animOk = true;
  bool framesAdvanced = false;
  uint8_t prevFrame[totoro::CHAR_COUNT] = {0, 0, 0};
  totoro::AnimSlot prevAnim[totoro::CHAR_COUNT] = {totoro::ANIM_IDLE, totoro::ANIM_IDLE,
                                                   totoro::ANIM_IDLE};
  bool seen[totoro::SCENE_COUNT];
  std::memset(seen, 0, sizeof(seen));
  int sceneChanges = 0;
  totoro::TrioScene lastScene = dir.activeScene();
  seen[lastScene] = true;

  constexpr int kTicks = 2400;
  for (int t = 0; t < kTicks; ++t) {
    tickDirector(dir, motion, out);

    if (!trioFiniteAndBounded(dir.world())) {
      finiteOk = false;
      boundsOk = false;
      break;
    }

    const totoro::TrioScene scene = dir.activeScene();
    if (static_cast<uint8_t>(scene) < totoro::SCENE_COUNT) {
      if (scene != lastScene) {
        ++sceneChanges;
        lastScene = scene;
      }
      seen[scene] = true;
    } else {
      animOk = false;
    }

    for (int i = 0; i < totoro::CHAR_COUNT; ++i) {
      const totoro::CharId id = static_cast<totoro::CharId>(i);
      const totoro::ActorRenderState &rs = dir.renderState(id);
      if (!finite3(rs.x, rs.y, rs.vx) || !std::isfinite(rs.vy) ||
          !std::isfinite(rs.squash_x) || !std::isfinite(rs.squash_y)) {
        finiteOk = false;
      }
      if (static_cast<uint8_t>(rs.anim) >= totoro::ANIM_SLOT_COUNT) animOk = false;
      if (rs.frame_index >= 16) animOk = false;

      if (rs.anim == prevAnim[i]) {
        const int delta = static_cast<int>(rs.frame_index) - static_cast<int>(prevFrame[i]);
        // Looping clips wrap  last -> 0; otherwise frames advance by at most a few
        // steps per 50 ms tick at 8 fps (usually 0 or 1).
        if (delta != 0) framesAdvanced = true;
        if (delta < -1 && rs.frame_index != 0) animOk = false;
        if (delta > 3) animOk = false;
      } else {
        framesAdvanced = true;
      }
      prevFrame[i] = rs.frame_index;
      prevAnim[i] = rs.anim;
    }
  }

  int uniqueScenes = 0;
  std::printf("    scenes seen:");
  for (int s = 0; s < totoro::SCENE_COUNT; ++s) {
    if (seen[s]) {
      ++uniqueScenes;
      std::printf(" %s", totoro::sceneName(static_cast<totoro::TrioScene>(s)));
    }
  }
  std::printf("\n");

  const bool sawParade = seen[totoro::SCENE_PARADE];
  const bool sawDance = seen[totoro::SCENE_SEED_DANCE];
  const bool sawRain = seen[totoro::SCENE_UMBRELLA_RAIN];
  const bool sawBall = seen[totoro::SCENE_BALL_PASS];
  const int autoHits =
      (sawParade ? 1 : 0) + (sawDance ? 1 : 0) + (sawRain ? 1 : 0) + (sawBall ? 1 : 0);

  CHECK(finiteOk, "120s: all coordinates/velocities stay finite",
        "NaN/Inf appeared during autonomous run");
  CHECK(boundsOk, "120s: trio stays inside screen playfield",
        "a character left the playfield during autonomous run");
  CHECK(animOk, "120s: animations stay in valid slots and advance smoothly",
        "animation slot/frame jumped illegally");
  CHECK(framesAdvanced, "120s: animation frames actually advance",
        "no frame or anim change observed");
  CHECK(sceneChanges >= 3, "120s: multiple scene changes occur",
        "too few scene transitions");
  CHECK(uniqueScenes >= 3, "120s: multiple distinct scenes cycle",
        "fewer than 3 unique scenes observed");
  CHECK(autoHits >= 2, "120s: multiple autonomous choreography scenes cycle",
        "fewer than 2 autonomous parade/dance/rain/ball scenes observed");

  std::printf("    autonomous stats: uniqueScenes=%d sceneChanges=%d autoHits=%d "
              "parade=%d dance=%d rain=%d ball=%d\n",
              uniqueScenes, sceneChanges, autoHits, sawParade ? 1 : 0, sawDance ? 1 : 0,
              sawRain ? 1 : 0, sawBall ? 1 : 0);
}

}  // namespace

int main() {
  fillMockTables();
  std::printf("TotoroBuddy physics + interaction director host tests\n");

  testScreenClamp();
  testMassDifferentiation();
  testBellyBounce();
  testBuddyBump();
  testGestures();
  testAutonomousStress();

  std::printf("\n========================================\n");
  std::printf("Cases: %d   Checks passed: %d   Checks failed: %d\n", gCases, gPasses,
              gFails);
  std::printf("========================================\n");
  return gFails == 0 ? 0 : 1;
}
