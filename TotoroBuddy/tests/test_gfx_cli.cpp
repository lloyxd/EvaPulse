/*
  Host C++17 tests for SceneBackground, ParticleSystem, HudOverlay,
  StripCompositor, and SerialConsole::dispatchLine.
*/
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "app_types.h"
#include "board_pins.h"
#include "cli/serial_console.h"
#include "gfx/hud_overlay.h"
#include "gfx/particles.h"
#include "gfx/rle_sprite.h"
#include "gfx/scene_bg.h"
#include "gfx/strip_compositor.h"
#include "prng.h"

using namespace totoro;

static int gPass = 0;
static int gFail = 0;

#define CHECK(cond, name)                                                      \
  do {                                                                         \
    if (cond) {                                                                \
      ++gPass;                                                                 \
    } else {                                                                   \
      ++gFail;                                                                 \
      std::printf("FAIL: %s  (%s:%d)\n", name, __FILE__, __LINE__);             \
    }                                                                          \
  } while (0)

static constexpr uint16_t kCanary = 0xA55A;
static constexpr int kStripH = 16;
static constexpr int kStripCount = (SCREEN_H + kStripH - 1) / kStripH;

static uint32_t hashBuf(const uint16_t *p, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; ++i) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}

static int countDiff(const uint16_t *a, const uint16_t *b, int n) {
  int d = 0;
  for (int i = 0; i < n; ++i) {
    if (a[i] != b[i]) ++d;
  }
  return d;
}

static int countColor(const uint16_t *p, int n, uint16_t c) {
  int k = 0;
  for (int i = 0; i < n; ++i) {
    if (p[i] == c) ++k;
  }
  return k;
}

static void fillU16(uint16_t *p, int n, uint16_t v) {
  for (int i = 0; i < n; ++i) p[i] = v;
}

