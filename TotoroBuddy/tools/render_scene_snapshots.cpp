/*
  EvaPulse TotoroBuddy — host C++17 scene snapshot renderer.
  Loads the real TotoroBuddy/src/sprites.rle pack, drives the same
  InteractionDirector + world FX + StripCompositor pipeline as firmware,
  and writes 8 mid-action 320x240 PPM frames for the showcase gallery.
*/
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "app_types.h"
#include "board_pins.h"
#include "gfx/emotion_bubbles.h"
#include "gfx/ground_props.h"
#include "gfx/hud_overlay.h"
#include "gfx/particles.h"
#include "gfx/rle_sprite.h"
#include "gfx/scene_bg.h"
#include "gfx/strip_compositor.h"
#include "gfx/transition_fx.h"
#include "prng.h"
#include "sim/interaction_director.h"
#include "sprites_meta.h"

// sprites_meta.h declares firmware blob symbols; this host tool loads the
// binary from disk, so provide dummy definitions to satisfy the linker.
extern "C" {
const uint8_t sprites_rle_blob[1] = {0};
const uint8_t sprites_rle_blob_end[1] = {0};
}

using namespace totoro;

namespace {

constexpr float kFrameDt = 1.0f / 30.0f;
constexpr float kSceneHoldSec = 1.2f;
constexpr int kSceneCount = 8;

struct SceneSpec {
  TrioScene scene;
  const char *name;
};

constexpr SceneSpec kScenes[kSceneCount] = {
    {SCENE_PARADE, "PARADE"},
    {SCENE_UMBRELLA_RAIN, "UMBRELLA_RAIN"},
    {SCENE_BELLY_BOUNCE, "BELLY_BOUNCE"},
    {SCENE_SEED_DANCE, "SEED_DANCE"},
    {SCENE_EARTHQUAKE, "EARTHQUAKE"},
    {SCENE_PEEKABOO_CHAIN, "PEEKABOO_CHAIN"},
    {SCENE_UPSIDE_DOWN_FLOAT, "UPSIDE_DOWN_FLOAT"},
    {SCENE_COZY_NAP, "COZY_NAP"},
};

bool loadFile(const std::string &path, std::vector<uint8_t> &out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff n = in.tellg();
  if (n <= 0) return false;
  in.seekg(0, std::ios::beg);
  out.resize(static_cast<size_t>(n));
  in.read(reinterpret_cast<char *>(out.data()), n);
  return static_cast<bool>(in) || in.eof();
}

bool loadSpritesRle(const char *explicitPath, std::vector<uint8_t> &out) {
  if (explicitPath && explicitPath[0] != '\0') {
    return loadFile(explicitPath, out);
  }
  const char *candidates[] = {
      "TotoroBuddy/src/sprites.rle",
      "src/sprites.rle",
      "../src/sprites.rle",
      "TotoroBuddy\\src\\sprites.rle",
  };
  for (const char *p : candidates) {
    if (loadFile(p, out)) return true;
  }
  return false;
}

MotionState restMotion() {
  MotionState m{};
  m.grav_y = 1.0f;
  m.total_accel_g = 1.0f;
  m.tilt_y_norm = 1.0f;
  m.imu_online = true;
  m.gesture = GESTURE_NONE;
  m.gesture_intensity = 0.0f;
  return m;
}

void configureMotion(TrioScene scene, MotionState &m) {
  m = restMotion();
  switch (scene) {
    case SCENE_UMBRELLA_RAIN:
      m.tilt_y_norm = 0.55f;
      break;
    case SCENE_EARTHQUAKE:
      m.shake_energy = 0.85f;
      m.total_accel_g = 1.35f;
      break;
    case SCENE_UPSIDE_DOWN_FLOAT:
      m.upside_down = true;
      m.grav_y = -1.0f;
      m.tilt_y_norm = -1.0f;
      m.total_accel_g = 1.0f;
      break;
    case SCENE_COZY_NAP:
      m.still_ms = 4000;
      break;
    default:
      break;
  }
}

void rgb565BeToRgb888(uint16_t be, uint8_t &r, uint8_t &g, uint8_t &b) {
  const uint16_t c = swap16(be);
  r = static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31);
  g = static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63);
  b = static_cast<uint8_t>((c & 0x1F) * 255 / 31);
}

