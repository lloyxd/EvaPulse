/*
  EvaPulse TotoroBuddy — Interactive LinkClick Studio Ghibli Cel Trio
  Target: ESP32 DevKit V1 + 2.0" ST7789V (320x240) + MAX98357A I2S Amp + MPU-6050/6500 IMU

  ARDUINO IDE / CLI SETTINGS REQUIRED:
    Board:            ESP32 Dev Module
    Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)
    FQBN:             esp32:esp32:esp32:PartitionScheme=huge_app

  Verified Wiring (ESP32 DevKit V1):
    Display (ST7789V 2.0"): CS=5, DC=2, RST=4, MOSI=23, SCLK=18, VCC=VIN(5V)
    Audio   (MAX98357A):    BCLK=26, LRC=27, DIN=25, VIN=5V
    Motion  (MPU-6050):     SDA=21, SCL=22, VCC=3V3 (or VIN 5V), AD0=GND (0x68)
    Button  (BOOT):         GPIO 0 (short press = cycle scene+chime, hold = cycle vol)
*/

#include <Arduino.h>
#include "board_pins.h"
#include "app_types.h"
#include "prng.h"
#include "sprites_meta.h"
#include "display_driver.h"
#include "motion/motion_task.h"
#include "motion/calibration_store.h"
#include "audio/audio_mixer.h"
#include "gfx/scene_bg.h"
#include "gfx/particles.h"
#include "gfx/ground_props.h"
#include "gfx/soot_sprites.h"
#include "gfx/emotion_bubbles.h"
#include "gfx/transition_fx.h"
#include "gfx/day_cycle.h"
#include "gfx/hud_overlay.h"
#include "gfx/strip_compositor.h"
#include "sim/interaction_director.h"
#include "cli/serial_console.h"
#include "cli/telemetry_formatter.h"
#include "cli/demo_sequencer.h"

using namespace totoro;

static DisplayDriver display;
static MotionEngine motionEngine;
static CalibrationStore configStore;
static AudioMixer audioMixer;
static InteractionDirector director;
static SceneBackground sceneBg;
static ParticleSystem particles;
static GroundProps groundProps;
static SootSprites sootSprites;
static EmotionBubbles emotionBubbles;
static TransitionFx transitionFx;
static DayCycle dayCycle;
static HudOverlay hud;
static StripCompositor compositor;
static SpriteCatalog catalog;
static DemoSequencer demoSeq;
static Rng fxRng(0xE0A9015E70700001ULL);

// Non-blocking speaker verification sweep state
static bool sfxSweepActive = false;
static uint8_t sfxSweepIdx = 0;
static uint32_t sfxSweepNextMs = 0;
static constexpr SfxId kSweepList[] = {
  SFX_BOOT_CHIME,
  SFX_TAP_BOING,
  SFX_SHAKE_MILD,
  SFX_BELLY_BOUNCE,
  SFX_TILT_WHOOSH_L,
  SFX_TILT_WHOOSH_R,
  SFX_FLIP_FLOAT,
  SFX_SPIN_TWIRL,
  SFX_TRIO_OCARINA,
  SFX_BIG_ROAR_LAUGH,
  SFX_CHU_CHIRP,
  SFX_CHIBI_SQUEAK,
  SFX_SHAKE_EARTHQUAKE,
};
static constexpr uint8_t kSweepCount = (uint8_t)(sizeof(kSweepList) / sizeof(kSweepList[0]));

// Telemetry & loop timing
static bool imuStreamEnabled = false;
static bool jsonTelemetryMode = false;
static uint32_t lastImuStreamMs = 0;
static uint32_t lastLoopUs = 0;
static float smoothedFps = 24.0f;
static uint32_t lastFrameDrawMs = 0;
static uint32_t frameCounter = 0;
static uint32_t lastLoggedGestureSeq = 0;
static TrioScene lastLoggedScene = SCENE_FREE_ROAM;
static float rainSpawnAccum = 0.0f;
static float zzzSpawnAccum = 0.0f;
static char telemetryBuf[512];