static void renderSceneFrame(const SceneBackground &bg, uint16_t *frame) {
  for (int s = 0; s < kStripCount; ++s) {
    const int16_t y = (int16_t)(s * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
    bg.renderStrip(frame + (int)y * SCREEN_W, y, h, SCREEN_W);
  }
}

static void renderParticleStrips(const ParticleSystem &ps, uint16_t *frame) {
  fillU16(frame, SCREEN_W * SCREEN_H, 0);
  for (int s = 0; s < kStripCount; ++s) {
    const int16_t y = (int16_t)(s * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
    ps.renderToStrip(frame + (int)y * SCREEN_W, y, h, SCREEN_W);
  }
}

static void renderHudFrame(const HudOverlay &hud, uint16_t *frame, uint16_t fill) {
  fillU16(frame, SCREEN_W * SCREEN_H, fill);
  for (int s = 0; s < kStripCount; ++s) {
    const int16_t y = (int16_t)(s * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
    hud.renderToStrip(frame + (int)y * SCREEN_W, y, h, SCREEN_W);
  }
}

static float centroidX(const uint16_t *frame, uint16_t color) {
  double sx = 0.0;
  int n = 0;
  for (int y = 0; y < SCREEN_H; ++y) {
    for (int x = 0; x < SCREEN_W; ++x) {
      if (frame[y * SCREEN_W + x] == color) {
        sx += (double)x;
        ++n;
      }
    }
  }
  return n > 0 ? (float)(sx / (double)n) : -1.0f;
}

static void settleMood(SceneBackground &bg) {
  for (int i = 0; i < 40; ++i) bg.update(0.05f);
}

// ---------------------------------------------------------------------------
// SceneBackground
// ---------------------------------------------------------------------------

static void testSceneBackground() {
  CHECK(WEATHER_COUNT == 5, "SceneBackground: 5 weather moods");
  CHECK(kStripCount == 15, "SceneBackground: 15 strips cover 320x240");

  const WeatherMood moods[5] = {WEATHER_SUNNY, WEATHER_BREEZY, WEATHER_RAINY,
                                WEATHER_TWILIGHT, WEATHER_STARRY_NIGHT};
  const char *moodNames[5] = {"SUNNY", "BREEZY", "RAINY", "TWILIGHT",
                              "STARRY_NIGHT"};

  std::vector<uint16_t> frames[5];
  uint32_t hashes[5] = {};

  for (int m = 0; m < 5; ++m) {
    SceneBackground bg;
    bg.setMood(moods[m]);
    settleMood(bg);
    bg.setTime(1.25f);
    frames[m].assign((size_t)SCREEN_W * SCREEN_H, 0);
    renderSceneFrame(bg, frames[m].data());

    hashes[m] = hashBuf(frames[m].data(), SCREEN_W * SCREEN_H);
    CHECK(hashes[m] != 0, moodNames[m]);
    CHECK(bg.mood() == moods[m], "SceneBackground: mood() matches target");

    const uint16_t sky = frames[m][8 * SCREEN_W + 4];
    const uint16_t grass = frames[m][230 * SCREEN_W + 40];
    CHECK(sky != grass, "SceneBackground: sky vs grass distinct");

    int skyGrassDiff = 0;
    for (int x = 0; x < SCREEN_W; x += 8) {
      if (frames[m][10 * SCREEN_W + x] != frames[m][232 * SCREEN_W + x]) {
        ++skyGrassDiff;
      }
    }
    CHECK(skyGrassDiff > 20, "SceneBackground: sky/grass differ across width");
  }

  for (int a = 0; a < 5; ++a) {
    for (int b = a + 1; b < 5; ++b) {
      CHECK(hashes[a] != hashes[b], "SceneBackground: moods produce unique frames");
    }
  }

  // Smooth mood blending: SUNNY -> RAINY sky at y=0, x=0 is unobstructed skyTop.
  {
    SceneBackground bg;
    settleMood(bg);
    std::vector<uint16_t> sunny((size_t)SCREEN_W * SCREEN_H, 0);
    renderSceneFrame(bg, sunny.data());
    const uint16_t skySunny = sunny[0];

    bg.setMood(WEATHER_RAINY);
    CHECK(bg.mood() == WEATHER_RAINY, "SceneBackground: setMood updates target");

    std::vector<uint16_t> start((size_t)SCREEN_W * SCREEN_H, 0);
    renderSceneFrame(bg, start.data());
    CHECK(start[0] == skySunny, "SceneBackground: blend starts at previous sky");

    bg.update(0.40f);
    std::vector<uint16_t> mid((size_t)SCREEN_W * SCREEN_H, 0);
    renderSceneFrame(bg, mid.data());

    settleMood(bg);
    std::vector<uint16_t> rainy((size_t)SCREEN_W * SCREEN_H, 0);
    renderSceneFrame(bg, rainy.data());
    const uint16_t skyRainy = rainy[0];

    CHECK(skySunny != skyRainy, "SceneBackground: sunny/rainy skyTop differ");
    CHECK(mid[0] != skySunny, "SceneBackground: mid-blend left sunny sky");
    CHECK(mid[0] != skyRainy, "SceneBackground: mid-blend not yet rainy sky");
    CHECK(rainy[0] == skyRainy, "SceneBackground: blend completes to target");
  }

  // Tilt parallax: clouds/hills shift; canary guards catch OOB writes.
  {
    SceneBackground left;
    SceneBackground right;
    settleMood(left);
    settleMood(right);
    left.setTime(0.5f);
    right.setTime(0.5f);
    left.setTiltX(-1.0f);
    right.setTiltX(1.0f);
    CHECK(left.tiltX() == -1.0f, "SceneBackground: tilt clamp low");
    CHECK(right.tiltX() == 1.0f, "SceneBackground: tilt clamp high");

    left.setTiltX(-4.0f);
    right.setTiltX(4.0f);
    CHECK(left.tiltX() == -1.0f, "SceneBackground: tiltX clamped to -1");
    CHECK(right.tiltX() == 1.0f, "SceneBackground: tiltX clamped to +1");

    const int stripPixels = SCREEN_W * kStripH;
    std::vector<uint16_t> bufL((size_t)stripPixels + 16, kCanary);
    std::vector<uint16_t> bufR((size_t)stripPixels + 16, kCanary);

    bool canaryOk = true;
    bool cloudShift = false;
    bool hillShift = false;
    for (int s = 0; s < kStripCount; ++s) {
      const int16_t y = (int16_t)(s * kStripH);
      int16_t h = kStripH;
      if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
      fillU16(bufL.data(), stripPixels + 16, kCanary);
      fillU16(bufR.data(), stripPixels + 16, kCanary);
      left.renderStrip(bufL.data() + 8, y, h, SCREEN_W);
      right.renderStrip(bufR.data() + 8, y, h, SCREEN_W);
      for (int i = 0; i < 8; ++i) {
        if (bufL[(size_t)i] != kCanary || bufR[(size_t)i] != kCanary) canaryOk = false;
        if (bufL[(size_t)(8 + SCREEN_W * h + i)] != kCanary ||
            bufR[(size_t)(8 + SCREEN_W * h + i)] != kCanary) {
          canaryOk = false;
        }
      }
      const int n = SCREEN_W * h;
      if (y <= 34 && y + h > 22) {
        if (countDiff(bufL.data() + 8, bufR.data() + 8, n) > 0) cloudShift = true;
      }
      if (y <= 160 && y + h > 140) {
        if (countDiff(bufL.data() + 8, bufR.data() + 8, n) > 0) hillShift = true;
      }
    }
    CHECK(canaryOk, "SceneBackground: tilt render stays in strip bounds");
    CHECK(cloudShift, "SceneBackground: tilt parallax shifts clouds");
    CHECK(hillShift, "SceneBackground: tilt parallax shifts hills");
  }

  {
    SceneBackground bg;
    bg.setMood((WeatherMood)99);
    CHECK(bg.mood() == WEATHER_SUNNY, "SceneBackground: invalid mood clamps to SUNNY");
    bg.renderStrip(nullptr, 0, 16, SCREEN_W);
    uint16_t dummy[4] = {1, 2, 3, 4};
    bg.renderStrip(dummy, 0, 0, SCREEN_W);
    bg.renderStrip(dummy, 0, 16, 0);
    CHECK(dummy[0] == 1, "SceneBackground: null/empty strip is a no-op");
  }
}

// ---------------------------------------------------------------------------
// ParticleSystem
// ---------------------------------------------------------------------------

static void testParticleSystem() {
  CHECK(ParticleSystem::MAX_PARTICLES == 40, "ParticleSystem: pool size 40");
  CHECK(PARTICLE_TYPE_COUNT == 7, "ParticleSystem: 7 particle types");

  const ParticleType types[7] = {PARTICLE_LEAF,    PARTICLE_RAIN, PARTICLE_ACORN,
                                 PARTICLE_SPARKLE, PARTICLE_ZZZ, PARTICLE_PUFF,
                                 PARTICLE_NOTE};
  const char *typeNames[7] = {"LEAF", "RAIN", "ACORN", "SPARKLE",
                              "ZZZ",  "PUFF", "NOTE"};

  std::vector<uint16_t> frame((size_t)SCREEN_W * SCREEN_H, 0);

  for (int t = 0; t < 7; ++t) {
    ParticleSystem ps;
    Rng rng(0xC0FFEEULL + (uint64_t)t);
    ps.spawnBurst(types[t], 160.0f, 80.0f, 3, rng);
    ps.update(0.001f, 0.0f, 1.0f);
    CHECK(ps.liveCount() == 3, typeNames[t]);
    renderParticleStrips(ps, frame.data());
    int painted = 0;
    for (int i = 0; i < SCREEN_W * SCREEN_H; ++i) {
      if (frame[(size_t)i] != 0) ++painted;
    }
    CHECK(painted > 0, "ParticleSystem: type paints pixels");
  }

  {
    ParticleSystem ps;
    Rng rng(0x1234ULL);
    ps.spawnBurst(PARTICLE_LEAF, 100.0f, 90.0f, 100, rng);
    ps.update(0.001f, 0.0f, 1.0f);
    CHECK(ps.liveCount() <= 40, "ParticleSystem: burst clamp <= 40");
    CHECK(ps.liveCount() == 40, "ParticleSystem: burst fills pool to 40");

    ps.clear();
    ps.spawnRain(80, rng);
    ps.update(0.001f, 0.0f, 1.0f);
    CHECK(ps.liveCount() <= 40, "ParticleSystem: rain clamp <= 40");
    CHECK(ps.liveCount() == 40, "ParticleSystem: rain fills pool to 40");
  }

  {
    ParticleSystem left;
    ParticleSystem right;
    Rng rngL(0xBEEFULL);
    Rng rngR(0xBEEFULL);
    left.spawnBurst(PARTICLE_RAIN, 160.0f, 40.0f, 6, rngL);
    right.spawnBurst(PARTICLE_RAIN, 160.0f, 40.0f, 6, rngR);
    for (int i = 0; i < 8; ++i) {
      left.update(0.04f, -1.0f, 1.0f);
      right.update(0.04f, 1.0f, 1.0f);
    }
    std::vector<uint16_t> fL((size_t)SCREEN_W * SCREEN_H, 0);
    std::vector<uint16_t> fR((size_t)SCREEN_W * SCREEN_H, 0);
    renderParticleStrips(left, fL.data());
    renderParticleStrips(right, fR.data());
    const uint16_t rainC = rgb565BE(150, 186, 220);
    const float cxL = centroidX(fL.data(), rainC);
    const float cxR = centroidX(fR.data(), rainC);
    CHECK(cxL >= 0.0f && cxR >= 0.0f, "ParticleSystem: rain visible under tilt");
    CHECK(cxR > cxL + 1.0f, "ParticleSystem: gravity tilt shifts rain +X");
  }

  {
    ParticleSystem ps;
    Rng rng(0xACE1ULL);
    for (int t = 0; t < 7; ++t) {
      ps.spawnBurst(types[t], 40.0f + 30.0f * (float)t, 70.0f, 4, rng);
    }
    ps.spawnRain(8, rng);
    ps.update(0.001f, 0.2f, 1.0f);
    CHECK(ps.liveCount() > 0, "ParticleSystem: mixed spawn is live");
    CHECK(ps.liveCount() <= 40, "ParticleSystem: mixed spawn respects pool");

    const int stripPixels = SCREEN_W * kStripH;
    std::vector<uint16_t> strip((size_t)stripPixels + 16, kCanary);
    bool canaryOk = true;
    int paintedStrips = 0;
    for (int s = 0; s < kStripCount; ++s) {
      const int16_t y = (int16_t)(s * kStripH);
      int16_t h = kStripH;
      if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
      fillU16(strip.data(), stripPixels + 16, kCanary);
      fillU16(strip.data() + 8, SCREEN_W * h, 0);
      ps.renderToStrip(strip.data() + 8, y, h, SCREEN_W);
      for (int i = 0; i < 8; ++i) {
        if (strip[(size_t)i] != kCanary) canaryOk = false;
        if (strip[(size_t)(8 + SCREEN_W * h + i)] != kCanary) canaryOk = false;
      }
      int painted = 0;
      for (int i = 0; i < SCREEN_W * h; ++i) {
        if (strip[(size_t)(8 + i)] != 0) ++painted;
      }
      if (painted > 0) ++paintedStrips;
    }
    CHECK(canaryOk, "ParticleSystem: all 15 strips stay in bounds");
    CHECK(paintedStrips > 0, "ParticleSystem: particles land on strips");

    for (int i = 0; i < 120; ++i) {
      ps.update(0.05f, 0.0f, 1.0f);
    }
    CHECK(ps.liveCount() == 0, "ParticleSystem: liveCount == 0 after expiry");
  }

  {
    ParticleSystem ps;
    ps.renderToStrip(nullptr, 0, 16, SCREEN_W);
    uint16_t dummy[4] = {9, 9, 9, 9};
    ps.renderToStrip(dummy, 0, 0, SCREEN_W);
    CHECK(dummy[0] == 9, "ParticleSystem: empty strip is a no-op");
    Rng rng(1);
    ps.spawnBurst(PARTICLE_LEAF, 10.0f, 10.0f, 0, rng);
    ps.update(0.001f, 0.0f, 1.0f);
    CHECK(ps.liveCount() == 0, "ParticleSystem: spawn count 0 is a no-op");
  }
}

// ---------------------------------------------------------------------------
// HudOverlay
// ---------------------------------------------------------------------------

static void testHudOverlay() {
  HudOverlay hud;
  CHECK(hud.enabled(), "HudOverlay: enabled by default");

  std::vector<uint16_t> frame((size_t)SCREEN_W * SCREEN_H, 0);
  const uint16_t fill = 0x1111;

  hud.setEnabled(false);
  CHECK(!hud.enabled(), "HudOverlay: hud 0 disables");
  renderHudFrame(hud, frame.data(), fill);
  CHECK(countDiff(frame.data(), std::vector<uint16_t>((size_t)SCREEN_W * SCREEN_H, fill).data(),
                  SCREEN_W * SCREEN_H) == 0,
        "HudOverlay: disabled draws zero pixels");

  hud.setEnabled(true);
  hud.setBadge("IDLE");
  hud.setTilt(0.0f, 1.0f);
  hud.setFps(24.0f);
  renderHudFrame(hud, frame.data(), fill);
  int drawn = 0;
  for (int i = 0; i < SCREEN_W * SCREEN_H; ++i) {
    if (frame[(size_t)i] != fill) ++drawn;
  }
  CHECK(drawn > 0, "HudOverlay: hud 1 draws badge/tilt/FPS");

  const uint16_t badgeFill = rgb565BE(28, 36, 32);
  const uint16_t tiltRing = rgb565BE(220, 228, 220);
  const uint16_t fpsInk = rgb565BE(230, 236, 220);
  CHECK(countColor(frame.data(), SCREEN_W * 20, badgeFill) > 0,
        "HudOverlay: badge pill present");
  CHECK(countColor(frame.data() + 4 * SCREEN_W, SCREEN_W * 16, tiltRing) > 0,
        "HudOverlay: tilt bubble present");
  CHECK(countColor(frame.data() + 18 * SCREEN_W, SCREEN_W * 8, fpsInk) > 0,
        "HudOverlay: FPS text present");

  hud.toggle();
  CHECK(!hud.enabled(), "HudOverlay: toggle off");
  hud.toggle();
  CHECK(hud.enabled(), "HudOverlay: toggle on");

  // Volume bar auto-hides after holdSec.
  {
    const int16_t vx = (int16_t)(SCREEN_W - 54);
    const int16_t vy = 28;
    hud.showVolume(80, 0.40f);
    renderHudFrame(hud, frame.data(), fill);
    const uint16_t volPx = frame[(int)vy * SCREEN_W + vx + 2];
    CHECK(volPx != fill, "HudOverlay: volume bar visible while held");

    hud.update(0.20f);
    renderHudFrame(hud, frame.data(), fill);
    CHECK(frame[(int)vy * SCREEN_W + vx + 2] != fill,
          "HudOverlay: volume bar still held mid-timeout");

    hud.update(0.25f);
    renderHudFrame(hud, frame.data(), fill);
    CHECK(frame[(int)vy * SCREEN_W + vx + 2] == fill,
          "HudOverlay: volume bar auto-hides after holdSec");
  }

  // Badge highlight decays from gold toward idle fill.
  {
    hud.triggerBadge("SHAKE!", 0.90f);
    renderHudFrame(hud, frame.data(), fill);
    const uint16_t hot = frame[5 * SCREEN_W + 6];
    const uint16_t gold = rgb565BE(255, 196, 64);
    CHECK(hot == gold, "HudOverlay: triggerBadge starts fully highlighted");

    hud.update(0.20f);
    renderHudFrame(hud, frame.data(), fill);
    const uint16_t mid = frame[5 * SCREEN_W + 6];
    CHECK(mid != gold, "HudOverlay: highlight decays after update");
    CHECK(mid != badgeFill, "HudOverlay: highlight still in progress");

    hud.update(0.50f);
    renderHudFrame(hud, frame.data(), fill);
    const uint16_t cool = frame[5 * SCREEN_W + 6];
    CHECK(cool == badgeFill, "HudOverlay: highlight decays cleanly to idle fill");
  }

  CHECK(std::strcmp(HudOverlay::badgeForScene(SCENE_SEED_DANCE), "DANCE") == 0,
        "HudOverlay: scene badge DANCE");
  CHECK(std::strcmp(HudOverlay::badgeForGesture(GESTURE_SHAKE_HARD), "SHAKE!") == 0,
        "HudOverlay: gesture badge SHAKE!");
}

// ---------------------------------------------------------------------------
// StripCompositor — synthetic 8x8 solid sprites, one unique color per actor
// ---------------------------------------------------------------------------

struct SynthPack {
  uint8_t blob[160];
  PackedFrameDesc frames[CHAR_COUNT];
  PackedAnimDesc anims[CHAR_COUNT * ANIM_SLOT_COUNT];
  uint16_t palette[CHAR_COUNT * 2];
  SpriteCatalog catalog;
};

static void buildSolidFrameBlob(uint8_t *blob, int frameBytes, uint8_t colorIdx) {
  // 8-row table (16 bytes) followed by 8 rows of: solid-8 + colorIdx + EOL.
  for (int r = 0; r < 8; ++r) {
    const uint16_t off = (uint16_t)(16 + r * 3);
    blob[r * 2] = (uint8_t)(off & 0xFF);
    blob[r * 2 + 1] = (uint8_t)(off >> 8);
    blob[16 + r * 3] = 0x87;  // solid run of 8
    blob[16 + r * 3 + 1] = colorIdx;
    blob[16 + r * 3 + 2] = 0x00;
  }
  (void)frameBytes;
}

static void initSynthPack(SynthPack &pack) {
  std::memset(&pack, 0, sizeof(pack));
  const int frameStride = 40;
  for (int c = 0; c < CHAR_COUNT; ++c) {
    buildSolidFrameBlob(pack.blob + c * frameStride, frameStride, 1);
    pack.frames[c].data_offset = (uint32_t)(c * frameStride);
    pack.frames[c].row_table_off = 0;
    pack.frames[c].bbox_x = 0;
    pack.frames[c].bbox_y = 0;
    pack.frames[c].bbox_w = 8;
    pack.frames[c].bbox_h = 8;
    pack.palette[c * 2] = 0;
    pack.catalog.chars[c].frame_w = 8;
    pack.catalog.chars[c].frame_h = 8;
    pack.catalog.chars[c].foot_y = 7;
    pack.catalog.chars[c].body_half_w = 6;
    pack.catalog.chars[c].body_h = 8;
    pack.catalog.chars[c].palette_len = 2;
    pack.catalog.chars[c].palette_off = (uint16_t)(c * 2);
  }
  pack.palette[1] = rgb565BE(220, 40, 40);    // BIG red
  pack.palette[3] = rgb565BE(40, 200, 60);    // CHU green
  pack.palette[5] = rgb565BE(40, 80, 230);    // CHIBI blue

  for (int c = 0; c < CHAR_COUNT; ++c) {
    for (int s = 0; s < ANIM_SLOT_COUNT; ++s) {
      PackedAnimDesc &ad = pack.anims[c * ANIM_SLOT_COUNT + s];
      ad.start_frame = (uint16_t)c;
      ad.frame_count = 1;
      ad.fps_x2 = 8;
      ad.loop = 1;
      ad.directional = 0;
      ad.chain_next = 0;
      ad.reserved = 0;
    }
  }

  pack.catalog.rleBlob = pack.blob;
  pack.catalog.frames = pack.frames;
  pack.catalog.frameCount = CHAR_COUNT;
  pack.catalog.anims = pack.anims;
  pack.catalog.paletteTable = pack.palette;
}

static ActorRenderState makeActor(CharId id, float x, float y, uint8_t z) {
  ActorRenderState a{};
  a.id = id;
  a.anim = ANIM_IDLE;
  a.frame_index = 0;
  a.x = x;
  a.y = y;
  a.vx = 0;
  a.vy = 0;
  a.squash_x = 1.0f;
  a.squash_y = 1.0f;
  a.visual_off_y = 0.0f;
  a.facing_left = false;
  a.grounded = true;
  a.alpha_mode = 0;
  a.z_order = z;
  return a;
}

static void testStripCompositor() {
  CHECK(StripCompositor::STRIP_COUNT == 15, "StripCompositor: 15 strips");
  CHECK(StripCompositor::STRIP_H == 16, "StripCompositor: 16px strips");

  SynthPack pack;
  initSynthPack(pack);

  SceneBackground bg;
  settleMood(bg);
  ParticleSystem particles;
  Rng rng(0x51A7EULL);
  particles.spawnBurst(PARTICLE_SPARKLE, 160.0f, 60.0f, 4, rng);
  particles.update(0.001f, 0.0f, 1.0f);

  HudOverlay hud;
  hud.setEnabled(true);
  hud.setBadge("IDLE");
  hud.setFps(30.0f);

  ActorRenderState actors[3] = {
      makeActor(CHAR_BIG, 160.0f, 180.0f, 0),
      makeActor(CHAR_CHU, 160.0f, 180.0f, 1),
      makeActor(CHAR_CHIBI, 160.0f, 180.0f, 2),
  };

  StripCompositor comp;
  std::vector<uint16_t> frame((size_t)SCREEN_W * SCREEN_H, 0);
  comp.renderFullFrame(frame.data(), bg, particles, hud, actors, 3, &pack.catalog);

  int nonzero = 0;
  for (int i = 0; i < SCREEN_W * SCREEN_H; ++i) {
    if (frame[(size_t)i] != 0) ++nonzero;
  }
  CHECK(nonzero > SCREEN_W * SCREEN_H / 2, "StripCompositor: full 320x240 frame rendered");

  const uint16_t red = rgb565BE(220, 40, 40);
  const uint16_t green = rgb565BE(40, 200, 60);
  const uint16_t blue = rgb565BE(40, 80, 230);
  const int nRed = countColor(frame.data(), SCREEN_W * SCREEN_H, red);
  const int nGreen = countColor(frame.data(), SCREEN_W * SCREEN_H, green);
  const int nBlue = countColor(frame.data(), SCREEN_W * SCREEN_H, blue);
  CHECK(nBlue > 0, "StripCompositor: front actor (z=2) is visible");
  CHECK(nBlue >= nGreen, "StripCompositor: depth sort draws higher z last");
  CHECK(nRed + nGreen + nBlue > 0, "StripCompositor: actor sprites blit");

  // Overlap sample: foot at (160,180), 8x8 sprite origin at (156,173).
  const int sampleX = 160;
  const int sampleY = 176;
  CHECK(frame[sampleY * SCREEN_W + sampleX] == blue,
        "StripCompositor: overlapping pixel belongs to front actor");

  CHECK(countColor(frame.data(), SCREEN_W * 20, rgb565BE(28, 36, 32)) > 0,
        "StripCompositor: HUD badge composited");

  // Shake decay back to (0, 0).
  comp.addShake(1.0f);
  comp.updateShake(0.016f);
  CHECK(comp.shakeOffX() != 0.0f || comp.shakeOffY() != 0.0f,
        "StripCompositor: shake produces a non-zero offset");
  float prevMag = std::fabs(comp.shakeOffX()) + std::fabs(comp.shakeOffY());
  bool decayed = false;
  for (int i = 0; i < 80; ++i) {
    comp.updateShake(0.03f);
    const float mag = std::fabs(comp.shakeOffX()) + std::fabs(comp.shakeOffY());
    if (mag < prevMag + 0.5f) decayed = true;
    prevMag = mag;
  }
  CHECK(decayed, "StripCompositor: updateShake reduces offset over time");
  CHECK(comp.shakeOffX() == 0.0f && comp.shakeOffY() == 0.0f,
        "StripCompositor: updateShake decays to (0, 0)");

  comp.setShake(3.0f, -2.0f);
  CHECK(comp.shakeOffX() == 3.0f && comp.shakeOffY() == -2.0f,
        "StripCompositor: setShake stores offset");
  for (int i = 0; i < 90; ++i) comp.updateShake(0.03f);
  CHECK(comp.shakeOffX() == 0.0f && comp.shakeOffY() == 0.0f,
        "StripCompositor: setShake also decays to rest");

  comp.renderFullFrame(nullptr, bg, particles, hud, actors, 3, &pack.catalog);
  CHECK(true, "StripCompositor: null frame is a no-op");
}

// ---------------------------------------------------------------------------
// SerialConsole::dispatchLine
// ---------------------------------------------------------------------------

struct CliProbe {
  int help = 0, info = 0, imu = 0, imuStream = 0, cal = 0, axis = 0;
  int sfx = 0, sfxSweep = 0, vol = 0, mute = 0, gesture = 0, scene = 0;
  int charAnim = 0, weather = 0, spi = 0, rot = 0, inv = 0, hud = 0, test = 0;
  bool imuStreamEnable = false;
  int8_t axisSx = 0, axisSy = 0, axisSz = 0;
  bool axisSwap = false;
  SfxId sfxId = SFX_NONE;
  int volPct = -1;
  bool muteOn = false;
  MotionGesture gestureId = GESTURE_NONE;
  float gestureIntensity = 0.0f;
  TrioScene sceneId = SCENE_FREE_ROAM;
  CharId charId = CHAR_BIG;
  AnimSlot anim = ANIM_IDLE;
  WeatherMood weatherId = WEATHER_SUNNY;
  float spiMhz = 0.0f;
  uint8_t rotVal = 99;
  bool invOn = false;
  bool hudOn = true;

  int total() const {
    return help + info + imu + imuStream + cal + axis + sfx + sfxSweep + vol +
           mute + gesture + scene + charAnim + weather + spi + rot + inv + hud +
           test;
  }

  void reset() { *this = CliProbe{}; }
};

static CliProbe gCli;

static void cbHelp(void *) { ++gCli.help; }
static void cbInfo(void *) { ++gCli.info; }
static void cbImu(void *) { ++gCli.imu; }
static void cbImuStream(void *, bool en) {
  ++gCli.imuStream;
  gCli.imuStreamEnable = en;
}
static void cbCal(void *) { ++gCli.cal; }
static void cbAxis(void *, int8_t sx, int8_t sy, int8_t sz, bool swap) {
  ++gCli.axis;
  gCli.axisSx = sx;
  gCli.axisSy = sy;
  gCli.axisSz = sz;
  gCli.axisSwap = swap;
}
static void cbSfx(void *, SfxId id) {
  ++gCli.sfx;
  gCli.sfxId = id;
}
static void cbSfxSweep(void *) { ++gCli.sfxSweep; }
static void cbVol(void *, int pct) {
  ++gCli.vol;
  gCli.volPct = pct;
}
static void cbMute(void *, bool m) {
  ++gCli.mute;
  gCli.muteOn = m;
}
static void cbGesture(void *, MotionGesture g, float intensity) {
  ++gCli.gesture;
  gCli.gestureId = g;
  gCli.gestureIntensity = intensity;
}
static void cbScene(void *, TrioScene s) {
  ++gCli.scene;
  gCli.sceneId = s;
}
static void cbChar(void *, CharId id, AnimSlot anim) {
  ++gCli.charAnim;
  gCli.charId = id;
  gCli.anim = anim;
}
static void cbWeather(void *, WeatherMood w) {
  ++gCli.weather;
  gCli.weatherId = w;
}
static void cbSpi(void *, float mhz) {
  ++gCli.spi;
  gCli.spiMhz = mhz;
}
static void cbRot(void *, uint8_t r) {
  ++gCli.rot;
  gCli.rotVal = r;
}
static void cbInv(void *, bool inv) {
  ++gCli.inv;
  gCli.invOn = inv;
}
static void cbHud(void *, bool en) {
  ++gCli.hud;
  gCli.hudOn = en;
}
static void cbTest(void *) { ++gCli.test; }

static ConsoleCallbacks makeCallbacks() {
  ConsoleCallbacks cb{};
  cb.ctx = &gCli;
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
  return cb;
}

static void expectOk(const ConsoleCallbacks &cb, const char *line, const char *name) {
  const int before = gCli.total();
  const bool ok = dispatchLine(line, cb);
  CHECK(ok, name);
  CHECK(gCli.total() == before + 1, "CLI: valid command fires exactly one callback");
}

static void expectReject(const ConsoleCallbacks &cb, const char *line, const char *name) {
  const int before = gCli.total();
  const bool ok = dispatchLine(line, cb);
  CHECK(!ok, name);
  CHECK(gCli.total() == before, "CLI: invalid command fires no callbacks");
}

static void testSerialCli() {
  gCli.reset();
  const ConsoleCallbacks cb = makeCallbacks();

  CHECK(dispatchLine("", cb), "CLI: empty line is accepted");
  CHECK(dispatchLine("   ", cb), "CLI: whitespace line is accepted");
  CHECK(!dispatchLine(nullptr, cb), "CLI: null line rejected");
  CHECK(gCli.total() == 0, "CLI: empty/null fire no callbacks");

  expectOk(cb, "HELP", "CLI: HELP");
  CHECK(gCli.help == 1, "CLI: HELP fires onHelp");
  expectOk(cb, "info", "CLI: info");
  expectOk(cb, "imu", "CLI: imu");
  expectOk(cb, "imu stream 1", "CLI: imu stream 1");
  CHECK(gCli.imuStreamEnable, "CLI: imu stream 1 enables");
  expectOk(cb, "IMU STREAM 0", "CLI: IMU STREAM 0 case-insensitive");
  CHECK(!gCli.imuStreamEnable, "CLI: imu stream 0 disables");
  expectOk(cb, "cal", "CLI: cal");
  expectOk(cb, "axis -1 1 1 swap", "CLI: axis -1 1 1 swap");
  CHECK(gCli.axisSx == -1 && gCli.axisSy == 1 && gCli.axisSz == 1 && gCli.axisSwap,
        "CLI: axis args parsed");
  expectOk(cb, "sfx boot", "CLI: sfx boot");
  CHECK(gCli.sfxId == SFX_BOOT_CHIME, "CLI: sfx boot -> SFX_BOOT_CHIME");
  expectOk(cb, "sfx all", "CLI: sfx all");
  CHECK(gCli.sfxSweep == 1, "CLI: sfx all fires sweep");
  expectOk(cb, "vol 55", "CLI: vol 55");
  CHECK(gCli.volPct == 55, "CLI: vol 55 stored");
  expectOk(cb, "mute 1", "CLI: mute 1");
  CHECK(gCli.muteOn, "CLI: mute 1");
  expectOk(cb, "gesture hard", "CLI: gesture hard");
  CHECK(gCli.gestureId == GESTURE_SHAKE_HARD, "CLI: gesture hard");
  CHECK(gCli.gestureIntensity == 1.0f, "CLI: gesture intensity 1");
  expectOk(cb, "scene dance", "CLI: scene dance");
  CHECK(gCli.sceneId == SCENE_SEED_DANCE, "CLI: scene dance");
  expectOk(cb, "char big 14", "CLI: char big 14");
  CHECK(gCli.charId == CHAR_BIG && gCli.anim == (AnimSlot)14, "CLI: char big 14");
  expectOk(cb, "weather rainy", "CLI: weather rainy");
  CHECK(gCli.weatherId == WEATHER_RAINY, "CLI: weather rainy");
  expectOk(cb, "spi 27", "CLI: spi 27");
  CHECK(std::fabs(gCli.spiMhz - 27.0f) < 0.001f, "CLI: spi 27 MHz");
  expectOk(cb, "rot 1", "CLI: rot 1");
  CHECK(gCli.rotVal == 1, "CLI: rot 1");
  expectOk(cb, "inv 1", "CLI: inv 1");
  CHECK(gCli.invOn, "CLI: inv 1");
  expectOk(cb, "hud 0", "CLI: hud 0");
  CHECK(!gCli.hudOn, "CLI: hud 0");
  expectOk(cb, "test", "CLI: test");

  // Remaining command families so the suite covers 20+ verbs.
  expectOk(cb, "?", "CLI: ? help alias");
  expectOk(cb, "calibrate", "CLI: calibrate alias");
  expectOk(cb, "volume 0", "CLI: volume alias");
  expectOk(cb, "mute off", "CLI: mute off");
  expectOk(cb, "hud 1", "CLI: hud 1");
  expectOk(cb, "inv 0", "CLI: inv 0");
  expectOk(cb, "rot 3", "CLI: rot 3");
  expectOk(cb, "weather night", "CLI: weather night");
  CHECK(gCli.weatherId == WEATHER_STARRY_NIGHT, "CLI: night -> STARRY_NIGHT");
  expectOk(cb, "weather sunny", "CLI: weather sunny");
  expectOk(cb, "weather breezy", "CLI: weather breezy");
  expectOk(cb, "weather twilight", "CLI: weather twilight");
  expectOk(cb, "scene roam", "CLI: scene roam");
  expectOk(cb, "scene parade", "CLI: scene parade");
  expectOk(cb, "scene bounce", "CLI: scene bounce");
  expectOk(cb, "scene rain", "CLI: scene rain");
  expectOk(cb, "scene quake", "CLI: scene quake");
  expectOk(cb, "scene peekaboo", "CLI: scene peekaboo");
  expectOk(cb, "scene ball", "CLI: scene ball");
  expectOk(cb, "scene float", "CLI: scene float");
  expectOk(cb, "scene spin", "CLI: scene spin");
  expectOk(cb, "scene zerog", "CLI: scene zerog");
  expectOk(cb, "scene nap", "CLI: scene nap");
  expectOk(cb, "char chu 0", "CLI: char chu 0");
  expectOk(cb, "char chibi 24", "CLI: char chibi 24");
  expectOk(cb, "anim big 1", "CLI: anim alias");
  expectOk(cb, "gesture tap", "CLI: gesture tap");
  expectOk(cb, "gesture dtap", "CLI: gesture dtap");
  expectOk(cb, "gesture shake", "CLI: gesture shake");
  expectOk(cb, "gesture left", "CLI: gesture left");
  expectOk(cb, "gesture right", "CLI: gesture right");
  expectOk(cb, "gesture fwd", "CLI: gesture fwd");
  expectOk(cb, "gesture back", "CLI: gesture back");
  expectOk(cb, "gesture flip", "CLI: gesture flip");
  expectOk(cb, "gesture spin", "CLI: gesture spin");
  expectOk(cb, "gesture fall", "CLI: gesture fall");
  expectOk(cb, "gesture rock", "CLI: gesture rock");
  expectOk(cb, "gesture sleep", "CLI: gesture sleep");
  expectOk(cb, "sfx shake", "CLI: sfx shake");
  expectOk(cb, "sfx quake", "CLI: sfx quake");
  expectOk(cb, "sfx tap", "CLI: sfx tap");
  expectOk(cb, "sfx dtap", "CLI: sfx dtap");
  expectOk(cb, "sfx land", "CLI: sfx land");
  expectOk(cb, "axis 1 -1 1", "CLI: axis without swap");
  CHECK(!gCli.axisSwap, "CLI: axis swap defaults false");
  expectOk(cb, "  VoL 100  ", "CLI: padded mixed-case vol");
  CHECK(gCli.volPct == 100, "CLI: vol 100 accepted");

  const char *help = consoleHelpText();
  CHECK(help && std::strstr(help, "weather") != nullptr, "CLI: help text mentions weather");

  // Invalid / out-of-range: must return false and fire nothing.
  expectReject(cb, "nope", "CLI: unknown command");
  expectReject(cb, "help extra", "CLI: help extra args");
  expectReject(cb, "info now", "CLI: info extra args");
  expectReject(cb, "imu stream", "CLI: imu stream missing arg");
  expectReject(cb, "imu stream 2", "CLI: imu stream out of range");
  expectReject(cb, "imu foo 1", "CLI: imu unknown subcommand");
  expectReject(cb, "cal now", "CLI: cal extra args");
  expectReject(cb, "axis -1 1", "CLI: axis missing sz");
  expectReject(cb, "axis a b c", "CLI: axis non-numeric");
  expectReject(cb, "axis -1 1 1 maybe", "CLI: axis bad swap token");
  expectReject(cb, "sfx", "CLI: sfx missing name");
  expectReject(cb, "sfx nope", "CLI: sfx unknown name");
  expectReject(cb, "vol", "CLI: vol missing");
  expectReject(cb, "vol -1", "CLI: vol below range");
  expectReject(cb, "vol 101", "CLI: vol above range");
  expectReject(cb, "vol 12.5", "CLI: vol non-integer");
  expectReject(cb, "mute 2", "CLI: mute out of range");
  expectReject(cb, "gesture", "CLI: gesture missing");
  expectReject(cb, "gesture moonwalk", "CLI: gesture unknown");
  expectReject(cb, "scene", "CLI: scene missing");
  expectReject(cb, "scene picnic", "CLI: scene unknown");
  expectReject(cb, "char big", "CLI: char missing slot");
  expectReject(cb, "char big -1", "CLI: char slot below range");
  expectReject(cb, "char big 25", "CLI: char slot above range");
  expectReject(cb, "char dog 1", "CLI: char unknown id");
  expectReject(cb, "weather fog", "CLI: weather unknown");
  expectReject(cb, "weather", "CLI: weather missing");
  expectReject(cb, "spi 0", "CLI: spi zero rejected");
  expectReject(cb, "spi -4", "CLI: spi negative rejected");
  expectReject(cb, "spi fast", "CLI: spi non-numeric");
  expectReject(cb, "rot -1", "CLI: rot below range");
  expectReject(cb, "rot 4", "CLI: rot above range");
  expectReject(cb, "inv 3", "CLI: inv out of range");
  expectReject(cb, "hud 2", "CLI: hud out of range");
  expectReject(cb, "hud", "CLI: hud missing");
  expectReject(cb, "test now", "CLI: test extra args");
}

int main() {
  testSceneBackground();
  testParticleSystem();
  testHudOverlay();
  testStripCompositor();
  testSerialCli();

  std::printf("\n=== test_gfx_cli ===\n");
  std::printf("passed: %d\n", gPass);
  std::printf("failed: %d\n", gFail);
  std::printf("total:  %d\n", gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