bool writePpm(const std::string &path, const uint16_t *frameBE) {
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  out << "P6\n" << SCREEN_W << " " << SCREEN_H << "\n255\n";
  std::vector<uint8_t> rgb(static_cast<size_t>(SCREEN_W) * SCREEN_H * 3u);
  const int n = SCREEN_W * SCREEN_H;
  for (int i = 0; i < n; ++i) {
    uint8_t r = 0, g = 0, b = 0;
    rgb565BeToRgb888(frameBE[i], r, g, b);
    rgb[static_cast<size_t>(i) * 3u + 0u] = r;
    rgb[static_cast<size_t>(i) * 3u + 1u] = g;
    rgb[static_cast<size_t>(i) * 3u + 2u] = b;
  }
  out.write(reinterpret_cast<const char *>(rgb.data()),
            static_cast<std::streamsize>(rgb.size()));
  return static_cast<bool>(out);
}

struct FrameStats {
  int unique = 0;
  int nonzero = 0;
};

FrameStats analyzeFrame(const uint16_t *frame) {
  FrameStats s{};
  std::vector<uint8_t> seen(65536, 0);
  const int n = SCREEN_W * SCREEN_H;
  for (int i = 0; i < n; ++i) {
    const uint16_t c = frame[i];
    if (!seen[c]) {
      seen[c] = 1;
      ++s.unique;
    }
    if (c != 0) ++s.nonzero;
  }
  return s;
}

class SceneRenderer {
 public:
  bool init(const char *rlePath) {
    if (!loadSpritesRle(rlePath, blob_)) {
      std::fprintf(stderr, "FAIL: could not load TotoroBuddy/src/sprites.rle\n");
      return false;
    }
    if (blob_.size() != SPRITES_TOTAL_BYTES) {
      std::fprintf(stderr, "FAIL: sprites.rle size %zu != %u\n", blob_.size(),
                   static_cast<unsigned>(SPRITES_TOTAL_BYTES));
      return false;
    }

    catalog_.rleBlob = blob_.data();
    catalog_.frames = sprites_frames;
    catalog_.frameCount = SPRITES_TOTAL_FRAMES;
    catalog_.anims = &sprites_anims[0][0];
    for (int i = 0; i < CHAR_COUNT; ++i) {
      catalog_.chars[i] = sprites_chars[i];
    }
    catalog_.paletteTable = sprites_palette;
    frame_.assign(static_cast<size_t>(SCREEN_W) * SCREEN_H, 0);
    return true;
  }

