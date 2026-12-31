/*
  EvaPulse TotoroBuddy — 4-voice lock-free polyphonic mixer.
  play() is safe from Core 1; renderBlock() is pure C++ for the I2S task and host tests.
*/
#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "i2s_audio_out.h"
#include "sound_bank.h"
#include "synth_osc.h"

#ifdef ARDUINO
#include <Arduino.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include <chrono>
#endif

namespace totoro {

inline uint32_t audioNowMs() {
#ifdef ARDUINO
  return millis();
#else
  using clock = std::chrono::steady_clock;
  static const clock::time_point t0 = clock::now();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
  return (uint32_t)ms;
#endif
}

class AudioMixer {
public:
  static constexpr int kVoices = 4;
  static constexpr int kQueue = 16;
  static constexpr uint32_t kBlockFrames = 256;
  static constexpr uint32_t kDupGuardMs = 45;
  static constexpr uint32_t kNeverTriggered = 0xFFFFFFFFu;

  AudioMixer()
      : begun_(false),
        sampleHz_(AUDIO_SAMPLE_HZ),
        volPct_(AUDIO_INIT_VOL),
        muted_(false),
        volNow_(0.0f),
        volTarget_(0.0f),
        peak_(0.0f),
        triggered_(0),
        writeIdx_(0),
        readIdx_(0)
#ifdef ARDUINO
        ,
        task_(nullptr)
#endif
  {
    for (int i = 0; i < kVoices; ++i) {
      voices_[i].active = false;
      voiceAge_[i] = 0;
    }
    for (int i = 0; i < (int)SFX_COUNT; ++i) {
      lastTriggerMs_[i].store(kNeverTriggered, std::memory_order_relaxed);
    }
  }

  bool begin(int initVolPct = AUDIO_INIT_VOL) {
    sampleHz_ = (uint32_t)AUDIO_SAMPLE_HZ;
    setVolumePercent(initVolPct);
    volNow_ = muted_ ? 0.0f : volTarget_;
    peak_ = 0.0f;
    triggered_.store(0, std::memory_order_relaxed);
    writeIdx_.store(0, std::memory_order_relaxed);
    readIdx_.store(0, std::memory_order_relaxed);
    for (int i = 0; i < kVoices; ++i) {
      voices_[i].active = false;
      voiceAge_[i] = 0;
    }
    for (int i = 0; i < (int)SFX_COUNT; ++i) {
      lastTriggerMs_[i].store(kNeverTriggered, std::memory_order_relaxed);
    }
    begun_ = out_.begin(sampleHz_);
    return begun_;
  }

  void startTask() {
#ifdef ARDUINO
    if (task_ != nullptr) return;
    if (!begun_) {
      if (!begin(volPct_)) return;
    }
    xTaskCreatePinnedToCore(&AudioMixer::taskThunk, "totoro_audio", 4096, this, 2, &task_, 0);
#endif
  }

  bool play(SfxId id, float gain = 1.0f, float pitchScale = 1.0f) {
    if (id <= SFX_NONE || id >= SFX_COUNT) return false;
    const uint32_t now = audioNowMs();
    const uint32_t last = lastTriggerMs_[(int)id].load(std::memory_order_relaxed);
    if (last != kNeverTriggered && (now - last) < kDupGuardMs) return false;

    const uint32_t w = writeIdx_.load(std::memory_order_relaxed);
    const uint32_t r = readIdx_.load(std::memory_order_acquire);
    if ((w - r) >= (uint32_t)kQueue) return false;

    if (!(pitchScale > 0.0f) || pitchScale != pitchScale) pitchScale = 1.0f;
    pitchScale = dspClamp(pitchScale, 0.65f, 1.55f);

    queue_[w % (uint32_t)kQueue].id = id;
    queue_[w % (uint32_t)kQueue].gain = gain;
    queue_[w % (uint32_t)kQueue].pitchScale = pitchScale;
    writeIdx_.store(w + 1u, std::memory_order_release);
    lastTriggerMs_[(int)id].store(now, std::memory_order_relaxed);
    triggered_.fetch_add(1u, std::memory_order_relaxed);
    return true;
  }

  void setVolumePercent(int pct) {
    if (pct < 0) pct = 0;
    if (pct > AUDIO_MAX_VOL) pct = AUDIO_MAX_VOL;
    volPct_ = pct;
    volTarget_ = muted_ ? 0.0f : ((float)volPct_ / (float)AUDIO_MAX_VOL);
  }

  int volumePercent() const { return volPct_; }

  void setMuted(bool muted) {
    muted_ = muted;
    volTarget_ = muted_ ? 0.0f : ((float)volPct_ / (float)AUDIO_MAX_VOL);
  }

  bool isMuted() const { return muted_; }

  bool isPlaying() const {
    return activeVoiceCount() > 0 && !muted_ && volPct_ > 0;
  }

