/*
  EvaPulse RoboEyesBuddy — FluxGarage RoboEyes-inspired Animated Eyes
  Reacts live to MPU-6050/6500 movements: picked up, put down, tilted,
  tapped, double-tapped, shaken, spun, rocked, flipped, and resting.
  Plays expressive robot vocalizations on the MAX98357A loudspeaker.

  ARDUINO IDE / CLI SETTINGS:
    Board:            ESP32 Dev Module
    Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)
    FQBN:             esp32:esp32:esp32:PartitionScheme=huge_app

  Verified Wiring (ESP32 DevKit V1):
    Display (ST7789V 2.0"): CS=5, DC=2, RST=4, MOSI=23, SCLK=18, VCC=VIN(5V)
    Audio   (MAX98357A):    BCLK=26, LRC=27, DIN=25, VIN=5V
    Motion  (MPU-6050):     SDA=21, SCL=22, VCC=3V3 (or VIN 5V), AD0=GND (0x68)
    Button  (BOOT):         GPIO 0 (short press = cycle color theme + laugh, hold = toggle cyclops)
*/

#include <Arduino.h>
#include "board_pins.h"
#include "eyes_types.h"
#include "display_driver.h"
#include "eyes/robo_eyes_engine.h"
#include "gfx/eyes_renderer.h"
#include "motion/motion_engine.h"
#include "audio/robo_audio.h"
#include "sim/eyes_behavior.h"
#include "cli/robo_cli.h"

using namespace roboeyes;

static DisplayDriver display;
static RoboEyesEngine eyes;
static EyesRenderer renderer;
static MotionEngine motion;
static RoboAudio audio;
static EyesBehaviorBrain brain;
static RoboSerialConsole console;

// Live settings & telemetry
static bool hudEnabled = true;
static bool imuStream = false;
static bool cyclopsOn = false;
static EyeTheme currentTheme = THEME_CYAN_NEON;
static uint32_t lastImuStreamMs = 0;
static uint32_t lastLoopUs = 0;
static float smoothedFps = 35.0f;
static uint32_t lastDrawMs = 0;
static uint32_t lastLoggedEvtSeq = 0;
static EyeMood lastLoggedMood = MOOD_DEFAULT;

// Non-blocking speaker sweep (`sfx all`)
static bool sfxSweepActive = false;
static uint8_t sfxSweepIdx = 0;
static uint32_t sfxSweepNextMs = 0;
static constexpr RoboSfx kSweepSfx[] = {
  SFX_BOOT, SFX_PICKUP, SFX_PUTDOWN, SFX_TAP_BOOP, SFX_HAPPY_GIGGLE,
  SFX_CONFUSED_WARBLE, SFX_DIZZY_SWIRL, SFX_ANGRY_GRUMBLE,
  SFX_SCARED_TRILL, SFX_LOVE_PURR, SFX_SLEEP_SIGH, SFX_FREEFALL_WHEE
};
static constexpr uint8_t kSweepCount = (uint8_t)(sizeof(kSweepSfx) / sizeof(kSweepSfx[0]));

// BOOT button debounce (short press = cycle theme + happy laugh, hold = toggle cyclops)
static bool bootLastRaw = false;
static bool bootStable = false;
static bool bootHoldFired = false;
static uint32_t bootChangeMs = 0;
static uint32_t bootDownMs = 0;