// BOOT button debouncing (short press = cycle interactive scene, hold = step volume)
static bool bootLastRaw = false;
static bool bootStable = false;
static bool bootHoldFired = false;
static uint32_t bootChangeMs = 0;
static uint32_t bootDownMs = 0;
static uint8_t bootSceneCycle = 0;
static constexpr int kVolSteps[] = {25, 42, 62, 82, 15};
static uint8_t bootVolIdx = 1;

static void buildSpriteCatalog() {
  catalog.rleBlob = sprites_rle_blob;
  catalog.rleBlobSize = SPRITES_TOTAL_BYTES;
  catalog.frames = sprites_frames;
  catalog.frameCount = SPRITES_TOTAL_FRAMES;
  catalog.anims = &sprites_anims[0][0];
  for (int i = 0; i < CHAR_COUNT; ++i) {
    catalog.chars[i] = sprites_chars[i];
  }
  catalog.paletteTable = sprites_palette;
}

static InfoTelemetry collectInfoTelemetry() {
  InfoTelemetry info{};
  info.fps = smoothedFps;
  info.drawMs = lastFrameDrawMs;
  info.freeHeap = ESP.getFreeHeap();
  info.displayW = (uint16_t)display.width();
  info.displayH = (uint16_t)display.height();
  info.rot = display.rotation();
  info.inv = display.inverted() ? 1 : 0;
  info.spiMhz = display.clockHz() / 1e6f;
  info.frames = SPRITES_TOTAL_FRAMES;
  info.bytes = SPRITES_TOTAL_BYTES;
  info.imuOnline = motionEngine.imuOnline();
  info.imuAddr = motionEngine.driver().i2cAddress();
  info.imuWho = motionEngine.driver().whoAmI();
  info.volPercent = audioMixer.volumePercent();
  info.muted = audioMixer.isMuted();
  info.scene = director.activeScene();
  info.skippedStrips = compositor.skippedStripsLastFrame();
  info.bigState = (uint8_t)director.actor(CHAR_BIG).currentState();
  info.chuState = (uint8_t)director.actor(CHAR_CHU).currentState();
  info.chibiState = (uint8_t)director.actor(CHAR_CHIBI).currentState();
  return info;
}

static ImuTelemetry collectImuTelemetry() {
  MotionState ms{};
  ImuRawSample raw{};
  motionEngine.getSnapshot(ms);
  motionEngine.getLastRaw(raw);
  ImuTelemetry imu{};
  imu.online = motionEngine.imuOnline();
  imu.addr = motionEngine.driver().i2cAddress();
  imu.who = motionEngine.driver().whoAmI();
  imu.err = motionEngine.driver().errorCount();
  imu.ax = raw.ax_g;
  imu.ay = raw.ay_g;
  imu.az = raw.az_g;
  imu.mag = ms.total_accel_g;
  imu.gx = raw.gx_dps;
  imu.gy = raw.gy_dps;
  imu.gz = raw.gz_dps;
  imu.pitch = ms.pitch_deg;
  imu.roll = ms.roll_deg;
  imu.tiltX = ms.tilt_x_norm;
  imu.tiltY = ms.tilt_y_norm;
  imu.energy = ms.shake_energy;
  imu.tempC = raw.temp_c;
  imu.upsideDown = ms.upside_down;
  imu.gesture = ms.gesture;
  return imu;
}

static void printInfoLine() {
  const InfoTelemetry info = collectInfoTelemetry();
  if (jsonTelemetryMode) {
    const ImuTelemetry imu = collectImuTelemetry();
    formatJsonTelemetry(telemetryBuf, sizeof(telemetryBuf), info, imu);
  } else {
    formatInfoLine(telemetryBuf, sizeof(telemetryBuf), info);
  }
  Serial.println(telemetryBuf);
}

static void printImuLine() {
  const ImuTelemetry imu = collectImuTelemetry();
  if (jsonTelemetryMode) {
    const InfoTelemetry info = collectInfoTelemetry();
    formatJsonTelemetry(telemetryBuf, sizeof(telemetryBuf), info, imu);
  } else {
    formatImuLine(telemetryBuf, sizeof(telemetryBuf), imu);
  }
  Serial.println(telemetryBuf);
}

