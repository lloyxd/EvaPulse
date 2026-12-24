/*
  EvaPulse — synchronized AV player (I2S master clock + 128x128 MJPEG)
  Target: ESP32 DevKit V1 + KMR1441_SPI V2 (ST7735S) + MAX98357A

  ARDUINO IDE SETTINGS REQUIRED:
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Wiring (ESP32 DevKit V1):
    TFT SCK/SDA/CS/A0/RESET -> GPIO 18 / 23 / 5 / 2 / 4
    MAX98357A BCLK/LRC/DIN  -> GPIO 26 / 27 / 25
    BOOT Button             -> Onboard BOOT (GPIO 0 on ESP32/S3, GPIO 9 on ESP32-C3)
      - Starts at:        15% volume
      - Press:            Smoothly increases volume by +5% (up to 100%)
      - Hold >= 3 sec:    Smoothly fades volume down to 0% (track keeps playing)

  Dual-core split:
    Core 0: audioTask decodes MP3 into I2S and advances the sample clock
    Core 1: loop() draws the MJPEG frame that matches audioElapsedMs()

  To load a new clip:
    python AVPlayer/convert_av.py "VideoFile/clip.mp4" --install
*/

#include <Arduino.h>
#include "av_data.h"
#include "board_config.h"
#include "audio_engine.h"
#include "video_engine.h"

static AudioEngine audio;
static VideoEngine video;

static int volumePercent = VOLUME_INIT_PCT;

// Debounced button state (no blocking, never interrupts MP3 decode)
static bool lastRawDown = false;
static bool stableDown = false;
static uint32_t lastDebounceMs = 0;
static uint32_t pressStartMs = 0;
static bool holdTriggered = false;

static uint32_t lastDrawnFrame = 0xFFFFFFFFu;
static uint32_t lastGeneration = 0xFFFFFFFFu;
static uint32_t drawnFrames = 0;
static uint32_t droppedFrames = 0;
static uint32_t lastSyncLogMs = 0;

static void handleBootButton(uint32_t now) {
  bool rawDown = (digitalRead(BOOT_BTN_PIN) == LOW);
  if (rawDown != lastRawDown) {
    lastRawDown = rawDown;
    lastDebounceMs = now;
  }

  if ((now - lastDebounceMs) >= BTN_DEBOUNCE_MS && rawDown != stableDown) {
    stableDown = rawDown;
    if (stableDown) {
      pressStartMs = now;
      holdTriggered = false;
    } else {
      // Short press released (< 3s): step volume up smoothly
      if (!holdTriggered) {
        volumePercent += VOLUME_STEP_PCT;
        if (volumePercent > VOLUME_MAX_PCT) volumePercent = VOLUME_MAX_PCT;
        audio.setVolumeSmooth(volumePercent, RAMP_UP_MS, "PRESS +5%");
      }
      holdTriggered = false;
    }
  }

  // Long hold >= 3s: smoothly fade volume to 0% without stopping the track
  if (stableDown && !holdTriggered && (now - pressStartMs) >= BTN_HOLD_RESET_MS) {
    holdTriggered = true;
    volumePercent = VOLUME_RESET_PCT;
    audio.setVolumeSmooth(volumePercent, RAMP_RESET_MS, "HOLD >=3s RESET");
  }
}

static void renderSyncedFrame() {
  uint32_t generation = audio.trackGeneration();
  uint32_t elapsedMs = audio.audioElapsedMs();

  if (generation != lastGeneration) {
    lastGeneration = generation;
    lastDrawnFrame = 0xFFFFFFFFu;
  }

  uint32_t targetFrame = (uint32_t)(((uint64_t)elapsedMs * (uint64_t)AV_VIDEO_FPS) / 1000ULL);
  if (AV_VIDEO_FRAMES == 0) {
    return;
  }
  if (targetFrame >= AV_VIDEO_FRAMES) {
    targetFrame = AV_VIDEO_FRAMES - 1;
  }

  if (targetFrame == lastDrawnFrame) {
    return;
  }

  if (lastDrawnFrame != 0xFFFFFFFFu && targetFrame > lastDrawnFrame + 1) {
    droppedFrames += (targetFrame - lastDrawnFrame - 1);
  }

  if (video.drawFrame(targetFrame)) {
    lastDrawnFrame = targetFrame;
    drawnFrames++;
  }
}

static void logSyncStats(uint32_t now) {
  if ((now - lastSyncLogMs) < SYNC_LOG_INTERVAL_MS) {
    return;
  }
  lastSyncLogMs = now;
  Serial.printf("sync: audioMs=%lu targetFrame=%lu drawnFrames=%lu droppedFrames=%lu freeHeap=%lu\n",
                (unsigned long)audio.audioElapsedMs(),
                (unsigned long)((lastDrawnFrame == 0xFFFFFFFFu) ? 0 : lastDrawnFrame),
                (unsigned long)drawnFrames,
                (unsigned long)droppedFrames,
                (unsigned long)ESP.getFreeHeap());
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaPulse AV Player (I2S master clock) ===");
  Serial.printf("Clip: %s | %lu ms | video %ux%u @ %u fps (%u frames)\n",
                AV_TITLE, (unsigned long)AV_DURATION_MS,
                (unsigned)AV_VIDEO_WIDTH, (unsigned)AV_VIDEO_HEIGHT,
                (unsigned)AV_VIDEO_FPS, (unsigned)AV_VIDEO_FRAMES);
  Serial.printf("TFT: SCLK=%d MOSI=%d CS=%d DC=%d RST=%d @ %lu Hz\n",
                TFT_SCLK, TFT_MOSI, TFT_CS, TFT_DC, TFT_RST, (unsigned long)TFT_SPI_HZ);
  Serial.printf("I2S: BCLK=%d LRC=%d DIN=%d | Initial Volume=%d%%\n",
                I2S_BCLK, I2S_LRC, I2S_DIN, volumePercent);
  Serial.printf("BOOT button (GPIO %d): press = +5%% (smooth), hold >=3s = fade to 0%%\n",
                BOOT_BTN_PIN);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bool initialDown = (digitalRead(BOOT_BTN_PIN) == LOW);
  lastRawDown = initialDown;
  stableDown = initialDown;
  lastDebounceMs = millis();

  video.begin();
  audio.begin(volumePercent);
  audio.startTask();
  lastSyncLogMs = millis();
}

void loop() {
  uint32_t now = millis();
  handleBootButton(now);
  renderSyncedFrame();
  logSyncStats(now);
}
