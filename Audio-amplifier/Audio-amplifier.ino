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
      - Starts at:        1% volume
      - Press:            Smoothly increases volume by +5% (up to 100%)
      - Hold >= 3 sec:    Smoothly fades volume down to 0% (song keeps playing)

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

static constexpr int VOLUME_INIT_PCT  = 1;
static constexpr int VOLUME_RESET_PCT = 0;
static constexpr int VOLUME_STEP_PCT  = 5;
static constexpr int VOLUME_MAX_PCT   = 100;

static constexpr uint32_t BTN_DEBOUNCE_MS   = 35;
static constexpr uint32_t BTN_HOLD_RESET_MS = 3000;
static constexpr uint32_t RAMP_UP_MS        = 250;
static constexpr uint32_t RAMP_RESET_MS     = 400;

// High-resolution (Q24) per-sample volume ramper built on AudioOutputI2S.
// Avoids ESP8266Audio's coarse 6-bit gainF2P6 (which truncates 1% to 0 and
// causes audible steps/clicks during volume changes).
class SmoothVolumeI2S : public AudioOutputI2S {
public:
  static constexpr int32_t Q24_ONE = 1 << 24;

  void setInitialPercent(int pct) {
    int32_t q = pctToQ24(pct);
    curGainQ24_ = q;
    targetGainQ24_ = q;
    rampStepQ24_ = 1;
  }

  void rampToPercent(int pct, uint32_t rampMs) {
    int32_t target = pctToQ24(pct);
    targetGainQ24_ = target;
    int32_t delta = target - curGainQ24_;
    if (delta < 0) delta = -delta;
    uint32_t rate = (hertz > 0) ? hertz : MUSIC_SAMPLE_HZ;
    int32_t samples = (int32_t)((rate * rampMs) / 1000UL);
    if (samples < 1) samples = 1;
    int32_t step = delta / samples;
    rampStepQ24_ = (step > 0) ? step : 1;
  }

  bool ConsumeSample(int16_t sample[2]) override {
    int32_t gainQ15 = curGainQ24_ >> 9; // 0..32768 (32768 == 1.0)
    int16_t scaled[2];
    scaled[0] = scaleSample(sample[0], gainQ15);
    scaled[1] = scaleSample(sample[1], gainQ15);

    if (!AudioOutputI2S::ConsumeSample(scaled)) {
      return false;
    }

    // Advance smooth ramp only for samples actually accepted into I2S DMA
    if (curGainQ24_ < targetGainQ24_) {
      curGainQ24_ += rampStepQ24_;
      if (curGainQ24_ > targetGainQ24_) curGainQ24_ = targetGainQ24_;
    } else if (curGainQ24_ > targetGainQ24_) {
      curGainQ24_ -= rampStepQ24_;
      if (curGainQ24_ < targetGainQ24_) curGainQ24_ = targetGainQ24_;
    }
    return true;
  }

private:
  static int32_t pctToQ24(int pct) {
    if (pct <= 0) return 0;
    if (pct >= 100) return Q24_ONE;
    return (int32_t)(((int64_t)pct * Q24_ONE) / 100);
  }

  static inline int16_t scaleSample(int16_t s, int32_t gainQ15) {
    int32_t v = ((int32_t)s * gainQ15) >> 15;
    if (v < -32767) return -32767;
    if (v > 32767) return 32767;
    return (int16_t)v;
  }

  int32_t curGainQ24_ = 0;
  int32_t targetGainQ24_ = 0;
  int32_t rampStepQ24_ = 1;
};

static AudioGeneratorMP3 *mp3 = nullptr;
static AudioFileSourcePROGMEM *file = nullptr;
static SmoothVolumeI2S *out = nullptr;

static int volumePercent = VOLUME_INIT_PCT;
static uint32_t loopCount = 0;

// Debounced button state (no blocking, never interrupts MP3 decode)
static bool lastRawDown = false;
static bool stableDown = false;
static uint32_t lastDebounceMs = 0;
static uint32_t pressStartMs = 0;
static bool holdTriggered = false;

static void setVolumeSmooth(int newPct, uint32_t rampMs, const char *reason) {
  if (newPct < 0) newPct = 0;
  if (newPct > VOLUME_MAX_PCT) newPct = VOLUME_MAX_PCT;
  volumePercent = newPct;
  if (out) {
    out->rampToPercent(volumePercent, rampMs);
  }
  Serial.printf("[%s] Target volume: %d%%\n", reason, volumePercent);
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
      pressStartMs = now;
      holdTriggered = false;
    } else {
      // Short press released (< 3s): step volume up smoothly
      if (!holdTriggered) {
        setVolumeSmooth(volumePercent + VOLUME_STEP_PCT, RAMP_UP_MS, "PRESS +5%");
      }
      holdTriggered = false;
    }
  }

  // Long hold >= 3s: smoothly fade volume to 0% without stopping the track
  if (stableDown && !holdTriggered && (now - pressStartMs) >= BTN_HOLD_RESET_MS) {
    holdTriggered = true;
    setVolumeSmooth(VOLUME_RESET_PCT, RAMP_RESET_MS, "HOLD >=3s RESET");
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
  Serial.printf("BOOT button (GPIO %d): press = +5%% (smooth), hold >=3s = fade to 0%%\n",
                BOOT_BTN_PIN);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bool initialDown = (digitalRead(BOOT_BTN_PIN) == LOW);
  lastRawDown = initialDown;
  stableDown = initialDown;
  lastDebounceMs = millis();

  out = new SmoothVolumeI2S();
  out->SetPinout(I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN);
  out->SetGain(1.0f); // Unity base gain; SmoothVolumeI2S handles Q24 per-sample volume
  out->setInitialPercent(volumePercent);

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