// Serial CLI callback implementations
static void cbInfo(void *) { printInfoLine(); }
static void cbImu(void *) { printImuLine(); }

static void cbImuStream(void *, bool enable) {
  imuStreamEnabled = enable;
  Serial.printf("OK imu stream=%d\n", enable ? 1 : 0);
}

static void cbCalibrate(void *) {
  Serial.println("Calibrating MPU-6050 (keep steady)...");
  motionEngine.recalibrate();
  Serial.println("OK calibrated");
  audioMixer.play(SFX_BOOT_CHIME, 0.85f);
}

static void cbAxisMap(void *, int8_t sx, int8_t sy, int8_t sz, bool swapXY) {
  if (swapXY) {
    motionEngine.setAxisMap(swapXY, sx < 0, sy < 0, sz < 0);
  } else {
    motionEngine.setAxisMap(sx, sy, sz);
  }
  Serial.printf("OK axis sx=%d sy=%d sz=%d swapXY=%d\n", (int)sx, (int)sy, (int)sz, swapXY ? 1 : 0);
}

static void cbPlaySfx(void *, SfxId id) {
  bool ok = audioMixer.play(id, 1.0f);
  Serial.printf("OK sfx=%s played=%d vol=%d%%\n", sfxName(id), ok ? 1 : 0, audioMixer.volumePercent());
}

static void cbSfxSweep(void *) {
  sfxSweepActive = true;
  sfxSweepIdx = 0;
  sfxSweepNextMs = millis();
  Serial.printf("OK sfx sweep started (%u sounds)\n", (unsigned)kSweepCount);
}

static void cbVolume(void *, int pct) {
  audioMixer.setVolumePercent(pct);
  hud.showVolume(audioMixer.volumePercent(), 1.6f);
  audioMixer.play(SFX_TAP_BOING, 0.85f);
  Serial.printf("OK vol=%d%%\n", audioMixer.volumePercent());
}

static void cbMute(void *, bool mute) {
  audioMixer.setMuted(mute);
  hud.showVolume(mute ? 0 : audioMixer.volumePercent(), 1.4f);
  Serial.printf("OK mute=%d\n", mute ? 1 : 0);
}

static void cbGesture(void *, MotionGesture g, float intensity) {
  motionEngine.injectSyntheticGesture(g, intensity);
  Serial.printf("OK gesture=%s intensity=%.2f\n", gestureName(g), intensity);
}

static void cbScene(void *, TrioScene s) {
  director.triggerScene(s);
  Serial.printf("OK scene=%s\n", sceneName(s));
}

static void cbCharAnim(void *, CharId id, AnimSlot anim) {
  director.forceCharAnim(id, anim);
  Serial.printf("OK char=%u anim=%u\n", (unsigned)id, (unsigned)anim);
}

static void cbWeather(void *, WeatherMood w) {
  sceneBg.setMood(w);
  compositor.invalidateAllStrips();
  Serial.printf("OK weather=%u\n", (unsigned)w);
}

static void cbSpiMhz(void *, float mhz) {
  if (!isfinite(mhz)) return;
  if (mhz < 1.0f) mhz = 1.0f;
  if (mhz > 40.0f) mhz = 40.0f;
  display.setSpiHz((uint32_t)(mhz * 1000000.0f));
  compositor.invalidateAllStrips();
  Serial.printf("OK spi=%.1fMHz\n", display.clockHz() / 1e6f);
}

static void cbRotation(void *, uint8_t rot) {
  display.setRotation(rot);
  compositor.invalidateAllStrips();
  Serial.printf("OK rot=%u (%dx%d)\n", (unsigned)display.rotation(), display.width(), display.height());
}

static void cbInvert(void *, bool inv) {
  display.setInvert(inv);
  compositor.invalidateAllStrips();
  Serial.printf("OK inv=%d\n", display.inverted() ? 1 : 0);
}