static void printInfo() {
  Serial.printf(
      "INFO fps=%.1f drawMs=%lu freeHeap=%lu display=%dx%d rot=%u inv=%d spi=%.1fMHz "
      "skippedStrips=%d mood=%s theme=%s cyclops=%d imu=%s addr=0x%02X who=0x%02X "
      "vol=%u%% mute=%d held=%d\n",
      smoothedFps,
      (unsigned long)lastDrawMs,
      (unsigned long)ESP.getFreeHeap(),
      display.width(),
      display.height(),
      (unsigned)display.rotation(),
      display.inverted() ? 1 : 0,
      display.clockHz() / 1e6f,
      renderer.skippedStripsLastFrame(),
      moodName(brain.currentMood()),
      themeName(currentTheme),
      cyclopsOn ? 1 : 0,
      motion.driver().isOnline() ? "ONLINE" : "OFFLINE",
      (unsigned)motion.driver().i2cAddress(),
      (unsigned)motion.driver().whoAmI(),
      (unsigned)audio.volumePercent(),
      audio.isMuted() ? 1 : 0,
      motion.state().hand_held ? 1 : 0);
}

static void printImu() {
  const ImuMotionState &ms = motion.state();
  const ImuRawSample &raw = motion.lastRaw();
  Serial.printf(
      "IMU online=%d addr=0x%02X who=0x%02X err=%lu "
      "ax=%.3f ay=%.3f az=%.3f |a|=%.3fg gx=%.1f gy=%.1f gz=%.1f "
      "pitch=%.1f roll=%.1f tilt=(%.2f,%.2f) energy=%.2f temp=%.1fC "
      "held=%d upside=%d event=%s\n",
      motion.driver().isOnline() ? 1 : 0,
      (unsigned)motion.driver().i2cAddress(),
      (unsigned)motion.driver().whoAmI(),
      (unsigned long)motion.driver().errorCount(),
      raw.ax_g, raw.ay_g, raw.az_g,
      ms.total_accel_g,
      raw.gx_dps, raw.gy_dps, raw.gz_dps,
      ms.pitch_deg, ms.roll_deg,
      ms.tilt_x_norm, ms.tilt_y_norm,
      ms.shake_energy,
      raw.temp_c,
      ms.hand_held ? 1 : 0,
      ms.upside_down ? 1 : 0,
      eventName(ms.event));
}

static void applyBehaviorToEyes(const BehaviorCommands &cmd) {
  eyes.setMood(cmd.targetMood);
  eyes.setCuriosity(cmd.curiosity);
  eyes.setSweat(cmd.sweat);
  eyes.setHFlicker(cmd.hFlicker, cmd.hFlickerAmp);
  eyes.setVFlicker(cmd.vFlicker, cmd.vFlickerAmp);
  eyes.setIdleMode(cmd.idleAuto, 2.4f, 2.0f);
  eyes.setInertiaOffset(cmd.inertiaX, cmd.inertiaY);
  if (cmd.useAnalogGaze) {
    eyes.setAnalogGaze(cmd.gazeX, cmd.gazeY);
  }
  switch (cmd.anim) {
    case BehaviorCommands::ANIM_BLINK:    eyes.blink(); break;
    case BehaviorCommands::ANIM_WINK_L:   eyes.wink(true); break;
    case BehaviorCommands::ANIM_WINK_R:   eyes.wink(false); break;
    case BehaviorCommands::ANIM_LAUGH:    eyes.animLaugh(); break;
    case BehaviorCommands::ANIM_CONFUSED: eyes.animConfused(); break;
    case BehaviorCommands::ANIM_DIZZY:    eyes.animDizzy(); break;
    case BehaviorCommands::ANIM_STARTLED: eyes.animStartled(); break;
    default: break;
  }
  if (cmd.sfx != SFX_NONE) {
    audio.play(cmd.sfx, 1.0f, cmd.sfxPitch);
  }
}

