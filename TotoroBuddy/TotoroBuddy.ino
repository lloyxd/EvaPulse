/*
  EvaPulse TotoroBuddy — Interactive LinkClick Studio Ghibli Cel Trio
  Target: ESP32 DevKit V1 + 2.0" ST7789V (320x240) + MAX98357A I2S Amp + MPU-6050 IMU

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
#include "audio/audio_mixer.h"
#include "gfx/scene_bg.h"
#include "gfx/particles.h"
#include "gfx/hud_overlay.h"
#include "gfx/strip_compositor.h"
#include "sim/interaction_director.h"
#include "cli/serial_console.h"

using namespace totoro;

static DisplayDriver display;
static MotionEngine motionEngine;
static AudioMixer audioMixer;
static InteractionDirector director;
static SceneBackground sceneBg;
static ParticleSystem particles;
static HudOverlay hud;
static StripCompositor compositor;
static SpriteCatalog catalog;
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
static uint32_t lastImuStreamMs = 0;
static uint32_t lastLoopUs = 0;
static float smoothedFps = 22.0f;
static uint32_t lastFrameDrawMs = 0;
static uint32_t frameCounter = 0;
static uint32_t lastLoggedGestureSeq = 0;
static TrioScene lastLoggedScene = SCENE_FREE_ROAM;
static float rainSpawnAccum = 0.0f;
static float zzzSpawnAccum = 0.0f;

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
  catalog.frames = sprites_frames;
  catalog.frameCount = SPRITES_TOTAL_FRAMES;
  catalog.anims = &sprites_anims[0][0];
  for (int i = 0; i < CHAR_COUNT; ++i) {
    catalog.chars[i] = sprites_chars[i];
  }
  catalog.paletteTable = sprites_palette;
}

static void printInfoLine() {
  MotionState ms{};
  motionEngine.getSnapshot(ms);
  Serial.printf(
      "INFO fps=%.1f drawMs=%lu freeHeap=%lu display=%dx%d rot=%u inv=%d spi=%.1fMHz "
      "frames=%u bytes=%lu imu=%s addr=0x%02X who=0x%02X vol=%d%% mute=%d scene=%s "
      "big=%u chu=%u chibi=%u\n",
      smoothedFps,
      (unsigned long)lastFrameDrawMs,
      (unsigned long)ESP.getFreeHeap(),
      display.width(),
      display.height(),
      (unsigned)display.rotation(),
      display.inverted() ? 1 : 0,
      display.clockHz() / 1e6f,
      (unsigned)SPRITES_TOTAL_FRAMES,
      (unsigned long)SPRITES_TOTAL_BYTES,
      motionEngine.imuOnline() ? "ONLINE" : "OFFLINE",
      (unsigned)motionEngine.driver().i2cAddress(),
      (unsigned)motionEngine.driver().whoAmI(),
      audioMixer.volumePercent(),
      audioMixer.isMuted() ? 1 : 0,
      sceneName(director.activeScene()),
      (unsigned)director.actor(CHAR_BIG).currentState(),
      (unsigned)director.actor(CHAR_CHU).currentState(),
      (unsigned)director.actor(CHAR_CHIBI).currentState());
}

static void printImuLine() {
  MotionState ms{};
  ImuRawSample raw{};
  motionEngine.getSnapshot(ms);
  motionEngine.getLastRaw(raw);
  Serial.printf(
      "IMU online=%d addr=0x%02X who=0x%02X err=%lu "
      "ax=%.3f ay=%.3f az=%.3f |a|=%.3fg gx=%.1f gy=%.1f gz=%.1f "
      "pitch=%.1f roll=%.1f tilt=(%.2f,%.2f) energy=%.2f temp=%.1fC "
      "upside=%d gesture=%s\n",
      motionEngine.imuOnline() ? 1 : 0,
      (unsigned)motionEngine.driver().i2cAddress(),
      (unsigned)motionEngine.driver().whoAmI(),
      (unsigned long)motionEngine.driver().errorCount(),
      raw.ax_g, raw.ay_g, raw.az_g,
      ms.total_accel_g,
      raw.gx_dps, raw.gy_dps, raw.gz_dps,
      ms.pitch_deg, ms.roll_deg,
      ms.tilt_x_norm, ms.tilt_y_norm,
      ms.shake_energy,
      raw.temp_c,
      ms.upside_down ? 1 : 0,
      gestureName(ms.gesture));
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
  audioMixer.play(SFX_BOOT_CHIME, 0.8f);
}

static void cbAxisMap(void *, int8_t sx, int8_t sy, int8_t sz, bool swapXY) {
  motionEngine.setAxisMap(swapXY, sx < 0, sy < 0, sz < 0);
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
  Serial.printf("OK weather=%u\n", (unsigned)w);
}

static void cbSpiMhz(void *, float mhz) {
  if (mhz < 1.0f) mhz = 1.0f;
  if (mhz > 40.0f) mhz = 40.0f;
  display.setSpiHz((uint32_t)(mhz * 1000000.0f));
  Serial.printf("OK spi=%.1fMHz\n", display.clockHz() / 1e6f);
}

static void cbRotation(void *, uint8_t rot) {
  display.setRotation(rot);
  Serial.printf("OK rot=%u (%dx%d)\n", (unsigned)display.rotation(), display.width(), display.height());
}

static void cbInvert(void *, bool inv) {
  display.setInvert(inv);
  Serial.printf("OK inv=%d\n", display.inverted() ? 1 : 0);
}

static void cbHud(void *, bool enable) {
  hud.setEnabled(enable);
  Serial.printf("OK hud=%d\n", hud.enabled() ? 1 : 0);
}

static void cbColorTest(void *) {
  Serial.println("OK running color bar test");
  display.runColorBarTest();
}

static void cbHelp(void *) {
  Serial.print(consoleHelpText());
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
      // Short press: cycle showcase interactive scenes + audible verification!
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

static void applyDirectorFx(const DirectorOutputs &out, const MotionState &ms, float dtSec) {
  for (uint8_t i = 0; i < out.sfxCount; ++i) {
    const float pitch = (out.sfxPitch[i] > 0.1f) ? out.sfxPitch[i] : 1.0f;
    audioMixer.play(out.sfxQueue[i], 1.0f, pitch);
  }

  sceneBg.setMood(out.weather);
  sceneBg.setTiltX(ms.tilt_x_norm);
  sceneBg.update(dtSec);

  if (out.screenShakeMag > 0.01f) {
    compositor.addShake(out.screenShakeMag);
  }
  compositor.updateShake(dtSec);

  const ActorRenderState &big = director.renderState(CHAR_BIG);
  const ActorRenderState &chu = director.renderState(CHAR_CHU);
  const ActorRenderState &chibi = director.renderState(CHAR_CHIBI);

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
    const ActorRenderState &p = director.renderState((CharId)out.puffChar);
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
  hud.setFps(smoothedFps);
  hud.update(dtSec);
}

void setup() {
  console.begin(115200);
  delay(250);

  Serial.println();
  Serial.println("=== EvaPulse TotoroBuddy (LinkClick Trio + MPU-6050 + MAX98357A) ===");
  Serial.printf("Display: ST7789V 320x240 | CS=%d DC=%d RST=%d MOSI=%d SCLK=%d @ %.1f MHz\n",
                TFT_CS, TFT_DC, TFT_RST, TFT_MOSI, TFT_SCLK, TFT_SPI_HZ / 1e6f);
  Serial.printf("Audio:   MAX98357A I2S   | BCLK=%d LRC=%d DIN=%d @ %lu Hz (vol=%d%%)\n",
                I2S_BCLK, I2S_LRC, I2S_DIN, (unsigned long)AUDIO_SAMPLE_HZ, AUDIO_INIT_VOL);
  Serial.printf("Motion:  MPU-6050 I2C    | SDA=%d SCL=%d @ %lu Hz\n",
                MPU_SDA_PIN, MPU_SCL_PIN, (unsigned long)MPU_I2C_HZ);
  Serial.printf("Sprites: %u LinkClick cel frames (%lu bytes, %u palette entries)\n",
                (unsigned)SPRITES_TOTAL_FRAMES, (unsigned long)SPRITES_TOTAL_BYTES,
                (unsigned)SPRITES_PALETTE_TOTAL);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bootLastRaw = (digitalRead(BOOT_BTN_PIN) == LOW);
  bootStable = bootLastRaw;
  bootChangeMs = millis();

  buildSpriteCatalog();
  display.begin(TFT_SPI_HZ);
  compositor.beginAsyncPipeline();

  const bool imuOk = motionEngine.begin();
  Serial.printf("MPU-6050 init: %s (addr=0x%02X who=0x%02X)\n",
                imuOk ? "ONLINE" : "OFFLINE",
                (unsigned)motionEngine.driver().i2cAddress(),
                (unsigned)motionEngine.driver().whoAmI());
  motionEngine.startTask();

  const bool audioOk = audioMixer.begin(AUDIO_INIT_VOL);
  Serial.printf("MAX98357A init: %s\n", audioOk ? "OK" : "FAILED");
  audioMixer.startTask();

  director.init(sprites_chars, sprites_anims, (uint64_t)esp_random() ^ 0x544F544F524FULL);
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

  MotionState ms{};
  motionEngine.getSnapshot(ms);

  DirectorOutputs out{};
  director.tick(dtSec, ms, out);
  applyDirectorFx(out, ms, dtSec);

  // Log real motion & scene transitions for instant Serial verification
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

  ActorRenderState actors[CHAR_COUNT] = {
    director.renderState(CHAR_BIG),
    director.renderState(CHAR_CHU),
    director.renderState(CHAR_CHIBI),
  };

  const uint32_t t0 = millis();
  compositor.presentFrame(display, sceneBg, particles, hud, actors, CHAR_COUNT, &catalog);
  lastFrameDrawMs = millis() - t0;

  const float instFps = (rawDtSec > 0.001f) ? (1.0f / rawDtSec) : 30.0f;
  smoothedFps = smoothedFps * 0.85f + instFps * 0.15f;
  frameCounter++;
}