static void cbHud(void *, bool enable) {
  hud.setEnabled(enable);
  compositor.invalidateAllStrips();
  Serial.printf("OK hud=%d\n", hud.enabled() ? 1 : 0);
}

static void cbColorTest(void *) {
  Serial.println("OK running color bar test");
  display.runColorBarTest();
  compositor.invalidateAllStrips();
}

static void cbHelp(void *) {
  Serial.print(consoleHelpText());
}

static void cbSensitivity(void *, SensitivityPreset preset) {
  motionEngine.setSensitivity(preset);
  hud.triggerBadge(sensitivityName(preset), 1.2f);
  audioMixer.play(SFX_CHU_CHIRP, 0.85f);
  Serial.printf("OK sens=%s\n", sensitivityName(preset));
}

static void cbMount(void *, MountPreset mount) {
  motionEngine.setMountPreset(mount);
  hud.triggerBadge(mountName(mount), 1.2f);
  Serial.printf("OK mount=%s\n", mountName(mount));
}

static void cbMelody(void *, MelodyId melody) {
  if (melody == MELODY_NONE) {
    audioMixer.stopMelody();
    Serial.println("OK melody=stop");
  } else {
    audioMixer.playMelody(melody, 0.45f);
    Serial.printf("OK melody=%u\n", (unsigned)melody);
  }
}

static void cbDemo(void *, bool enable) {
  if (enable) {
    demoSeq.start();
    hud.triggerBadge("DEMO!", 1.2f);
  } else {
    demoSeq.stop();
  }
  Serial.printf("OK demo=%d\n", enable ? 1 : 0);
}

static void cbEq(void *, bool enable) {
  audioMixer.setEqEnabled(enable);
  Serial.printf("OK eq=%d\n", enable ? 1 : 0);
}

static void cbDirty(void *, bool enable) {
  compositor.setDirtySkipping(enable);
  compositor.invalidateAllStrips();
  Serial.printf("OK dirty=%d\n", enable ? 1 : 0);
}

static void cbMetrics(void *) {
  MotionMetrics m{};
  motionEngine.getMetrics(m);
  Serial.printf(
      "METRICS peakG=%.2f peakGyro=%.1f gestures=%lu shakes=%lu taps=%lu "
      "flips=%lu tilts=%lu spins=%lu streak=%lu bestStreak=%lu activeMs=%lu\n",
      m.peakAccelG, m.peakGyroDps,
      (unsigned long)m.totalGestures,
      (unsigned long)m.shakeCount,
      (unsigned long)m.tapCount,
      (unsigned long)m.flipCount,
      (unsigned long)m.tiltCount,
      (unsigned long)m.spinCount,
      (unsigned long)m.shakeStreak,
      (unsigned long)m.longestStreak,
      (unsigned long)m.activeMs);
}

static void cbBond(void *) {
  const FriendshipSystem &f = director.friendship();
  Serial.printf(
      "BOND mood=%s level=%.1f excite=%.2f cozy=%.2f play=%.2f dizzy=%.2f combo=%u\n",
      f.moodLabel(), f.bondLevel(), f.excitement(), f.coziness(),
      f.playfulness(), f.dizzy(), (unsigned)f.comboStreak());
}

static void cbJsonMode(void *, bool enable) {
  jsonTelemetryMode = enable;
  Serial.printf("OK json=%d\n", enable ? 1 : 0);
}

static void cbSaveConfig(void *) {
  PersistedConfig cfg = defaultConfig();
  cfg.volPct = (int16_t)audioMixer.volumePercent();
  cfg.sensPreset = (uint8_t)motionEngine.sensitivity();
  cfg.mountPreset = (uint8_t)motionEngine.mountPreset();
  cfg.hudEnabled = hud.enabled() ? 1 : 0;
  cfg.spiMhz = (uint8_t)(display.clockHz() / 1000000UL);
  if (cfg.spiMhz != 8 && cfg.spiMhz != 16 && cfg.spiMhz != 27 && cfg.spiMhz != 40) {
    cfg.spiMhz = 27;
  }
  cfg.rotation = display.rotation();
  cfg.invert = display.inverted() ? 1 : 0;
  cfg.crc32 = computeConfigCrc(cfg);
  const bool ok = configStore.save(cfg);
  Serial.printf("OK save=%d vol=%d sens=%s mount=%s\n",
                ok ? 1 : 0, (int)cfg.volPct,
                sensitivityName(motionEngine.sensitivity()),
                mountName(motionEngine.mountPreset()));
}

