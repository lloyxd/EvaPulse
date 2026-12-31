/*
  EvaPulse TotoroBuddy — 4-voice lock-free polyphonic mixer.
  play() / playMelody() are safe from Core 1; renderBlock() is pure C++ for the
  I2S task and host tests. Mixes SFX voices with the music-box sequencer, then
  optional small-speaker EQ, volume, and soft limiting.
*/
#pragma once

#include <atomic>
#include <cmath>
#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "audio_diagnostics.h"
#include "i2s_audio_out.h"
#include "music_box.h"
#include "sound_bank.h"
#include "speaker_eq.h"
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

  using BlockStats = AudioSignalStats;

  AudioMixer()
      : begun_(false),
        sampleHz_(AUDIO_SAMPLE_HZ),
        volPct_(AUDIO_INIT_VOL),
        muted_(false),
        volNow_(0.0f),
        volTarget_(0.0f),
        peak_(0.0f),
        activeVoiceCount_(0),
        triggered_(0),
        writeIdx_(0),
        readIdx_(0),
        eq_(),
        musicBox_(),
        lastStats_(),
        eqEnabled_(true),
        melodyOp_(kMelodyOpNone),
        melodyId_((uint8_t)MELODY_NONE),
        melodyGainMilli_(420),
        melodyPlaying_(false)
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
    clearBlockStats();
    eq_.setEnabled(true);
  }

  bool begin(int initVolPct = AUDIO_INIT_VOL) {
    sampleHz_ = (uint32_t)AUDIO_SAMPLE_HZ;
    setVolumePercent(initVolPct);
    volNow_ = muted_.load(std::memory_order_relaxed)
                  ? 0.0f
                  : volTarget_.load(std::memory_order_relaxed);
    peak_.store(0.0f, std::memory_order_relaxed);
    activeVoiceCount_.store(0, std::memory_order_relaxed);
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
    eq_.reset(sampleHz_);
    eq_.setEnabled(eqEnabled_.load(std::memory_order_relaxed));
    musicBox_.reset(sampleHz_);
    melodyOp_.store(kMelodyOpNone, std::memory_order_relaxed);
    melodyId_.store((uint8_t)MELODY_NONE, std::memory_order_relaxed);
    melodyGainMilli_.store(420, std::memory_order_relaxed);
    melodyPlaying_.store(false, std::memory_order_relaxed);
    clearBlockStats();
    begun_ = out_.begin(sampleHz_);
    return begun_;
  }

  bool startTask() {
#ifdef ARDUINO
    if (task_ != nullptr) return true;
    if (!begun_) {
      if (!begin(volPct_.load(std::memory_order_relaxed))) return false;
    }
    return xTaskCreatePinnedToCore(&AudioMixer::taskThunk, "totoro_audio", 6144, this, 2, &task_, 0) == pdPASS;
#else
    return false;
#endif
  }

  uint32_t stackHighWaterBytes() const {
#ifdef ARDUINO
    return task_ ? (uint32_t)uxTaskGetStackHighWaterMark(task_) * sizeof(StackType_t) : 0u;
#else
    return 0u;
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

    if (!std::isfinite(gain)) gain = 1.0f;
    gain = dspClamp(gain, 0.0f, 1.5f);
    if (!std::isfinite(pitchScale)) pitchScale = 1.0f;
    pitchScale = dspClamp(pitchScale, 0.65f, 1.55f);

    queue_[w % (uint32_t)kQueue].id = id;
    queue_[w % (uint32_t)kQueue].gain = gain;
    queue_[w % (uint32_t)kQueue].pitchScale = pitchScale;
    writeIdx_.store(w + 1u, std::memory_order_release);
    lastTriggerMs_[(int)id].store(now, std::memory_order_relaxed);
    triggered_.fetch_add(1u, std::memory_order_relaxed);
    return true;
  }

  void playMelody(MelodyId id, float gain = 0.42f) {
    if (id <= MELODY_NONE || id >= MELODY_COUNT) return;
    if (!std::isfinite(gain)) gain = 1.0f;
    gain = dspClamp(gain, 0.0f, 1.5f);
    uint32_t milli = (uint32_t)(gain * 1000.0f + 0.5f);
    if (milli > 1000u) milli = 1000u;
    melodyId_.store((uint8_t)id, std::memory_order_relaxed);
    melodyGainMilli_.store(milli, std::memory_order_relaxed);
    melodyPlaying_.store(true, std::memory_order_relaxed);
    melodyOp_.store(kMelodyOpPlay, std::memory_order_release);
  }

  void stopMelody() {
    melodyPlaying_.store(false, std::memory_order_relaxed);
    melodyOp_.store(kMelodyOpStop, std::memory_order_release);
  }

  bool melodyPlaying() const {
    const uint8_t op = melodyOp_.load(std::memory_order_acquire);
    if (op == kMelodyOpStop) return false;
    if (op == kMelodyOpPlay) return true;
    return melodyPlaying_.load(std::memory_order_relaxed);
  }

  void setEqEnabled(bool en) {
    eqEnabled_.store(en, std::memory_order_relaxed);
  }

  bool eqEnabled() const {
    return eqEnabled_.load(std::memory_order_relaxed);
  }

  void setVolumePercent(int pct) {
    if (pct < 0) pct = 0;
    if (pct > AUDIO_MAX_VOL) pct = AUDIO_MAX_VOL;
    volPct_.store(pct, std::memory_order_relaxed);
    const bool muted = muted_.load(std::memory_order_relaxed);
    volTarget_.store(muted ? 0.0f : ((float)pct / (float)AUDIO_MAX_VOL),
                     std::memory_order_relaxed);
  }

  int volumePercent() const { return volPct_.load(std::memory_order_relaxed); }

  void setMuted(bool muted) {
    muted_.store(muted, std::memory_order_relaxed);
    const int pct = volPct_.load(std::memory_order_relaxed);
    volTarget_.store(muted ? 0.0f : ((float)pct / (float)AUDIO_MAX_VOL),
                     std::memory_order_relaxed);
  }

  bool isMuted() const { return muted_.load(std::memory_order_relaxed); }

  bool isPlaying() const {
    return (activeVoiceCount() > 0 || melodyPlaying()) &&
           !muted_.load(std::memory_order_relaxed) &&
           volumePercent() > 0;
  }

  void renderBlock(int16_t *interleavedStereo, size_t frameCount) {
    if (interleavedStereo == nullptr || frameCount == 0) return;
    drainPlayQueue();
    drainMelodyCommand();
    applyEqEnable();

    const float sr = (float)(sampleHz_ ? sampleHz_ : (uint32_t)AUDIO_SAMPLE_HZ);
    const float rampStep = 1.0f / (0.012f * sr);  // ~12 ms full-scale ramp
    const float volTarget = volTarget_.load(std::memory_order_relaxed);
    float peak = 0.0f;

    for (size_t f = 0; f < frameCount; ++f) {
      float mix = 0.0f;
      for (int v = 0; v < kVoices; ++v) {
        if (!voices_[v].active) continue;
        mix += renderVoiceSample(voices_[v]);
        voiceAge_[v]++;
      }
      mix += musicBox_.nextSample();

      mix = eq_.process(mix);

      if (volNow_ < volTarget) {
        volNow_ += rampStep;
        if (volNow_ > volTarget) volNow_ = volTarget;
      } else if (volNow_ > volTarget) {
        volNow_ -= rampStep;
        if (volNow_ < volTarget) volNow_ = volTarget;
      }

      float s = mix * volNow_;
      s *= 0.85f;  // USB 5 V brownout headroom before the limiter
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
    peak_.store(peak, std::memory_order_relaxed);
    melodyPlaying_.store(musicBox_.isPlaying(), std::memory_order_relaxed);
    int live = 0;
    for (int i = 0; i < kVoices; ++i) {
      if (voices_[i].active) ++live;
    }
    activeVoiceCount_.store(live, std::memory_order_relaxed);
    recordBlockStats(interleavedStereo, frameCount);
  }

  int activeVoiceCount() const {
    return activeVoiceCount_.load(std::memory_order_relaxed);
  }

  uint32_t totalTriggered() const {
    return triggered_.load(std::memory_order_relaxed);
  }

  float peakLevel() const { return peak_.load(std::memory_order_relaxed); }

  const BlockStats &lastBlockStats() const { return lastStats_; }

  I2sAudioOut &output() { return out_; }
  const I2sAudioOut &output() const { return out_; }

private:
  static constexpr uint8_t kMelodyOpNone = 0;
  static constexpr uint8_t kMelodyOpPlay = 1;
  static constexpr uint8_t kMelodyOpStop = 2;

  struct PlayCmd {
    SfxId id;
    float gain;
    float pitchScale;
  };

  void clearBlockStats() {
    lastStats_.rms = 0.0f;
    lastStats_.peak = 0.0f;
    lastStats_.dcOffset = 0.0f;
    lastStats_.zeroCrossRate = 0.0f;
    lastStats_.clipCount = 0;
    lastStats_.samples = 0;
  }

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

  void drainMelodyCommand() {
    const uint8_t op = melodyOp_.exchange(kMelodyOpNone, std::memory_order_acq_rel);
    if (op == kMelodyOpStop) {
      musicBox_.stop();
      melodyPlaying_.store(false, std::memory_order_relaxed);
      return;
    }
    if (op == kMelodyOpPlay) {
      const MelodyId id = (MelodyId)melodyId_.load(std::memory_order_relaxed);
      const uint32_t milli = melodyGainMilli_.load(std::memory_order_relaxed);
      const float gain = (float)milli / 1000.0f;
      musicBox_.start(id, gain);
      melodyPlaying_.store(musicBox_.isPlaying(), std::memory_order_relaxed);
    }
  }

  void applyEqEnable() {
    const bool want = eqEnabled_.load(std::memory_order_relaxed);
    if (want != eq_.enabled()) eq_.setEnabled(want);
  }

  void recordBlockStats(const int16_t *interleavedStereo, size_t frameCount) {
    float *mono = diagMono_;
    size_t offset = 0;
    AudioSignalStats combined;
    combined.rms = 0.0f;
    combined.peak = 0.0f;
    combined.dcOffset = 0.0f;
    combined.zeroCrossRate = 0.0f;
    combined.clipCount = 0;
    combined.samples = 0;

    double sum = 0.0;
    double sumSq = 0.0;
    float peak = 0.0f;
    uint32_t clips = 0;
    uint32_t crossings = 0;
    uint32_t total = 0;
    float prev = 0.0f;
    bool havePrev = false;

    while (offset < frameCount) {
      size_t n = frameCount - offset;
      if (n > (size_t)kBlockFrames) n = (size_t)kBlockFrames;
      for (size_t i = 0; i < n; ++i) {
        // Lightweight mono stride: left channel (L == R on this mixer).
        mono[i] = (float)interleavedStereo[(offset + i) * 2u] / 32768.0f;
      }
      const AudioSignalStats chunk = AudioDiagnostics::analyzeBlock(mono, n);
      if (chunk.peak > peak) peak = chunk.peak;
      clips += chunk.clipCount;
      sum += (double)chunk.dcOffset * (double)chunk.samples;
      sumSq += (double)chunk.rms * (double)chunk.rms * (double)chunk.samples;
      if (n > 0) {
        if (havePrev) {
          const bool prevNeg = prev < 0.0f;
          const bool curNeg = mono[0] < 0.0f;
          if (prevNeg != curNeg) ++crossings;
        }
        if (n > 1) {
          crossings += (uint32_t)(chunk.zeroCrossRate * (float)(n - 1u) + 0.5f);
        }
        prev = mono[n - 1u];
        havePrev = true;
      }
      total += chunk.samples;
      offset += n;
    }

    combined.samples = total;
    if (total > 0u) {
      combined.dcOffset = (float)(sum / (double)total);
      combined.rms = (float)sqrt(sumSq / (double)total);
      combined.peak = peak;
      combined.clipCount = clips;
      combined.zeroCrossRate =
          (total > 1u) ? ((float)crossings / (float)(total - 1u)) : 0.0f;
    }
    lastStats_ = combined;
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
    uint32_t blocksSinceYield = 0;
    for (;;) {
      renderBlock(taskBlock_, kBlockFrames);
      const bool wrote = out_.writeStereoBlock(taskBlock_, kBlockFrames);
      const bool silent = peak_.load(std::memory_order_relaxed) <= 0.0f;
      ++blocksSinceYield;
      if (!wrote || silent || blocksSinceYield >= 8u) {
        blocksSinceYield = 0;
        vTaskDelay(1);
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
  std::atomic<int> volPct_;
  std::atomic<bool> muted_;
  float volNow_;
  std::atomic<float> volTarget_;
  std::atomic<float> peak_;
  std::atomic<int> activeVoiceCount_;
  std::atomic<uint32_t> triggered_;
  std::atomic<uint32_t> writeIdx_;
  std::atomic<uint32_t> readIdx_;
  SmallSpeakerEq eq_;
  MusicBoxSequencer musicBox_;
  BlockStats lastStats_;
  std::atomic<bool> eqEnabled_;
  std::atomic<uint8_t> melodyOp_;
  std::atomic<uint8_t> melodyId_;
  std::atomic<uint32_t> melodyGainMilli_;
  std::atomic<bool> melodyPlaying_;
  int16_t taskBlock_[kBlockFrames * 2u];
  float diagMono_[kBlockFrames];
#ifdef ARDUINO
  TaskHandle_t task_;
#endif
};

}  // namespace totoro
