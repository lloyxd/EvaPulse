/*
  Host C++17 closed-loop E2E simulation for TotoroBuddy.
  Wires synthetic MPU-6050 waveforms through ImuFilter, GestureDetector,
  InteractionDirector, AudioMixer, SceneBackground, ParticleSystem,
  HudOverlay, and StripCompositor, loading the real sprites.rle pack from disk.
*/
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "app_types.h"
#include "audio/audio_mixer.h"
#include "board_pins.h"
#include "gfx/hud_overlay.h"
#include "gfx/particles.h"
#include "gfx/scene_bg.h"
#include "gfx/strip_compositor.h"
#include "motion/gesture_detector.h"
#include "motion/imu_filter.h"
#include "prng.h"
#include "sim/interaction_director.h"
#include "sprites_meta.h"

// sprites_meta.h declares firmware blob symbols; this host test loads the
// binary from disk, so provide dummy definitions to satisfy the linker.
extern "C" {
const uint8_t sprites_rle_blob[1] = {0};
const uint8_t sprites_rle_blob_end[1] = {0};
}

using namespace totoro;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kImuDt = 0.005f;
constexpr uint32_t kImuDtMs = 5;
constexpr float kFrameDt = 1.0f / 30.0f;
constexpr float kScenarioSec = 10.0f;
constexpr uint32_t kAudioHz = AUDIO_SAMPLE_HZ;
constexpr int kPcmBound = 32767;

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
    std::printf("  PASS  %s\n", name);
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

void checkMsg(bool cond, const char *name, const char *detail) {
  if (cond) {
    ++gPass;
    std::printf("  PASS  %s\n", name);
  } else {
    ++gFail;
    std::printf("  FAIL  %s  (%s)\n", name, detail);
  }
}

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