static ConsoleCallbacks makeConsoleCallbacks() {
  ConsoleCallbacks cb{};
  cb.ctx = nullptr;
  cb.onInfo = cbInfo;
  cb.onImuSnapshot = cbImu;
  cb.onImuStream = cbImuStream;
  cb.onCalibrate = cbCalibrate;
  cb.onAxisMap = cbAxisMap;
  cb.onPlaySfx = cbPlaySfx;
  cb.onSfxSweep = cbSfxSweep;
  cb.onVolume = cbVolume;
  cb.onMute = cbMute;
  cb.onGesture = cbGesture;
  cb.onScene = cbScene;
  cb.onCharAnim = cbCharAnim;
  cb.onWeather = cbWeather;
  cb.onSpiMhz = cbSpiMhz;
  cb.onRotation = cbRotation;
  cb.onInvert = cbInvert;
  cb.onHud = cbHud;
  cb.onColorTest = cbColorTest;
  cb.onHelp = cbHelp;
  cb.onSensitivity = cbSensitivity;
  cb.onMount = cbMount;
  cb.onMelody = cbMelody;
  cb.onDemo = cbDemo;
  cb.onEq = cbEq;
  cb.onDirty = cbDirty;
  cb.onMetrics = cbMetrics;
  cb.onBond = cbBond;
  cb.onJsonMode = cbJsonMode;
  cb.onSaveConfig = cbSaveConfig;
  return cb;
}

static SerialConsole console(makeConsoleCallbacks());

static void pollSfxSweep(uint32_t nowMs) {
  if (!sfxSweepActive) return;
  if ((int32_t)(nowMs - sfxSweepNextMs) < 0) return;
  if (sfxSweepIdx < kSweepCount) {
    const SfxId id = kSweepList[sfxSweepIdx++];
    audioMixer.play(id, 1.0f);
    hud.triggerBadge(sfxName(id), 0.45f);
    Serial.printf("SFX_SWEEP %u/%u: %s\n", (unsigned)sfxSweepIdx, (unsigned)kSweepCount, sfxName(id));
    sfxSweepNextMs = nowMs + 420;
  } else {
    sfxSweepActive = false;
    Serial.println("OK sfx sweep complete");
  }
}

static void pollBootButton(uint32_t nowMs) {
  const bool raw = (digitalRead(BOOT_BTN_PIN) == LOW);
  if (raw != bootLastRaw) {
    bootLastRaw = raw;
    bootChangeMs = nowMs;
  }
  if ((nowMs - bootChangeMs) >= 35 && raw != bootStable) {
    bootStable = raw;
    if (bootStable) {
      bootDownMs = nowMs;
      bootHoldFired = false;
    } else if (!bootHoldFired) {
      static constexpr TrioScene kShowcase[] = {
        SCENE_SEED_DANCE,
        SCENE_UMBRELLA_RAIN,
        SCENE_BELLY_BOUNCE,
        SCENE_PEEKABOO_CHAIN,
        SCENE_BALL_PASS,
        SCENE_EARTHQUAKE,
        SCENE_PARADE,
      };
      const TrioScene nextScene = kShowcase[bootSceneCycle % 7];
      bootSceneCycle++;
      director.triggerScene(nextScene);
      Serial.printf("BOOT_PRESS -> scene=%s\n", sceneName(nextScene));
    }
  }
  if (bootStable && !bootHoldFired && (nowMs - bootDownMs) >= 700) {
    bootHoldFired = true;
    bootVolIdx = (uint8_t)((bootVolIdx + 1) % (sizeof(kVolSteps) / sizeof(kVolSteps[0])));
    audioMixer.setMuted(false);
    audioMixer.setVolumePercent(kVolSteps[bootVolIdx]);
    hud.showVolume(audioMixer.volumePercent(), 1.8f);
    audioMixer.play(SFX_BOOT_CHIME, 0.9f);
    Serial.printf("BOOT_HOLD -> vol=%d%%\n", audioMixer.volumePercent());
  }
}

