/*
  EvaPulse AVPlayer — I2S master clock + smooth Q24 volume.
  AudioOutputI2S::ConsumeSample() is the A/V timebase: every accepted
  sample advances samplesPlayed_, and video frames lock to that clock.
*/
#pragma once

#include <Arduino.h>
#include "AudioFileSourcePROGMEM.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2S.h"
#include "av_data.h"
#include "board_config.h"

// High-resolution (Q24) per-sample volume ramper built on AudioOutputI2S.
// Avoids ESP8266Audio's coarse 6-bit gainF2P6 (which truncates low percents
// and causes audible steps/clicks during volume changes).
class SyncedSmoothVolumeI2S : public AudioOutputI2S {
public:
  static constexpr int32_t Q24_ONE = 1 << 24;

  void setInitialPercent(int pct) {
    int32_t q = pctToQ24(pct);
    portENTER_CRITICAL(&mux_);
    curGainQ24_ = q;
    targetGainQ24_ = q;
    rampStepQ24_ = 1;
    portEXIT_CRITICAL(&mux_);
  }

  void rampToPercent(int pct, uint32_t rampMs) {
    int32_t target = pctToQ24(pct);
    uint32_t rate = (hertz > 0) ? hertz : AV_AUDIO_SAMPLE_HZ;
    int32_t samples = (int32_t)((rate * rampMs) / 1000UL);
    if (samples < 1) samples = 1;

    portENTER_CRITICAL(&mux_);
    targetGainQ24_ = target;
    int32_t delta = target - curGainQ24_;
    if (delta < 0) delta = -delta;
    int32_t step = delta / samples;
    rampStepQ24_ = (step > 0) ? step : 1;
    portEXIT_CRITICAL(&mux_);
  }

  bool ConsumeSample(int16_t sample[2]) override {
    int32_t gainQ15;
    portENTER_CRITICAL(&mux_);
    gainQ15 = curGainQ24_ >> 9; // 0..32768 (32768 == 1.0)
    portEXIT_CRITICAL(&mux_);

    int16_t scaled[2];
    scaled[0] = scaleSample(sample[0], gainQ15);
    scaled[1] = scaleSample(sample[1], gainQ15);

    if (!AudioOutputI2S::ConsumeSample(scaled)) {
      return false;
    }

    // Advance the master clock and smooth ramp only for samples accepted into I2S DMA.
    portENTER_CRITICAL(&mux_);
    samplesPlayed_++;
    if (curGainQ24_ < targetGainQ24_) {
      curGainQ24_ += rampStepQ24_;
      if (curGainQ24_ > targetGainQ24_) curGainQ24_ = targetGainQ24_;
    } else if (curGainQ24_ > targetGainQ24_) {
      curGainQ24_ -= rampStepQ24_;
      if (curGainQ24_ < targetGainQ24_) curGainQ24_ = targetGainQ24_;
    }
    portEXIT_CRITICAL(&mux_);
    return true;
  }

  uint32_t audioElapsedMs() const {
    uint64_t samples;
    portENTER_CRITICAL(&mux_);
    samples = samplesPlayed_;
    portEXIT_CRITICAL(&mux_);
    uint32_t rate = (hertz > 0) ? (uint32_t)hertz : (uint32_t)AV_AUDIO_SAMPLE_HZ;
    if (rate == 0) rate = 1;
    return (uint32_t)((samples * 1000ULL) / (uint64_t)rate);
  }

  void resetClock() {
    portENTER_CRITICAL(&mux_);
    samplesPlayed_ = 0;
    portEXIT_CRITICAL(&mux_);
  }

  void bumpGeneration() {
    portENTER_CRITICAL(&mux_);
    trackGeneration_++;
    portEXIT_CRITICAL(&mux_);
  }

  uint32_t trackGeneration() const {
    uint32_t gen;
    portENTER_CRITICAL(&mux_);
    gen = trackGeneration_;
    portEXIT_CRITICAL(&mux_);
    return gen;
  }

  uint32_t trackGeneration_ = 0;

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

  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  uint64_t samplesPlayed_ = 0;
  int32_t curGainQ24_ = 0;
  int32_t targetGainQ24_ = 0;
  int32_t rampStepQ24_ = 1;
};

class AudioEngine {
public:
  bool begin(int initialPercent) {
    volumePercent_ = initialPercent;
    out_ = new SyncedSmoothVolumeI2S();
    out_->SetPinout(I2S_BCLK, I2S_LRC, I2S_DIN);
    out_->SetGain(1.0f); // Unity base gain; Q24 ramper handles per-sample volume
    out_->setInitialPercent(volumePercent_);
    return startTrack();
  }

  void startTask() {
    xTaskCreatePinnedToCore(audioTaskThunk, "audioTask", AUDIO_TASK_STACK, this,
                            AUDIO_TASK_PRIO, &taskHandle_, AUDIO_TASK_CORE);
  }

  uint32_t audioElapsedMs() const {
    return out_ ? out_->audioElapsedMs() : 0;
  }

  uint32_t trackGeneration() const {
    return out_ ? out_->trackGeneration() : 0;
  }

  int volumePercent() const { return volumePercent_; }

  void setVolumeSmooth(int newPct, uint32_t rampMs, const char *reason) {
    if (newPct < 0) newPct = 0;
    if (newPct > VOLUME_MAX_PCT) newPct = VOLUME_MAX_PCT;
    volumePercent_ = newPct;
    if (out_) {
      out_->rampToPercent(volumePercent_, rampMs);
    }
    Serial.printf("[%s] Target volume: %d%%\n", reason, volumePercent_);
  }

private:
  static void audioTaskThunk(void *arg) {
    static_cast<AudioEngine *>(arg)->audioTask();
  }

  void audioTask() {
    for (;;) {
      if (mp3_ && mp3_->isRunning()) {
        if (!mp3_->loop()) {
          mp3_->stop();
          Serial.println("Track finished -> looping...");
          startTrack();
        }
      } else {
        vTaskDelay(pdMS_TO_TICKS(100));
        startTrack();
      }
      // Yield so the Core 0 idle task can feed the watchdog.
      vTaskDelay(1);
    }
  }

  bool startTrack() {
    if (mp3_) {
      if (mp3_->isRunning()) mp3_->stop();
      delete mp3_;
      mp3_ = nullptr;
    }
    if (file_) {
      delete file_;
      file_ = nullptr;
    }

    file_ = new AudioFileSourcePROGMEM(av_audio_mp3, AV_AUDIO_LEN);
    mp3_ = new AudioGeneratorMP3();
    bool ok = mp3_->begin(file_, out_);
    if (out_) {
      out_->resetClock();
      out_->bumpGeneration();
    }
    loopCount_++;
    Serial.printf("Track start #%lu: begin=%d (%s, %lu bytes @ %u kbps, %u Hz, %uch)\n",
                  (unsigned long)loopCount_, ok ? 1 : 0, AV_TITLE,
                  (unsigned long)AV_AUDIO_LEN, (unsigned)AV_AUDIO_BITRATE,
                  (unsigned)AV_AUDIO_SAMPLE_HZ, (unsigned)AV_AUDIO_CHANNELS);
    return ok;
  }

  AudioGeneratorMP3 *mp3_ = nullptr;
  AudioFileSourcePROGMEM *file_ = nullptr;
  SyncedSmoothVolumeI2S *out_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;
  int volumePercent_ = VOLUME_INIT_PCT;
  uint32_t loopCount_ = 0;
};