  void renderBlock(int16_t *interleavedStereo, size_t frameCount) {
    if (interleavedStereo == nullptr || frameCount == 0) return;
    drainPlayQueue();

    const float sr = (float)(sampleHz_ ? sampleHz_ : (uint32_t)AUDIO_SAMPLE_HZ);
    const float rampStep = 1.0f / (0.012f * sr);  // ~12 ms full-scale ramp
    float peak = 0.0f;

    for (size_t f = 0; f < frameCount; ++f) {
      float mix = 0.0f;
      for (int v = 0; v < kVoices; ++v) {
        if (!voices_[v].active) continue;
        mix += renderVoiceSample(voices_[v]);
        voiceAge_[v]++;
      }

      if (volNow_ < volTarget_) {
        volNow_ += rampStep;
        if (volNow_ > volTarget_) volNow_ = volTarget_;
      } else if (volNow_ > volTarget_) {
        volNow_ -= rampStep;
        if (volNow_ < volTarget_) volNow_ = volTarget_;
      }

      float s = mix * volNow_;
      s = softLimit(s);
      const float a = dspAbs(s);
      if (a > peak) peak = a;

      int32_t pcm = (int32_t)(s * 32767.0f);
      if (pcm > 32767) pcm = 32767;
      if (pcm < -32767) pcm = -32767;
      const int16_t o = (int16_t)pcm;
      interleavedStereo[f * 2u] = o;
      interleavedStereo[f * 2u + 1u] = o;
    }
    peak_ = peak;
  }

  int activeVoiceCount() const {
    int n = 0;
    for (int i = 0; i < kVoices; ++i) {
      if (voices_[i].active) ++n;
    }
    return n;
  }

  uint32_t totalTriggered() const {
    return triggered_.load(std::memory_order_relaxed);
  }

  float peakLevel() const { return peak_; }

  I2sAudioOut &output() { return out_; }
  const I2sAudioOut &output() const { return out_; }

private:
  struct PlayCmd {
    SfxId id;
    float gain;
    float pitchScale;
  };

  void drainPlayQueue() {
    for (;;) {
      const uint32_t r = readIdx_.load(std::memory_order_relaxed);
      const uint32_t w = writeIdx_.load(std::memory_order_acquire);
      if (r == w) break;
      const PlayCmd cmd = queue_[r % (uint32_t)kQueue];
      readIdx_.store(r + 1u, std::memory_order_release);
      startOnFreeVoice(cmd.id, cmd.gain, cmd.pitchScale);
    }
  }

  void startOnFreeVoice(SfxId id, float gain, float pitchScale) {
    int slot = -1;
    for (int i = 0; i < kVoices; ++i) {
      if (!voices_[i].active) {
        slot = i;
        break;
      }
    }
    if (slot < 0) {
      // Steal quietest, then oldest.
      float bestQuiet = 1.0e9f;
      uint32_t bestAge = 0;
      slot = 0;
      for (int i = 0; i < kVoices; ++i) {
        const float quiet = dspAbs(voices_[i].last);
        if (quiet < bestQuiet - 0.0001f ||
            (dspAbs(quiet - bestQuiet) <= 0.0001f && voiceAge_[i] > bestAge)) {
          bestQuiet = quiet;
          bestAge = voiceAge_[i];
          slot = i;
        }
      }
    }
    startVoice(voices_[slot], id, gain, sampleHz_, pitchScale);
    voiceAge_[slot] = 0;
  }

#ifdef ARDUINO
  static void taskThunk(void *arg) {
    AudioMixer *self = static_cast<AudioMixer *>(arg);
    self->taskLoop();
  }

  void taskLoop() {
    int16_t block[kBlockFrames * 2u];
    uint32_t silentBlocks = 0;
    for (;;) {
      renderBlock(block, kBlockFrames);
      const bool wrote = out_.writeStereoBlock(block, kBlockFrames);
      const bool silent = peak_ <= 0.0f;
      if (!wrote) {
        silentBlocks = 0;
        vTaskDelay(1);
      } else if (silent) {
        ++silentBlocks;
        if (silentBlocks >= 16u) {
          silentBlocks = 0;
          vTaskDelay(1);
        }
      } else {
        silentBlocks = 0;
      }
    }
  }
#endif

  I2sAudioOut out_;
  VoiceState voices_[kVoices];
  uint32_t voiceAge_[kVoices];
  PlayCmd queue_[kQueue];
  std::atomic<uint32_t> lastTriggerMs_[SFX_COUNT];
  bool begun_;
  uint32_t sampleHz_;
  int volPct_;
  bool muted_;
  float volNow_;
  float volTarget_;
  float peak_;
  std::atomic<uint32_t> triggered_;
  std::atomic<uint32_t> writeIdx_;
  std::atomic<uint32_t> readIdx_;
#ifdef ARDUINO
  TaskHandle_t task_;
#endif
};

}  // namespace totoro