static void applyDirectorFx(const DirectorOutputs &out, const MotionState &ms,
                            const ActorRenderState *actors, float dtSec) {
  for (uint8_t i = 0; i < out.sfxCount; ++i) {
    const float pitch = (out.sfxPitch[i] > 0.1f) ? out.sfxPitch[i] : 1.0f;
    audioMixer.play(out.sfxQueue[i], 1.0f, pitch);
  }
  if (out.melodyCue != MELODY_NONE && !audioMixer.melodyPlaying()) {
    audioMixer.playMelody(out.melodyCue, 0.42f);
  }

  dayCycle.update(dtSec);
  sceneBg.setMood(out.weather);
  sceneBg.setTiltX(ms.tilt_x_norm);
  sceneBg.update(dtSec);

  if (out.screenShakeMag > 0.01f) {
    compositor.addShake(out.screenShakeMag);
  }
  compositor.updateShake(dtSec);

  // Trigger expressive emotion bubbles above Big, Chu, and Chibi
  for (int i = 0; i < CHAR_COUNT; ++i) {
    if (out.emoteCue[i] != EMOTE_NONE) {
      emotionBubbles.trigger((CharId)i, out.emoteCue[i], 1.35f);
    }
  }
  emotionBubbles.update(dtSec);

  if (out.flashFx) {
    transitionFx.pulseFlash(0.8f);
  }
  transitionFx.update(dtSec, ms, out.activeScene);

  groundProps.update(dtSec, ms.tilt_x_norm, out.activeScene, actors);
  if (out.screenShakeMag > 0.25f || out.acornBurst ||
      ms.gesture == GESTURE_TAP || ms.gesture == GESTURE_DOUBLE_TAP ||
      ms.gesture == GESTURE_SHAKE_MILD || ms.gesture == GESTURE_SHAKE_HARD) {
    sootSprites.scatter(0.65f + ms.shake_energy * 0.6f, ms.tilt_x_norm, fxRng);
  }
  sootSprites.update(dtSec, ms.tilt_x_norm, ms.upside_down, fxRng);

  const ActorRenderState &big = actors[CHAR_BIG];
  const ActorRenderState &chu = actors[CHAR_CHU];
  const ActorRenderState &chibi = actors[CHAR_CHIBI];

  if (out.leafBurst) {
    particles.spawnBurst(PARTICLE_LEAF, big.x, 70.0f, 7, fxRng);
  }
  if (out.acornBurst) {
    particles.spawnBurst(PARTICLE_ACORN, chibi.x, chibi.y - 38.0f, 5, fxRng);
  }
  if (out.sparkleBurst) {
    particles.spawnBurst(PARTICLE_SPARKLE, big.x, big.y - 68.0f, 6, fxRng);
    particles.spawnBurst(PARTICLE_SPARKLE, chu.x, chu.y - 45.0f, 4, fxRng);
  }
  if (out.noteBurst) {
    particles.spawnBurst(PARTICLE_NOTE, chu.x, chu.y - 62.0f, 4, fxRng);
  }
  if (out.puffChar >= 0 && out.puffChar < CHAR_COUNT) {
    const ActorRenderState &p = actors[(int)out.puffChar];
    particles.spawnBurst(PARTICLE_PUFF, p.x, p.y - 4.0f, 5, fxRng);
  }

  if (out.rainActive) {
    rainSpawnAccum += dtSec * 24.0f;
    const int n = (int)rainSpawnAccum;
    if (n > 0) {
      rainSpawnAccum -= (float)n;
      particles.spawnRain(n > 4 ? 4 : n, fxRng);
    }
  } else {
    rainSpawnAccum = 0.0f;
  }

  if (out.zzzActive) {
    zzzSpawnAccum += dtSec * 1.4f;
    if (zzzSpawnAccum >= 1.0f) {
      zzzSpawnAccum -= 1.0f;
      particles.spawnBurst(PARTICLE_ZZZ, big.x + 14.0f, big.y - 82.0f, 1, fxRng);
    }
  } else {
    zzzSpawnAccum = 0.0f;
  }

  particles.update(dtSec, ms.tilt_x_norm * 1.2f, ms.upside_down ? -0.6f : 1.0f);

  if (out.bannerText && out.bannerText[0] != '\0') {
    hud.triggerBadge(out.bannerText, 1.1f);
  } else {
    hud.setBadge(HudOverlay::badgeForScene(out.activeScene));
  }
  hud.setTilt(ms.tilt_x_norm, ms.tilt_y_norm);
  hud.setShakeEnergy(ms.shake_energy);
  hud.setAudioActive(audioMixer.isPlaying(), audioMixer.peakLevel());
  hud.setDemoActive(demoSeq.isActive());
  hud.setFps(smoothedFps);
  hud.update(dtSec);
}