// CLI callbacks
static void cbWrite(void *, const char *text) { Serial.print(text); }
static void cbHelp(void *) {
  Serial.println(
      "RoboEyesBuddy CLI (115200): help | info | imu | imu stream <0|1> | cal\n"
      "  mood <default|happy|angry|tired|surprised|love|dizzy|scared|curious|sleepy>\n"
      "  anim <blink|wink|laugh|confused|dizzy|startled> | pos <c|n|ne|e|se|s|sw|w|nw>\n"
      "  theme <cyan|emerald|amber|sakura|violet|white> | cyclops <0|1> | sweat <0|1> | curious <0|1>\n"
      "  event <pickup|putdown|shake|hard|tap|dtap|left|right|flip|spin|freefall|rock|sleep>\n"
      "  sfx <name|all> | vol <0..100> | mute <0|1> | hud <0|1> | spi <MHz> | rot <0..3> | inv <0|1>");
}
static void cbInfo(void *) { printInfo(); }
static void cbImu(void *) { printImu(); }
static void cbImuStream(void *, int on) {
  imuStream = (on != 0);
  Serial.printf("OK imu stream=%d\n", imuStream ? 1 : 0);
}
static void cbCal(void *) {
  Serial.println("Calibrating MPU-6050...");
  motion.recalibrate();
  audio.play(SFX_BOOT, 0.85f);
  Serial.println("OK calibrated");
}
static void cbMood(void *, EyeMood m) {
  brain.setManualMood(m, 6.0f);
  eyes.setMood(m);
  Serial.printf("OK mood=%s\n", moodName(m));
}
static void cbAnim(void *, CliAnim a) {
  switch (a) {
    case CLI_ANIM_BLINK:    eyes.blink(); break;
    case CLI_ANIM_WINK_L:   eyes.wink(true); break;
    case CLI_ANIM_WINK_R:   eyes.wink(false); break;
    case CLI_ANIM_LAUGH:    eyes.animLaugh(); audio.play(SFX_HAPPY_GIGGLE, 1.0f); break;
    case CLI_ANIM_CONFUSED: eyes.animConfused(); audio.play(SFX_CONFUSED_WARBLE, 1.0f); break;
    case CLI_ANIM_DIZZY:    eyes.animDizzy(); audio.play(SFX_DIZZY_SWIRL, 1.0f); break;
    case CLI_ANIM_STARTLED: eyes.animStartled(); audio.play(SFX_PICKUP, 1.0f); break;
  }
  Serial.printf("OK anim=%u\n", (unsigned)a);
}
static void cbPos(void *, GazePos p) {
  eyes.setPosition(p);
  Serial.printf("OK pos=%u\n", (unsigned)p);
}
static void cbTheme(void *, EyeTheme t) {
  currentTheme = t;
  eyes.setTheme(t);
  renderer.invalidateAll();
  Serial.printf("OK theme=%s\n", themeName(t));
}
static void cbCyclops(void *, int on) {
  cyclopsOn = (on != 0);
  eyes.setCyclops(cyclopsOn);
  renderer.invalidateAll();
  Serial.printf("OK cyclops=%d\n", cyclopsOn ? 1 : 0);
}
static void cbSweat(void *, int on) {
  eyes.setSweat(on != 0);
  Serial.printf("OK sweat=%d\n", on ? 1 : 0);
}
static void cbCurious(void *, int on) {
  eyes.setCuriosity(on != 0);
  Serial.printf("OK curious=%d\n", on ? 1 : 0);
}
static void cbEvent(void *, MotionEvent e) {
  motion.injectEvent(e, 1.0f);
  lastLoggedEvtSeq = motion.state().event_seq;
  BehaviorCommands cmd = brain.tick(motion.state(), 0.016f);
  applyBehaviorToEyes(cmd);
  Serial.printf("EVENT name=%s mood=%s sfx=%s banner=%s\n",
                eventName(e), moodName(cmd.targetMood),
                sfxName(cmd.sfx), cmd.statusBanner ? cmd.statusBanner : "");
}
static void cbSfx(void *, RoboSfx id, int playAll) {
  if (playAll) {
    sfxSweepActive = true;
    sfxSweepIdx = 0;
    sfxSweepNextMs = millis();
    Serial.printf("OK sfx sweep started (%u voices)\n", (unsigned)kSweepCount);
  } else {
    const bool ok = audio.play(id, 1.0f);
    Serial.printf("OK sfx=%s played=%d vol=%u%%\n",
                  sfxName(id), ok ? 1 : 0, (unsigned)audio.volumePercent());
  }
}
static void cbVol(void *, int pct) {
  audio.setVolumePercent((uint8_t)pct);
  audio.play(SFX_TAP_BOOP, 0.9f);
  Serial.printf("OK vol=%u%%\n", (unsigned)audio.volumePercent());
}
static void cbMute(void *, int on) {
  audio.setMuted(on != 0);
  Serial.printf("OK mute=%d\n", audio.isMuted() ? 1 : 0);
}
static void cbHud(void *, int on) {
  hudEnabled = (on != 0);
  renderer.setHudEnabled(hudEnabled);
  renderer.invalidateAll();
  Serial.printf("OK hud=%d\n", hudEnabled ? 1 : 0);
}
static void cbSpi(void *, float mhz) {
  if (!isfinite(mhz)) return;
  if (mhz < 1.0f) mhz = 1.0f;
  if (mhz > 40.0f) mhz = 40.0f;
  display.setSpiHz((uint32_t)(mhz * 1000000.0f));
  renderer.invalidateAll();
  Serial.printf("OK spi=%.1fMHz\n", display.clockHz() / 1e6f);
}
static void cbRot(void *, int rot) {
  display.setRotation((uint8_t)rot);
  renderer.invalidateAll();
  Serial.printf("OK rot=%u (%dx%d)\n", (unsigned)display.rotation(), display.width(), display.height());
}
static void cbInv(void *, int on) {
  display.setInvert(on != 0);
  renderer.invalidateAll();
  Serial.printf("OK inv=%d\n", display.inverted() ? 1 : 0);
}