  bool renderScene(int index, const std::string &outDir) {
    const SceneSpec &spec = kScenes[index];
    resetWorld();
    director_.triggerScene(spec.scene);

    MotionState motion{};
    configureMotion(spec.scene, motion);
    if (spec.scene == SCENE_EARTHQUAKE) {
      director_.world().applyQuakeLaunch(0.90f, fxRng_);
    } else if (spec.scene == SCENE_BELLY_BOUNCE) {
      director_.world().applyImpulse(CHAR_CHU, 70.0f, -40.0f);
      director_.world().applyImpulse(CHAR_CHIBI, -70.0f, -50.0f);
    }

    const int maxSteps = static_cast<int>((kSceneHoldSec * 4.0f) / kFrameDt + 0.5f);
    float heldSec = 0.0f;
    for (int i = 0; i < maxSteps && heldSec + 1.0e-4f < kSceneHoldSec; ++i) {
      motion.gesture = GESTURE_NONE;
      director_.tick(kFrameDt, motion, lastOut_);
      // Parade / bounce physics can interrupt the requested scene; re-latch so
      // the snapshot stays mid-action on the iconic choreography.
      if (director_.activeScene() != spec.scene) {
        director_.triggerScene(spec.scene);
        if (spec.scene == SCENE_PARADE) {
          director_.world().body(CHAR_BIG).x = 160.0f;
          director_.world().body(CHAR_CHU).x = 78.0f;
          director_.world().body(CHAR_CHIBI).x = 246.0f;
        }
      } else {
        heldSec += kFrameDt;
      }
      applyDirectorFx(kFrameDt, motion);
    }

    if (director_.activeScene() != spec.scene || heldSec + 1.0e-4f < kSceneHoldSec) {
      std::fprintf(stderr, "FAIL: scene %s left early (now %s, held=%.2f)\n",
                   spec.name, sceneName(director_.activeScene()), heldSec);
      return false;
    }

    ActorRenderState actors[CHAR_COUNT] = {
        director_.renderState(CHAR_BIG),
        director_.renderState(CHAR_CHU),
        director_.renderState(CHAR_CHIBI),
    };
    compositor_.renderFullFrame(frame_.data(), sceneBg_, particles_, hud_, actors,
                                CHAR_COUNT, &catalog_);

    const FrameStats stats = analyzeFrame(frame_.data());
    if (stats.unique < 8 || stats.nonzero < (SCREEN_W * SCREEN_H) / 4) {
      std::fprintf(stderr, "FAIL: scene %s rendered a blank/near-blank frame\n",
                   spec.name);
      return false;
    }

    char path[512];
    std::snprintf(path, sizeof(path), "%s/scene_%d.ppm", outDir.c_str(), index);
    if (!writePpm(path, frame_.data())) {
      std::fprintf(stderr, "FAIL: could not write %s\n", path);
      return false;
    }

    std::printf("SCENE %d %s unique=%d particles=%d -> %s\n", index, spec.name,
                stats.unique, particles_.liveCount(), path);
    return true;
  }

 private:
  std::vector<uint8_t> blob_;
  std::vector<uint16_t> frame_;
  SpriteCatalog catalog_{};
  InteractionDirector director_;
  SceneBackground sceneBg_;
  ParticleSystem particles_;
  GroundProps groundProps_;
  SootSprites sootSprites_;
  EmotionBubbles emotionBubbles_;
  TransitionFx transitionFx_;
  HudOverlay hud_;
  StripCompositor compositor_;
  DirectorOutputs lastOut_{};
  Rng fxRng_{0xE0A9015E70700001ULL};
  float rainSpawnAccum_ = 0.0f;
  float zzzSpawnAccum_ = 0.0f;

  void resetWorld() {
    director_.init(sprites_chars, sprites_anims, 0x544F544F524F3031ULL);
    sceneBg_ = SceneBackground();
    sceneBg_.setMood(WEATHER_SUNNY);
    particles_.clear();
    groundProps_.reset();
    sootSprites_ = SootSprites();
    emotionBubbles_.clear();
    transitionFx_ = TransitionFx();
    hud_ = HudOverlay();
    hud_.setEnabled(true);
    hud_.setFps(30.0f);
    compositor_ = StripCompositor();
    compositor_.attachWorldLayers(&groundProps_, &emotionBubbles_, &transitionFx_);
    compositor_.attachSootSprites(&sootSprites_);
    compositor_.setDirtySkipping(false);
    compositor_.invalidateAllStrips();
    lastOut_ = DirectorOutputs{};
    rainSpawnAccum_ = 0.0f;
    zzzSpawnAccum_ = 0.0f;
    fxRng_.seed(0xE0A9015E70700001ULL);
  }