bool loadSpritesRle(std::vector<uint8_t> &out) {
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

struct PcmStats {
  int peak = 0;
  int64_t absSum = 0;
  int samples = 0;
  bool bounded = true;
  bool stereoMatch = true;
  bool finite = true;

  void add(int16_t left, int16_t right) {
    ++samples;
    if (left != right) stereoMatch = false;
    const int aL = left < 0 ? -static_cast<int>(left) : static_cast<int>(left);
    const int aR = right < 0 ? -static_cast<int>(right) : static_cast<int>(right);
    if (aL > kPcmBound || aR > kPcmBound) bounded = false;
    if (aL > peak) peak = aL;
    if (aR > peak) peak = aR;
    absSum += aL;
    absSum += aR;
  }

  bool audible() const { return peak >= 80 && absSum > 0; }
};

struct FrameStats {
  int unique = 0;
  int nonzero = 0;
  int black = 0;
  uint16_t sky = 0;
  uint16_t grass = 0;
  uint32_t hash = 0;
};

FrameStats analyzeFrame(const uint16_t *frame) {
  FrameStats s{};
  std::vector<uint8_t> seen(65536, 0);
  uint32_t h = 2166136261u;
  const int n = SCREEN_W * SCREEN_H;
  for (int i = 0; i < n; ++i) {
    const uint16_t c = frame[i];
    if (!seen[c]) {
      seen[c] = 1;
      ++s.unique;
    }
    if (c != 0) ++s.nonzero;
    if (c == 0) ++s.black;
    h ^= c;
    h *= 16777619u;
  }
  s.hash = h;
  s.sky = frame[8 * SCREEN_W + 4];
  s.grass = frame[230 * SCREEN_W + 40];
  return s;
}

struct Sim {
  ImuFilter filter;
  GestureDetector detector;
  InteractionDirector director;
  AudioMixer mixer;
  SceneBackground bg;
  ParticleSystem particles;
  HudOverlay hud;
  StripCompositor compositor;
  SpriteCatalog catalog{};
  Rng fxRng{0xE0A9015E70700001ULL};
  std::vector<uint8_t> blob;
  std::vector<uint16_t> frame;
  MotionState motion{};
  DirectorOutputs lastOut{};
  uint32_t nowMs = 0;
  float timeSec = 0.0f;
  float frameAccum = 0.0f;
  float audioAccum = 0.0f;
  float rainSpawnAccum = 0.0f;
  float zzzSpawnAccum = 0.0f;
  int framesRendered = 0;
  int framesRich = 0;
  int framesMoved = 0;
  double renderMsTotal = 0.0;
  uint32_t prevFrameHash = 0;
  float actorX0[CHAR_COUNT]{};
  float actorY0[CHAR_COUNT]{};
  float actorMaxDx[CHAR_COUNT]{};
  float actorMaxDy[CHAR_COUNT]{};
  bool sawGesture[GESTURE_COUNT]{};
  bool sawScene[SCENE_COUNT]{};
  bool sawSfx[SFX_COUNT]{};
  bool quakeAirborne = false;
  bool quakeShake = false;
  bool quakeLeaves = false;
  bool quakeAcorns = false;
  bool tapJump = false;
  bool tiltSlidRight = false;
  bool flipFloated = false;
  bool spinVortex = false;
  bool seedDance = false;
  float tiltStartMeanX = 0.0f;
  bool tiltArmed = false;
  PcmStats pcmBoot{};
  PcmStats pcmTilt{};
  PcmStats pcmTap{};
  PcmStats pcmQuake{};
  PcmStats pcmFlip{};
  PcmStats pcmSpin{};
  PcmStats *pcmCapture = nullptr;
  int pcmCaptureLeft = 0;
  bool bootChimePlayed = false;

  bool init() {
    if (!loadSpritesRle(blob)) {
      std::printf("FAIL: could not load TotoroBuddy/src/sprites.rle\n");
      return false;
    }
    if (blob.size() != SPRITES_TOTAL_BYTES) {
      std::printf("FAIL: sprites.rle size %zu != %u\n", blob.size(),
                  static_cast<unsigned>(SPRITES_TOTAL_BYTES));
      return false;
    }

    catalog.rleBlob = blob.data();
    catalog.frames = sprites_frames;
    catalog.frameCount = SPRITES_TOTAL_FRAMES;
    catalog.anims = &sprites_anims[0][0];
    for (int i = 0; i < CHAR_COUNT; ++i) {
      catalog.chars[i] = sprites_chars[i];
    }
    catalog.paletteTable = sprites_palette;

    filter.reset();
    detector.reset();
    director.init(sprites_chars, sprites_anims, 0x544F544F524F3031ULL);
    if (!mixer.begin(AUDIO_INIT_VOL)) {
      std::printf("FAIL: AudioMixer::begin failed on host\n");
      return false;
    }
    mixer.setVolumePercent(AUDIO_INIT_VOL);
    bg.setMood(WEATHER_SUNNY);
    particles.clear();
    hud.setEnabled(true);
    hud.triggerBadge("TOTORO!", 1.8f);
    hud.showVolume(mixer.volumePercent(), 1.8f);
    frame.assign(static_cast<size_t>(SCREEN_W) * SCREEN_H, 0);

    mixer.play(SFX_BOOT_CHIME, 1.0f);
    bootChimePlayed = true;
    beginPcmCapture(&pcmBoot, 0.45f);
    return true;
  }

  void beginPcmCapture(PcmStats *dst, float seconds) {
    pcmCapture = dst;
    pcmCaptureLeft = static_cast<int>(seconds * static_cast<float>(kAudioHz) + 0.5f);
  }

  void renderAudio(float dtSec) {
    audioAccum += dtSec * static_cast<float>(kAudioHz);
    int frames = static_cast<int>(audioAccum);
    if (frames <= 0) return;
    audioAccum -= static_cast<float>(frames);

    int16_t block[AudioMixer::kBlockFrames * 2u];
    while (frames > 0) {
      const int n = frames > static_cast<int>(AudioMixer::kBlockFrames)
                        ? static_cast<int>(AudioMixer::kBlockFrames)
                        : frames;
      mixer.renderBlock(block, static_cast<size_t>(n));
      for (int i = 0; i < n; ++i) {
        const int16_t L = block[i * 2];
        const int16_t R = block[i * 2 + 1];
        if (pcmCapture && pcmCaptureLeft > 0) {
          pcmCapture->add(L, R);
          --pcmCaptureLeft;
          if (pcmCaptureLeft == 0) pcmCapture = nullptr;
        }
      }
      frames -= n;
    }
  }

  void applyDirectorFx(float dtSec) {
    for (uint8_t i = 0; i < lastOut.sfxCount; ++i) {
      const SfxId id = lastOut.sfxQueue[i];
      if (id > SFX_NONE && id < SFX_COUNT) {
        sawSfx[id] = true;
        mixer.play(id, 1.0f);
        if (id == SFX_TILT_WHOOSH_R && pcmTilt.samples == 0 && pcmCapture != &pcmTilt) {
          beginPcmCapture(&pcmTilt, 0.22f);
        } else if (id == SFX_TAP_BOING && pcmTap.samples == 0 && pcmCapture != &pcmTap) {
          beginPcmCapture(&pcmTap, 0.20f);
        } else if (id == SFX_SHAKE_EARTHQUAKE && pcmQuake.samples == 0 &&
                   pcmCapture != &pcmQuake) {
          beginPcmCapture(&pcmQuake, 0.40f);
        } else if (id == SFX_FLIP_FLOAT && pcmFlip.samples == 0 && pcmCapture != &pcmFlip) {
          beginPcmCapture(&pcmFlip, 0.30f);
        } else if (id == SFX_SPIN_TWIRL && pcmSpin.samples == 0 && pcmCapture != &pcmSpin) {
          beginPcmCapture(&pcmSpin, 0.28f);
        }
      }
    }

    bg.setMood(lastOut.weather);
    bg.setTiltX(motion.tilt_x_norm);
    bg.update(dtSec);

    if (lastOut.screenShakeMag > 0.01f) {
      compositor.addShake(lastOut.screenShakeMag);
    }
    compositor.updateShake(dtSec);

    const ActorRenderState &big = director.renderState(CHAR_BIG);
    const ActorRenderState &chu = director.renderState(CHAR_CHU);
    const ActorRenderState &chibi = director.renderState(CHAR_CHIBI);

    if (lastOut.leafBurst) {
      particles.spawnBurst(PARTICLE_LEAF, big.x, 70.0f, 7, fxRng);
    }
    if (lastOut.acornBurst) {
      particles.spawnBurst(PARTICLE_ACORN, chibi.x, chibi.y - 38.0f, 5, fxRng);
    }
    if (lastOut.sparkleBurst) {
      particles.spawnBurst(PARTICLE_SPARKLE, big.x, big.y - 68.0f, 6, fxRng);
      particles.spawnBurst(PARTICLE_SPARKLE, chu.x, chu.y - 45.0f, 4, fxRng);
    }
    if (lastOut.noteBurst) {
      particles.spawnBurst(PARTICLE_NOTE, chu.x, chu.y - 62.0f, 4, fxRng);
    }
    if (lastOut.puffChar >= 0 && lastOut.puffChar < CHAR_COUNT) {
      const ActorRenderState &p = director.renderState(static_cast<CharId>(lastOut.puffChar));
      particles.spawnBurst(PARTICLE_PUFF, p.x, p.y - 4.0f, 5, fxRng);
    }

    if (lastOut.rainActive) {
      rainSpawnAccum += dtSec * 24.0f;
      const int n = static_cast<int>(rainSpawnAccum);
      if (n > 0) {
        rainSpawnAccum -= static_cast<float>(n);
        particles.spawnRain(n > 4 ? 4 : n, fxRng);
      }
    } else {
      rainSpawnAccum = 0.0f;
    }

    if (lastOut.zzzActive) {
      zzzSpawnAccum += dtSec * 1.4f;
      if (zzzSpawnAccum >= 1.0f) {
        zzzSpawnAccum -= 1.0f;
        particles.spawnBurst(PARTICLE_ZZZ, big.x + 14.0f, big.y - 82.0f, 1, fxRng);
      }
    } else {
      zzzSpawnAccum = 0.0f;
    }

    particles.update(dtSec, motion.tilt_x_norm * 1.2f, motion.upside_down ? -0.6f : 1.0f);

    if (lastOut.bannerText && lastOut.bannerText[0] != '\0') {
      hud.triggerBadge(lastOut.bannerText, 1.1f);
    } else {
      hud.setBadge(HudOverlay::badgeForScene(lastOut.activeScene));
    }
    hud.setTilt(motion.tilt_x_norm, motion.tilt_y_norm);
    hud.setFps(30.0f);
    hud.update(dtSec);
  }

  float meanActorX() const {
    return (director.renderState(CHAR_BIG).x + director.renderState(CHAR_CHU).x +
            director.renderState(CHAR_CHIBI).x) /
           3.0f;
  }

  bool anyAirborne() const {
    return !director.world().body(CHAR_BIG).grounded ||
           !director.world().body(CHAR_CHU).grounded ||
           !director.world().body(CHAR_CHIBI).grounded;
  }

  bool allAirborne() const {
    return !director.world().body(CHAR_BIG).grounded &&
           !director.world().body(CHAR_CHU).grounded &&
           !director.world().body(CHAR_CHIBI).grounded;
  }

  void observe() {
    if (motion.gesture != GESTURE_NONE && motion.gesture < GESTURE_COUNT) {
      sawGesture[motion.gesture] = true;
    }
    if (lastOut.activeScene < SCENE_COUNT) {
      sawScene[lastOut.activeScene] = true;
    }

    if (sawGesture[GESTURE_TILT_RIGHT]) {
      if (!tiltArmed) {
        tiltStartMeanX = meanActorX();
        tiltArmed = true;
      } else if (meanActorX() > tiltStartMeanX + 4.0f) {
        tiltSlidRight = true;
      }
    }

    if (sawGesture[GESTURE_TAP] && anyAirborne()) {
      tapJump = true;
    }
    if (director.actor(CHAR_BIG).currentState() == ANIM_JUMP_PRIMARY ||
        director.actor(CHAR_CHIBI).currentState() == ANIM_JUMP_PRIMARY) {
      if (sawGesture[GESTURE_TAP]) tapJump = true;
    }

    if (lastOut.activeScene == SCENE_EARTHQUAKE || sawGesture[GESTURE_SHAKE_HARD]) {
      if (allAirborne()) quakeAirborne = true;
      if (lastOut.screenShakeMag > 0.5f ||
          std::fabs(compositor.shakeOffX()) > 0.2f ||
          std::fabs(compositor.shakeOffY()) > 0.2f) {
        quakeShake = true;
      }
      if (lastOut.leafBurst || particles.liveCount() > 0) quakeLeaves = true;
      if (lastOut.acornBurst) quakeAcorns = true;
    }

    if (lastOut.activeScene == SCENE_UPSIDE_DOWN_FLOAT || motion.upside_down) {
      const bool floated =
          director.renderState(CHAR_BIG).y < PhysicsWorld::GroundY - 4.0f ||
          director.renderState(CHAR_CHU).y < PhysicsWorld::GroundY - 4.0f ||
          director.renderState(CHAR_CHIBI).y < PhysicsWorld::GroundY - 4.0f ||
          anyAirborne();
      if (floated) flipFloated = true;
    }

    if (lastOut.activeScene == SCENE_SPIN_VORTEX) spinVortex = true;
    if (lastOut.activeScene == SCENE_SEED_DANCE) seedDance = true;
    if (director.actor(CHAR_BIG).currentState() == ANIM_SEED_DANCE ||
        director.actor(CHAR_CHIBI).currentState() == ANIM_SEED_DANCE) {
      seedDance = true;
    }
  }

  void renderFrame() {
    ActorRenderState actors[CHAR_COUNT] = {
        director.renderState(CHAR_BIG),
        director.renderState(CHAR_CHU),
        director.renderState(CHAR_CHIBI),
    };

    const auto t0 = std::chrono::steady_clock::now();
    compositor.renderFullFrame(frame.data(), bg, particles, hud, actors, CHAR_COUNT,
                               &catalog);
    const auto t1 = std::chrono::steady_clock::now();
    renderMsTotal += std::chrono::duration<double, std::milli>(t1 - t0).count();

    const FrameStats fs = analyzeFrame(frame.data());
    const bool rich = fs.unique >= 24 && fs.nonzero > (SCREEN_W * SCREEN_H) / 2 &&
                      fs.sky != fs.grass && fs.unique > 2;
    if (rich) ++framesRich;

    if (framesRendered == 0) {
      for (int i = 0; i < CHAR_COUNT; ++i) {
        actorX0[i] = actors[i].x;
        actorY0[i] = actors[i].y;
      }
    } else {
      bool moved = fs.hash != prevFrameHash;
      for (int i = 0; i < CHAR_COUNT; ++i) {
        const float dx = std::fabs(actors[i].x - actorX0[i]);
        const float dy = std::fabs(actors[i].y - actorY0[i]);
        if (dx > actorMaxDx[i]) actorMaxDx[i] = dx;
        if (dy > actorMaxDy[i]) actorMaxDy[i] = dy;
        if (dx > 1.5f || dy > 1.5f) moved = true;
        if (actors[i].frame_index != 0) moved = true;
      }
      if (moved) ++framesMoved;
    }
    prevFrameHash = fs.hash;
    ++framesRendered;
  }

  void stepImu(float ax, float ay, float az, float gx, float gy, float gz) {
    nowMs += kImuDtMs;
    timeSec += kImuDt;

    ImuRawSample raw{};
    raw.ax_g = ax;
    raw.ay_g = ay;
    raw.az_g = az;
    raw.gx_dps = gx;
    raw.gy_dps = gy;
    raw.gz_dps = gz;
    raw.temp_c = 25.0f;
    raw.timestamp_ms = nowMs;
    raw.valid = true;

    filter.update(raw, kImuDt);
    motion = filter.state();
    detector.update(motion, kImuDt, nowMs);
    detector.applyTo(motion);

    director.tick(kImuDt, motion, lastOut);
    applyDirectorFx(kImuDt);
    observe();
    renderAudio(kImuDt);

    frameAccum += kImuDt;
    if (frameAccum + 1.0e-6f >= kFrameDt) {
      frameAccum -= kFrameDt;
      renderFrame();
    }
  }

  void hold(float durationSec, float ax, float ay, float az, float gx = 0.0f,
            float gy = 0.0f, float gz = 0.0f) {
    const int steps = static_cast<int>(durationSec / kImuDt + 0.5f);
    for (int i = 0; i < steps; ++i) {
      stepImu(ax, ay, az, gx, gy, gz);
    }
  }

  void rest(float durationSec) { hold(durationSec, 0.0f, 0.0f, 1.0f); }

  void rampGravity(float durationSec, float ax0, float ay0, float az0, float ax1,
                   float ay1, float az1) {
    const int steps = static_cast<int>(durationSec / kImuDt + 0.5f);
    for (int i = 1; i <= steps; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(steps);
      stepImu(ax0 + (ax1 - ax0) * t, ay0 + (ay1 - ay0) * t, az0 + (az1 - az0) * t,
              0.0f, 0.0f, 0.0f);
    }
  }

  void rotatePitchRoll(float durationSec, float theta0, float theta1) {
    const int steps = static_cast<int>(durationSec / kImuDt + 0.5f);
    for (int i = 1; i <= steps; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(steps);
      const float theta = theta0 + (theta1 - theta0) * u;
      stepImu(std::sin(theta), 0.0f, std::cos(theta), 0.0f, 0.0f, 0.0f);
    }
  }

  void crispTap() {
    stepImu(0.0f, 0.0f, 1.70f, 0.0f, 0.0f, 0.0f);
    rest(0.040f);
  }

  void hardShake(float durationSec) {
    const int steps = static_cast<int>(durationSec / kImuDt + 0.5f);
    for (int i = 0; i < steps; ++i) {
      const float ax = (i & 1) ? 2.50f : -2.50f;
      stepImu(ax, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    }
  }
};

void runScenario(Sim &sim) {
  // 0.00-0.70  stationary boot + boot chime
  sim.rest(0.70f);

  // 0.70-1.50  right tilt
  sim.rampGravity(0.25f, 0.0f, 0.0f, 1.0f, 0.65f, 0.0f, 0.76f);
  sim.hold(0.55f, 0.65f, 0.0f, 0.76f);
  sim.rampGravity(0.25f, 0.65f, 0.0f, 0.76f, 0.0f, 0.0f, 1.0f);
  sim.rest(0.40f);

  // ~2.15 tap
  sim.crispTap();
  sim.rest(0.50f);

  // hard earthquake shake
  sim.hardShake(0.40f);
  sim.rest(1.20f);

  // upside-down flip
  sim.rotatePitchRoll(0.40f, 0.0f, kPi);
  sim.hold(0.50f, 0.0f, 0.0f, -1.0f);
  sim.rotatePitchRoll(0.40f, kPi, 2.0f * kPi);
  // Let the trio land and separate so the 2 s vortex can chain into seed dance.
  sim.rest(1.20f);

  // spin -> vortex, then seed dance
  sim.hold(0.12f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 240.0f);

  while (sim.timeSec + 1.0e-4f < kScenarioSec) {
    sim.rest(kImuDt);
  }

  // Drain any remaining PCM capture windows.
  if (sim.pcmCaptureLeft > 0) {
    sim.renderAudio(static_cast<float>(sim.pcmCaptureLeft) / static_cast<float>(kAudioHz) +
                    0.01f);
  }
  if (sim.framesRendered == 0) sim.renderFrame();
}

void reportPcm(const char *label, const PcmStats &pcm) {
  char detail[192];
  std::snprintf(detail, sizeof(detail), "peak=%d absSum=%lld samples=%d stereo=%d bound=%d",
                pcm.peak, static_cast<long long>(pcm.absSum), pcm.samples,
                pcm.stereoMatch ? 1 : 0, pcm.bounded ? 1 : 0);
  char name[128];
  std::snprintf(name, sizeof(name), "%s PCM non-zero", label);
  checkMsg(pcm.audible(), name, detail);
  std::snprintf(name, sizeof(name), "%s PCM bounded stereo", label);
  checkMsg(pcm.bounded && pcm.stereoMatch && pcm.samples > 0, name, detail);
}

}  // namespace

int main() {
  std::printf("TotoroBuddy closed-loop E2E 3-peripheral simulation\n");

  Sim sim;
  check(sim.init(), "load real sprites.rle and init all subsystems");
  if (gFail != 0) {
    std::printf("E2E_RESULT passed=%d failed=%d total=%d avg_render_ms=0 frames=0\n",
                gPass, gFail, gPass + gFail);
    return 1;
  }

  check(sim.blob.size() == SPRITES_TOTAL_BYTES, "sprites.rle byte size matches metadata");
  check(sim.catalog.rleBlob == sim.blob.data(), "SpriteCatalog points at disk-loaded blob");
  check(sim.bootChimePlayed, "boot chime queued on mixer");

  runScenario(sim);

  char detail[192];
  std::snprintf(detail, sizeof(detail), "t=%.3fs frames=%d", sim.timeSec, sim.framesRendered);
  checkMsg(sim.timeSec >= 9.95f && sim.timeSec <= 10.10f, "scripted scenario lasts 10 seconds",
           detail);

  check(sim.sawGesture[GESTURE_TILT_RIGHT], "right tilt gesture detected from IMU waveform");
  check(sim.tiltSlidRight, "right tilt: trio slides right");
  check(sim.sawSfx[SFX_TILT_WHOOSH_R], "right tilt queues SFX_TILT_WHOOSH_R");

  check(sim.sawGesture[GESTURE_TAP], "tap gesture detected from IMU waveform");
  check(sim.tapJump, "tap: jump response");
  check(sim.sawSfx[SFX_TAP_BOING], "tap queues SFX_TAP_BOING");

  check(sim.sawGesture[GESTURE_SHAKE_HARD], "hard shake gesture detected from IMU waveform");
  check(sim.quakeAirborne, "earthquake: all 3 actors airborne");
  check(sim.quakeShake, "earthquake: screen shake active");
  check(sim.quakeLeaves, "earthquake: leaves spawned");
  check(sim.quakeAcorns, "earthquake: acorns spawned");
  check(sim.sawSfx[SFX_SHAKE_EARTHQUAKE], "earthquake queues SFX_SHAKE_EARTHQUAKE");

  check(sim.sawGesture[GESTURE_FLIP_UPSIDE_DOWN], "flip gesture detected from IMU waveform");
  check(sim.sawScene[SCENE_UPSIDE_DOWN_FLOAT], "flip enters SCENE_UPSIDE_DOWN_FLOAT");
  check(sim.flipFloated, "flip: upward parachute/helicopter float");
  check(sim.sawSfx[SFX_FLIP_FLOAT], "flip queues SFX_FLIP_FLOAT");

  check(sim.sawGesture[GESTURE_SPIN_CW], "spin gesture detected from IMU waveform");
  check(sim.spinVortex, "spin enters SCENE_SPIN_VORTEX");
  check(sim.seedDance, "spin continues into seed dance");
  check(sim.sawSfx[SFX_SPIN_TWIRL], "spin queues SFX_SPIN_TWIRL");

  std::snprintf(detail, sizeof(detail), "rich=%d / %d", sim.framesRich, sim.framesRendered);
  checkMsg(sim.framesRendered >= 280, "rendered ~30 fps over 10 seconds", detail);
  checkMsg(sim.framesRich == sim.framesRendered,
           "every 320x240 frame has rich color diversity", detail);

  const float maxMove = sim.actorMaxDx[CHAR_BIG] + sim.actorMaxDx[CHAR_CHU] +
                        sim.actorMaxDx[CHAR_CHIBI] + sim.actorMaxDy[CHAR_BIG] +
                        sim.actorMaxDy[CHAR_CHU] + sim.actorMaxDy[CHAR_CHIBI];
  std::snprintf(detail, sizeof(detail),
                "movedFrames=%d maxMove=%.2f dx=(%.1f,%.1f,%.1f) dy=(%.1f,%.1f,%.1f)",
                sim.framesMoved, maxMove, sim.actorMaxDx[CHAR_BIG], sim.actorMaxDx[CHAR_CHU],
                sim.actorMaxDx[CHAR_CHIBI], sim.actorMaxDy[CHAR_BIG], sim.actorMaxDy[CHAR_CHU],
                sim.actorMaxDy[CHAR_CHIBI]);
  checkMsg(sim.framesMoved > sim.framesRendered / 3, "actors visibly move across frames",
           detail);
  checkMsg(maxMove > 12.0f, "trio displacement across the scenario is visible", detail);

  reportPcm("boot chime", sim.pcmBoot);
  reportPcm("SFX_TILT_WHOOSH_R", sim.pcmTilt);
  reportPcm("SFX_TAP_BOING", sim.pcmTap);
  reportPcm("SFX_SHAKE_EARTHQUAKE", sim.pcmQuake);
  reportPcm("SFX_FLIP_FLOAT", sim.pcmFlip);
  reportPcm("SFX_SPIN_TWIRL", sim.pcmSpin);

  const double avgMs =
      sim.framesRendered > 0 ? sim.renderMsTotal / static_cast<double>(sim.framesRendered) : 0.0;
  std::printf("BENCH avg_host_render_ms=%.3f frames=%d total_render_ms=%.2f\n", avgMs,
              sim.framesRendered, sim.renderMsTotal);
  check(avgMs > 0.0 && avgMs < 250.0, "host 320x240 render benchmark completed");

  std::printf("\nE2E_RESULT passed=%d failed=%d total=%d avg_render_ms=%.3f frames=%d\n",
              gPass, gFail, gPass + gFail, avgMs, sim.framesRendered);
  return gFail == 0 ? 0 : 1;
}
