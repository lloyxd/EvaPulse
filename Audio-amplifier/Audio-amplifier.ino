/*
  EvaPulse — MAX98357A I2S MP3 Audio Player (from internal flash via .incbin)
  Target: ESP32 DevKit V1 + MAX98357A Class-D Mono Amplifier

  ARDUINO IDE SETTINGS REQUIRED:
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Wiring (ESP32 DevKit V1):
    MAX98357A BCLK -> GPIO 26
    MAX98357A LRC  -> GPIO 27
    MAX98357A DIN  -> GPIO 25
    MAX98357A VIN  -> 5V / VIN
    MAX98357A GND  -> GND
    BOOT Button    -> Onboard BOOT (GPIO 0 on ESP32/S3, GPIO 9 on ESP32-C3)
      - Single press:     Volume +5% (up to 100%)
      - Double press:     Volume -5% (down to 0%)
      - Hold >= 4 sec:    Reset volume to 5%

  To load a new audio file:
    python Audio-amplifier/convert_audio.py "AudioFile/track.m4a" --install
*/

#include <Arduino.h>
#include "AudioFileSourcePROGMEM.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2S.h"
#include "music_data.h"

#define I2S_BCLK_PIN 26
#define I2S_LRC_PIN  27
#define I2S_DIN_PIN  25

#ifdef CONFIG_IDF_TARGET_ESP32C3
#define BOOT_BTN_PIN 9
#else
#define BOOT_BTN_PIN 0
#endif

static constexpr int VOLUME_INIT_PCT  = 25;   // Safe default for 0.5W prototype speaker
static constexpr int VOLUME_RESET_PCT = 5;
static constexpr int VOLUME_STEP_PCT  = 5;
static constexpr int VOLUME_MIN_PCT   = 0;
static constexpr int VOLUME_MAX_PCT   = 100;

static constexpr uint32_t BTN_DEBOUNCE_MS      = 35;
static constexpr uint32_t BTN_DOUBLE_CLICK_MS  = 350;
static constexpr uint32_t BTN_HOLD_RESET_MS    = 4000;

static AudioGeneratorMP3 *mp3 = nullptr;
static AudioFileSourcePROGMEM *file = nullptr;
static AudioOutputI2S *out = nullptr;

static int volumePercent = VOLUME_INIT_PCT;
static uint32_t loopCount = 0;

// Debounced button gesture state
static bool lastRawDown = false;
static bool stableDown = false;
static uint32_t lastDebounceMs = 0;
static uint32_t pressStartMs = 0;
static uint32_t lastReleaseMs = 0;
static bool holdTriggered = false;
static bool pendingSingleClick = false;
static bool isSecondPress = false;

static void applyVolume(int newPct, const char *reason) {
  if (newPct < VOLUME_MIN_PCT) newPct = VOLUME_MIN_PCT;
  if (newPct > VOLUME_MAX_PCT) newPct = VOLUME_MAX_PCT;
  volumePercent = newPct;
  float gain = volumePercent / 100.0f;
  if (out) {
    out->SetGain(gain);
  }
  Serial.printf("[%s] Volume: %d%% (gain=%.2f)\n", reason, volumePercent, gain);
}

static void handleBootButton(uint32_t now) {
  bool rawDown = (digitalRead(BOOT_BTN_PIN) == LOW);
  if (rawDown != lastRawDown) {
    lastRawDown = rawDown;
    lastDebounceMs = now;
  }

  if ((now - lastDebounceMs) >= BTN_DEBOUNCE_MS && rawDown != stableDown) {
    stableDown = rawDown;
    if (stableDown) {
      // Button pressed
      pressStartMs = now;
      holdTriggered = false;
      if (pendingSingleClick && (now - lastReleaseMs) <= BTN_DOUBLE_CLICK_MS) {
        pendingSingleClick = false;
        isSecondPress = true;
      } else {
        isSecondPress = false;
      }
    } else {
      // Button released
      if (holdTriggered) {
        holdTriggered = false;
      } else if (isSecondPress) {
        isSecondPress = false;
        applyVolume(volumePercent - VOLUME_STEP_PCT, "DOUBLE PRESS -5%");
      } else {
        pendingSingleClick = true;
        lastReleaseMs = now;
      }
    }
  }

  // Trigger hold-reset immediately once held >= 4 seconds
  if (stableDown && !holdTriggered && (now - pressStartMs) >= BTN_HOLD_RESET_MS) {
    holdTriggered = true;
    pendingSingleClick = false;
    isSecondPress = false;
    applyVolume(VOLUME_RESET_PCT, "HOLD >=4s RESET");
  }

  // Commit single press once the double-click window expires
  if (!stableDown && pendingSingleClick && (now - lastReleaseMs) >= BTN_DOUBLE_CLICK_MS) {
    pendingSingleClick = false;
    applyVolume(volumePercent + VOLUME_STEP_PCT, "SINGLE PRESS +5%");
  }
}

static bool startTrack() {
  if (mp3) {
    if (mp3->isRunning()) mp3->stop();
    delete mp3;
    mp3 = nullptr;
  }
  if (file) {
    delete file;
    file = nullptr;
  }
  file = new AudioFileSourcePROGMEM(music_mp3, MUSIC_MP3_LEN);
  mp3 = new AudioGeneratorMP3();
  bool ok = mp3->begin(file, out);
  loopCount++;
  Serial.printf("Track start #%lu: begin=%d (%s, %lu bytes @ %u kbps, %u Hz, %uch)\n",
                (unsigned long)loopCount, ok ? 1 : 0, MUSIC_TITLE,
                (unsigned long)MUSIC_MP3_LEN, (unsigned)MUSIC_BITRATE_KBS,
                (unsigned)MUSIC_SAMPLE_HZ, (unsigned)MUSIC_CHANNELS);
  return ok;
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaPulse I2S Audio Player (MAX98357A) ===");
  Serial.printf("Pins: BCLK=%d LRC=%d DIN=%d | Initial Volume=%d%%\n",
                I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN, volumePercent);
  Serial.printf("BOOT button (GPIO %d): 1x press = +5%%, 2x press = -5%%, hold >=4s = reset to 5%%\n",
                BOOT_BTN_PIN);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bool initialDown = (digitalRead(BOOT_BTN_PIN) == LOW);
  lastRawDown = initialDown;
  stableDown = initialDown;
  lastDebounceMs = millis();

  out = new AudioOutputI2S();
  out->SetPinout(I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN);
  out->SetGain(volumePercent / 100.0f);

  startTrack();
}

void loop() {
  handleBootButton(millis());

  if (mp3 && mp3->isRunning()) {
    if (!mp3->loop()) {
      mp3->stop();
      Serial.println("Track finished -> looping...");
      startTrack();
    }
  } else {
    delay(100);
    startTrack();
  }
}