void setup() {
  console.begin(115200);
  delay(250);

  PersistedConfig savedCfg = defaultConfig();
  const bool loadedNvs = configStore.load(savedCfg);

  Serial.println();
  Serial.println("=== EvaPulse TotoroBuddy (LinkClick Trio + MPU-6050 + MAX98357A) ===");
  Serial.printf("Display: ST7789V 320x240 | CS=%d DC=%d RST=%d MOSI=%d SCLK=%d @ %.1f MHz\n",
                TFT_CS, TFT_DC, TFT_RST, TFT_MOSI, TFT_SCLK, (float)savedCfg.spiMhz);
  Serial.printf("Audio:   MAX98357A I2S   | BCLK=%d LRC=%d DIN=%d @ %lu Hz (vol=%d%% eq=ON)\n",
                I2S_BCLK, I2S_LRC, I2S_DIN, (unsigned long)AUDIO_SAMPLE_HZ, (int)savedCfg.volPct);
  Serial.printf("Motion:  MPU-6050 I2C    | SDA=%d SCL=%d @ %lu Hz (sens=%s mount=%s)\n",
                MPU_SDA_PIN, MPU_SCL_PIN, (unsigned long)MPU_I2C_HZ,
                sensitivityName((SensitivityPreset)savedCfg.sensPreset),
                mountName((MountPreset)savedCfg.mountPreset));
  Serial.printf("Sprites: %u LinkClick cel frames (%lu bytes, %u palette entries) | NVS=%s\n",
                (unsigned)SPRITES_TOTAL_FRAMES, (unsigned long)SPRITES_TOTAL_BYTES,
                (unsigned)SPRITES_PALETTE_TOTAL, loadedNvs ? "LOADED" : "DEFAULT");

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bootLastRaw = (digitalRead(BOOT_BTN_PIN) == LOW);
  bootStable = bootLastRaw;
  bootChangeMs = millis();

  buildSpriteCatalog();
  display.begin((uint32_t)savedCfg.spiMhz * 1000000UL);
  display.setRotation(savedCfg.rotation);
  display.setInvert(savedCfg.invert != 0);
  compositor.attachWorldLayers(&groundProps, &emotionBubbles, &transitionFx);
  compositor.attachSootSprites(&sootSprites);
  compositor.setDirtySkipping(true);
  compositor.beginAsyncPipeline();

  const bool imuOk = motionEngine.begin();
  motionEngine.setSensitivity((SensitivityPreset)savedCfg.sensPreset);
  motionEngine.setMountPreset((MountPreset)savedCfg.mountPreset);
  Serial.printf("MPU-6050 init: %s (addr=0x%02X who=0x%02X, SPI-quiet Core-1 polling)\n",
                imuOk ? "ONLINE" : "OFFLINE",
                (unsigned)motionEngine.driver().i2cAddress(),
                (unsigned)motionEngine.driver().whoAmI());

  const bool audioOk = audioMixer.begin((int)savedCfg.volPct);
  const bool audioTaskOk = audioMixer.startTask();
  Serial.printf("MAX98357A init: %s (task=%s stackHW=%lu B)\n",
                audioOk ? "OK" : "FAILED",
                audioTaskOk ? "OK" : "FAIL",
                (unsigned long)audioMixer.stackHighWaterBytes());

  director.init(sprites_chars, sprites_anims, (uint64_t)esp_random() ^ 0x544F544F524FULL);
  hud.setEnabled(savedCfg.hudEnabled != 0);
  hud.triggerBadge("TOTORO!", 1.8f);
  hud.showVolume(audioMixer.volumePercent(), 1.8f);

  // Immediate audible boot verification on the loud speaker!
  audioMixer.play(SFX_BOOT_CHIME, 1.0f);

  printInfoLine();
  printImuLine();
  Serial.println("Ready! Tilt, shake, tap, flip, or spin the ESP32. Type 'help' for Serial commands.");

  lastLoopUs = micros();
}

