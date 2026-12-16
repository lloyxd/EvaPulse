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
                      Press to pause/resume playback.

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

// 25% gain protects the 0.5W prototype speaker; raise once upgraded to 4-ohm 3W.
static constexpr float AUDIO_GAIN = 0.25f;

static AudioGeneratorMP3 *mp3 = nullptr;
static AudioFileSourcePROGMEM *file = nullptr;
static AudioOutputI2S *out = nullptr;

static bool isPaused = false;
static uint32_t loopCount = 0;

static volatile bool bootBtnPressed = false;
static bool btnCooldownActive = false;
static uint32_t lastToggleMs = 0;
static uint32_t btnHighSinceMs = 0;
static constexpr uint32_t BTN_MIN_TOGGLE_MS = 250;
static constexpr uint32_t BTN_RELEASE_STABLE_MS = 50;

void IRAM_ATTR onBootBtnFall() {
  bootBtnPressed = true;
}

static bool pollBootButton(uint32_t now) {
  if (btnCooldownActive) {
    bootBtnPressed = false;
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      btnHighSinceMs = 0;
    } else {
      if (btnHighSinceMs == 0) btnHighSinceMs = now;
      if ((now - btnHighSinceMs) >= BTN_RELEASE_STABLE_MS &&
          (now - lastToggleMs) >= BTN_MIN_TOGGLE_MS) {
        btnCooldownActive = false;
        btnHighSinceMs = 0;
        bootBtnPressed = false;
      }
    }
    return false;
  }
  if (bootBtnPressed) {
    bootBtnPressed = false;
    btnCooldownActive = true;
    lastToggleMs = now;
    btnHighSinceMs = 0;
    return true;
  }
  return false;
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
  Serial.printf("Pins: BCLK=%d LRC=%d DIN=%d | Gain=%.2f\n",
                I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN, AUDIO_GAIN);
  Serial.printf("Press BOOT button (GPIO %d) to pause/resume.\n", BOOT_BTN_PIN);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BOOT_BTN_PIN), onBootBtnFall, FALLING);

  out = new AudioOutputI2S();
  out->SetPinout(I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN);
  out->SetGain(AUDIO_GAIN);

  startTrack();
}

void loop() {
  uint32_t now = millis();
  if (pollBootButton(now)) {
    isPaused = !isPaused;
    out->SetGain(isPaused ? 0.0f : AUDIO_GAIN);
    Serial.println(isPaused ? "Playback PAUSED" : "Playback RESUMED");
  }

  if (isPaused) {
    delay(10);
    return;
  }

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