  void applyDirectorFx(float dtSec, const MotionState &motion) {
    sceneBg_.setMood(lastOut_.weather);
    sceneBg_.setTiltX(motion.tilt_x_norm);
    sceneBg_.update(dtSec);

    if (lastOut_.screenShakeMag > 0.01f) {
      compositor_.addShake(lastOut_.screenShakeMag);
    }
    compositor_.updateShake(dtSec);

    for (int i = 0; i < CHAR_COUNT; ++i) {
      if (lastOut_.emoteCue[i] != EMOTE_NONE) {
        emotionBubbles_.trigger(static_cast<CharId>(i), lastOut_.emoteCue[i], 1.35f);
      }
    }
    emotionBubbles_.update(dtSec);

    if (lastOut_.flashFx) {
      transitionFx_.pulseFlash(0.8f);
    }
    transitionFx_.update(dtSec, motion, lastOut_.activeScene);

    ActorRenderState actors[CHAR_COUNT] = {
        director_.renderState(CHAR_BIG),
        director_.renderState(CHAR_CHU),
        director_.renderState(CHAR_CHIBI),
    };
    groundProps_.update(dtSec, motion.tilt_x_norm, lastOut_.activeScene, actors);
    if (lastOut_.screenShakeMag > 0.25f) {
      sootSprites_.scatter(0.9f, motion.tilt_x_norm, fxRng_);
    }
    sootSprites_.update(dtSec, motion.tilt_x_norm, motion.upside_down, fxRng_);

    const ActorRenderState &big = actors[CHAR_BIG];
    const ActorRenderState &chu = actors[CHAR_CHU];
    const ActorRenderState &chibi = actors[CHAR_CHIBI];

    if (lastOut_.leafBurst) {
      particles_.spawnBurst(PARTICLE_LEAF, big.x, 70.0f, 7, fxRng_);
    }
    if (lastOut_.acornBurst) {
      particles_.spawnBurst(PARTICLE_ACORN, chibi.x, chibi.y - 38.0f, 5, fxRng_);
    }
    if (lastOut_.sparkleBurst) {
      particles_.spawnBurst(PARTICLE_SPARKLE, big.x, big.y - 68.0f, 6, fxRng_);
      particles_.spawnBurst(PARTICLE_SPARKLE, chu.x, chu.y - 45.0f, 4, fxRng_);
    }
    if (lastOut_.noteBurst) {
      particles_.spawnBurst(PARTICLE_NOTE, chu.x, chu.y - 62.0f, 4, fxRng_);
    }
    if (lastOut_.puffChar >= 0 && lastOut_.puffChar < CHAR_COUNT) {
      const ActorRenderState &p = actors[static_cast<int>(lastOut_.puffChar)];
      particles_.spawnBurst(PARTICLE_PUFF, p.x, p.y - 4.0f, 5, fxRng_);
    }

    if (lastOut_.rainActive) {
      rainSpawnAccum_ += dtSec * 24.0f;
      const int n = static_cast<int>(rainSpawnAccum_);
      if (n > 0) {
        rainSpawnAccum_ -= static_cast<float>(n);
        particles_.spawnRain(n > 4 ? 4 : n, fxRng_);
      }
    } else {
      rainSpawnAccum_ = 0.0f;
    }

    if (lastOut_.zzzActive) {
      zzzSpawnAccum_ += dtSec * 1.4f;
      if (zzzSpawnAccum_ >= 1.0f) {
        zzzSpawnAccum_ -= 1.0f;
        particles_.spawnBurst(PARTICLE_ZZZ, big.x + 14.0f, big.y - 82.0f, 1, fxRng_);
      }
    } else {
      zzzSpawnAccum_ = 0.0f;
    }

    particles_.update(dtSec, motion.tilt_x_norm * 1.2f,
                      motion.upside_down ? -0.6f : 1.0f);

    if (lastOut_.bannerText && lastOut_.bannerText[0] != '\0') {
      hud_.triggerBadge(lastOut_.bannerText, 1.1f);
    } else {
      hud_.setBadge(HudOverlay::badgeForScene(lastOut_.activeScene));
    }
    hud_.setTilt(motion.tilt_x_norm, motion.tilt_y_norm);
    hud_.setShakeEnergy(motion.shake_energy);
    hud_.setFps(30.0f);
    hud_.update(dtSec);
  }
};

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr,
                 "usage: render_scene_snapshots <out_dir> [sprites.rle]\n");
    return 2;
  }

  const char *outDir = argv[1];
  const char *rlePath = (argc >= 3) ? argv[2] : nullptr;

  SceneRenderer renderer;
  if (!renderer.init(rlePath)) return 1;

  for (int i = 0; i < kSceneCount; ++i) {
    if (!renderer.renderScene(i, outDir)) return 1;
  }

  std::printf("SNAPSHOT_RESULT scenes=%d ok=1\n", kSceneCount);
  return 0;
}