void loop() {
  const uint32_t nowUs = micros();
  const uint32_t nowMs = millis();
  const float rawDtSec = (float)(nowUs - lastLoopUs) * 1e-6f;
  lastLoopUs = nowUs;
  float dtSec = rawDtSec;
  if (dtSec < 0.001f) dtSec = 0.001f;
  if (dtSec > 0.08f) dtSec = 0.08f;

  console.poll();
  pollBootButton(nowMs);
  pollSfxSweep(nowMs);

  // Optional hands-free showcase demo mode
  if (demoSeq.isActive()) {
    DemoStep step{};
    if (demoSeq.update(dtSec, step)) {
      if (step.injectGesture && step.gesture != GESTURE_NONE) {
        motionEngine.injectSyntheticGesture(step.gesture, step.gestureIntensity);
      } else {
        director.triggerScene(step.scene);
      }
      if (step.playSfx && step.sfx != SFX_NONE) {
        audioMixer.play(step.sfx, 1.0f);
      }
      hud.triggerBadge(step.title, 1.4f);
      Serial.printf("DEMO %u/%u: %s\n", (unsigned)(step.actIndex + 1),
                    (unsigned)step.actCount, step.title);
    }
  }

  // Inter-frame SPI-quiet MPU-6050 poll (zero GPIO 23 SPI -> GPIO 22 I2C crosstalk!)
  motionEngine.pollQuiet();

  MotionState ms{};
  motionEngine.getSnapshot(ms);

  DirectorOutputs out{};
  director.tick(dtSec, ms, out);

  ActorRenderState actors[CHAR_COUNT] = {
    director.renderState(CHAR_BIG),
    director.renderState(CHAR_CHU),
    director.renderState(CHAR_CHIBI),
  };

  applyDirectorFx(out, ms, actors, dtSec);

  if (ms.gesture != GESTURE_NONE && ms.gesture_seq != lastLoggedGestureSeq) {
    lastLoggedGestureSeq = ms.gesture_seq;
    Serial.printf("MOTION gesture=%s intensity=%.2f scene=%s sfx=%s\n",
                  gestureName(ms.gesture), ms.gesture_intensity,
                  sceneName(out.activeScene),
                  out.sfxCount > 0 ? sfxName(out.sfxQueue[0]) : "none");
  } else if (out.activeScene != lastLoggedScene) {
    lastLoggedScene = out.activeScene;
    Serial.printf("SCENE active=%s sfx=%s\n",
                  sceneName(out.activeScene),
                  out.sfxCount > 0 ? sfxName(out.sfxQueue[0]) : "none");
  }

  if (imuStreamEnabled && (nowMs - lastImuStreamMs) >= 120) {
    lastImuStreamMs = nowMs;
    printImuLine();
  }

  const uint32_t t0 = millis();
  compositor.presentFrame(display, sceneBg, particles, hud, actors, CHAR_COUNT, &catalog);
  lastFrameDrawMs = millis() - t0;

  const float safeFpsDt = (rawDtSec >= 0.005f) ? rawDtSec : 0.005f;
  const float instFps = 1.0f / safeFpsDt;
  smoothedFps = smoothedFps * 0.85f + instFps * 0.15f;
  frameCounter++;
}