static void pollSfxSweep(uint32_t nowMs) {
  if (!sfxSweepActive) return;
  if ((int32_t)(nowMs - sfxSweepNextMs) < 0) return;
  if (sfxSweepIdx < kSweepCount) {
    const RoboSfx id = kSweepSfx[sfxSweepIdx++];
    audio.play(id, 1.0f);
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
      currentTheme = (EyeTheme)((currentTheme + 1) % THEME_COUNT);
      eyes.setTheme(currentTheme);
      eyes.animLaugh();
      audio.play(SFX_HAPPY_GIGGLE, 0.95f);
      renderer.invalidateAll();
      Serial.printf("BOOT_PRESS -> theme=%s\n", themeName(currentTheme));
    }
  }
  if (bootStable && !bootHoldFired && (nowMs - bootDownMs) >= 700) {
    bootHoldFired = true;
    cyclopsOn = !cyclopsOn;
    eyes.setCyclops(cyclopsOn);
    audio.play(SFX_TAP_BOOP, 0.95f);
    renderer.invalidateAll();
    Serial.printf("BOOT_HOLD -> cyclops=%d\n", cyclopsOn ? 1 : 0);
  }
}

void setup() {
  Serial.begin(115200);
  delay(250);

  Serial.println();
  Serial.println("=== EvaPulse RoboEyesBuddy (FluxGarage RoboEyes + MPU-6050 + MAX98357A) ===");
  Serial.printf("Display: ST7789V 320x240 | CS=%d DC=%d RST=%d MOSI=%d SCLK=%d @ %.1f MHz\n",
                TFT_CS, TFT_DC, TFT_RST, TFT_MOSI, TFT_SCLK, TFT_SPI_HZ / 1e6f);
  Serial.printf("Audio:   MAX98357A I2S   | BCLK=%d LRC=%d DIN=%d @ %lu Hz (vol=%d%%)\n",
                I2S_BCLK, I2S_LRC, I2S_DIN, (unsigned long)AUDIO_SAMPLE_HZ, AUDIO_INIT_VOL);
  Serial.printf("Motion:  MPU-6050 I2C    | SDA=%d SCL=%d @ %lu Hz (SPI-quiet Core-1 polling)\n",
                MPU_SDA_PIN, MPU_SCL_PIN, (unsigned long)MPU_I2C_HZ);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bootLastRaw = (digitalRead(BOOT_BTN_PIN) == LOW);
  bootStable = bootLastRaw;
  bootChangeMs = millis();

  display.begin(TFT_SPI_HZ);
  eyes.begin();
  eyes.setTheme(currentTheme);
  eyes.setAutoblinker(true, 3.0f, 2.0f);
  eyes.setIdleMode(true, 2.4f, 2.0f);
  eyes.setCuriosity(true);
  renderer.setDirtySkipping(true);
  renderer.setHudEnabled(hudEnabled);
  renderer.invalidateAll();

  const bool imuOk = motion.begin();
  Serial.printf("MPU-6050 init: %s (addr=0x%02X who=0x%02X)\n",
                imuOk ? "ONLINE" : "OFFLINE",
                (unsigned)motion.driver().i2cAddress(),
                (unsigned)motion.driver().whoAmI());

  const bool audioOk = audio.begin();
  Serial.printf("MAX98357A init: %s\n", audioOk ? "OK" : "FAILED");
  audio.play(SFX_BOOT, 1.0f);

  RoboCliCallbacks cb{};
  cb.write = cbWrite;
  cb.help = cbHelp;
  cb.info = cbInfo;
  cb.imu = cbImu;
  cb.imuStream = cbImuStream;
  cb.cal = cbCal;
  cb.mood = cbMood;
  cb.anim = cbAnim;
  cb.pos = cbPos;
  cb.theme = cbTheme;
  cb.cyclops = cbCyclops;
  cb.sweat = cbSweat;
  cb.curious = cbCurious;
  cb.event = cbEvent;
  cb.sfx = cbSfx;
  cb.vol = cbVol;
  cb.mute = cbMute;
  cb.hud = cbHud;
  cb.spi = cbSpi;
  cb.rot = cbRot;
  cb.inv = cbInv;
  console.begin(cb);

  printInfo();
  printImu();
  Serial.println("Ready! Pick up, shake, tilt, tap, rock, or flip the ESP32. Type 'help' for commands.");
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

  // Inter-frame SPI-quiet MPU-6050/6500 read (zero SPI->I2C crosstalk)
  motion.pollQuiet();
  const ImuMotionState &ms = motion.state();

  const BehaviorCommands cmd = brain.tick(ms, dtSec);
  applyBehaviorToEyes(cmd);
  eyes.update(dtSec);

  if (ms.event != EVT_NONE && ms.event_seq != lastLoggedEvtSeq) {
    lastLoggedEvtSeq = ms.event_seq;
    Serial.printf("EVENT name=%s mood=%s sfx=%s held=%d\n",
                  eventName(ms.event), moodName(cmd.targetMood),
                  sfxName(cmd.sfx), ms.hand_held ? 1 : 0);
  } else if (cmd.moodChanged && cmd.targetMood != lastLoggedMood) {
    lastLoggedMood = cmd.targetMood;
    Serial.printf("MOOD active=%s sfx=%s\n", moodName(cmd.targetMood), sfxName(cmd.sfx));
  }

  if (imuStream && (nowMs - lastImuStreamMs) >= 120) {
    lastImuStreamMs = nowMs;
    printImu();
  }

  renderer.setFps((float)(int)(smoothedFps + 0.5f));
  renderer.setStatusText((cmd.statusBanner && cmd.statusBanner[0]) ? cmd.statusBanner : moodName(cmd.targetMood));
  renderer.setTilt(ms.tilt_x_norm, ms.tilt_y_norm);

  const uint32_t t0 = millis();
  renderer.presentFrame(display, eyes.state());
  lastDrawMs = millis() - t0;

  const float safeDt = (rawDtSec >= 0.005f) ? rawDtSec : 0.005f;
  smoothedFps = smoothedFps * 0.85f + (1.0f / safeDt) * 0.15f;
}
