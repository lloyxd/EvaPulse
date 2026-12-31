/*
  EvaPulse RoboEyesBuddy — 4-voice MAX98357A I2S mixer.
  ESP-IDF 5.x i2s_std on Core 0, lock-free SPSC play queue, host-testable
  renderBlock(). Portable C++17; hardware path is compiled only under ARDUINO.
*/
#pragma once

#include "robo_sfx_bank.h"
#include "../board_pins.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#ifdef ARDUINO
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#else
#include <chrono>
#endif

namespace roboeyes {

class RoboAudio {
 public:
  static constexpr uint32_t kSampleHz = AUDIO_SAMPLE_HZ;
  static constexpr int kVoiceCount = 4;
  static constexpr int kQueueSize = 16;
  static constexpr uint32_t kDupGuardMs = 45;
  static constexpr float kUsbHeadroom = 0.85f;
  static constexpr uint32_t kTaskStackBytes = 6144;
  static constexpr unsigned kTaskPrio = 2;
  static constexpr size_t kTaskBlockSamples = 512;  // interleaved stereo int16
  static constexpr size_t kTaskFrames = kTaskBlockSamples / 2u;

  RoboAudio() { resetState(); }

  RoboAudio(const RoboAudio &) = delete;
  RoboAudio &operator=(const RoboAudio &) = delete;

  ~RoboAudio() { end(); }

  bool begin() {
    if (started_.load(std::memory_order_acquire)) {
      return true;
    }
    resetState();
    volumeTarget_.store(static_cast<float>(AUDIO_INIT_VOL) / 100.0f,
                        std::memory_order_relaxed);
    volumePercent_.store(static_cast<uint8_t>(AUDIO_INIT_VOL),
                         std::memory_order_relaxed);
    prepareSpeakerEq();

#ifdef ARDUINO
    i2s_chan_config_t chanCfg =
        I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chanCfg.dma_desc_num = 6;
    chanCfg.dma_frame_num = 256;
    chanCfg.auto_clear = true;
    if (i2s_new_channel(&chanCfg, &txChan_, nullptr) != ESP_OK) {
      txChan_ = nullptr;
      return false;
    }

    i2s_std_config_t stdCfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleHz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = static_cast<gpio_num_t>(I2S_BCLK),
                .ws = static_cast<gpio_num_t>(I2S_LRC),
                .dout = static_cast<gpio_num_t>(I2S_DIN),
                .din = I2S_GPIO_UNUSED,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };
    if (i2s_channel_init_std_mode(txChan_, &stdCfg) != ESP_OK) {
      i2s_del_channel(txChan_);
      txChan_ = nullptr;
      return false;
    }
    if (i2s_channel_enable(txChan_) != ESP_OK) {
      i2s_del_channel(txChan_);
      txChan_ = nullptr;
      return false;
    }

    stopTask_.store(false, std::memory_order_release);
    const BaseType_t ok = xTaskCreatePinnedToCore(
        &RoboAudio::taskThunk, "robo_audio", kTaskStackBytes, this,
        static_cast<UBaseType_t>(kTaskPrio), &taskHandle_, 0);
    if (ok != pdPASS) {
      i2s_channel_disable(txChan_);
      i2s_del_channel(txChan_);
      txChan_ = nullptr;
      taskHandle_ = nullptr;
      return false;
    }
#endif

    started_.store(true, std::memory_order_release);
    return true;
  }

  void end() {
#ifdef ARDUINO
    stopTask_.store(true, std::memory_order_release);
    if (taskHandle_ != nullptr) {
      for (int i = 0; i < 50 && taskHandle_ != nullptr; ++i) {
        vTaskDelay(1);
      }
    }
    if (txChan_ != nullptr) {
      i2s_channel_disable(txChan_);
      i2s_del_channel(txChan_);
      txChan_ = nullptr;
    }
#endif
    started_.store(false, std::memory_order_release);
    playing_.store(false, std::memory_order_relaxed);
    activeVoiceCount_.store(0, std::memory_order_relaxed);
  }

  bool play(RoboSfx id, float gain = 1.0f, float pitchScale = 1.0f) {
    if (id == SFX_NONE || id >= SFX_COUNT) {
      return false;
    }
    gain = sanitizeGain(gain);
    pitchScale = sanitizePitch(pitchScale);

    const uint32_t now = nowMs();
    if (id == lastPlayId_ && (now - lastPlayMs_) < kDupGuardMs) {
      return false;
    }

    const uint32_t head = qHead_.load(std::memory_order_relaxed);
    const uint32_t next = (head + 1u) % static_cast<uint32_t>(kQueueSize);
    if (next == qTail_.load(std::memory_order_acquire)) {
      return false;
    }
    queue_[head].id = id;
    queue_[head].gain = gain;
    queue_[head].pitchScale = pitchScale;
    qHead_.store(next, std::memory_order_release);

    lastPlayId_ = id;
    lastPlayMs_ = now;
    playing_.store(true, std::memory_order_relaxed);
    return true;
  }

  void setVolumePercent(uint8_t percent) {
    if (percent > AUDIO_MAX_VOL) {
      percent = static_cast<uint8_t>(AUDIO_MAX_VOL);
    }
    volumePercent_.store(percent, std::memory_order_relaxed);
    volumeTarget_.store(static_cast<float>(percent) / 100.0f,
                        std::memory_order_relaxed);
  }

  void setMuted(bool muted) { muted_.store(muted, std::memory_order_relaxed); }

  bool isPlaying() const { return playing_.load(std::memory_order_relaxed); }

  uint8_t volumePercent() const {
    return volumePercent_.load(std::memory_order_relaxed);
  }

  bool isMuted() const { return muted_.load(std::memory_order_relaxed); }

  float peakLevel() const { return peakLevel_.load(std::memory_order_relaxed); }

  uint8_t activeVoiceCount() const {
    return activeVoiceCount_.load(std::memory_order_relaxed);
  }

  void renderBlock(int16_t *interleavedStereo, size_t frameCount) {
    if (interleavedStereo == nullptr || frameCount == 0u) {
      return;
    }

    drainQueue();

    const float volTarget =
        muted_.load(std::memory_order_relaxed)
            ? 0.0f
            : volumeTarget_.load(std::memory_order_relaxed);
    const float ramp =
        1.0f - std::exp(-1.0f / (0.012f * static_cast<float>(kSampleHz)));

    float peak = peakLevel_.load(std::memory_order_relaxed) * 0.92f;

    for (size_t i = 0; i < frameCount; ++i) {
      float mix = 0.0f;
      for (int v = 0; v < kVoiceCount; ++v) {
        mix += renderRoboSample(voices_[v]);
      }
      mix *= kUsbHeadroom;
      mix = processSpeakerEq(mix);

      volRamp_ += (volTarget - volRamp_) * ramp;
      mix *= volRamp_;
      mix = softLimit(mix);
      if (!std::isfinite(mix)) {
        mix = 0.0f;
      }

      const float a = std::fabs(mix);
      if (a > peak) {
        peak = a;
      }

      const int16_t pcm = static_cast<int16_t>(mix * 32767.0f);
      interleavedStereo[i * 2u] = pcm;
      interleavedStereo[i * 2u + 1u] = pcm;
    }

    uint8_t active = 0;
    for (int v = 0; v < kVoiceCount; ++v) {
      if (voices_[v].active) {
        ++active;
      }
    }
    const bool queued = qHead_.load(std::memory_order_acquire) !=
                        qTail_.load(std::memory_order_relaxed);
    activeVoiceCount_.store(active, std::memory_order_relaxed);
    playing_.store((active > 0u) || queued, std::memory_order_relaxed);
    peakLevel_.store(peak, std::memory_order_relaxed);
  }

 private:
  struct PlayCmd {
    RoboSfx id;
    float gain;
    float pitchScale;
  };

  RoboVoice voices_[kVoiceCount]{};
  PlayCmd queue_[kQueueSize]{};
  std::atomic<uint32_t> qHead_{0};
  std::atomic<uint32_t> qTail_{0};
  std::atomic<bool> started_{false};
  std::atomic<bool> playing_{false};
  std::atomic<uint8_t> volumePercent_{static_cast<uint8_t>(AUDIO_INIT_VOL)};
  std::atomic<bool> muted_{false};
  std::atomic<float> peakLevel_{0.0f};
  std::atomic<uint8_t> activeVoiceCount_{0};
  std::atomic<float> volumeTarget_{static_cast<float>(AUDIO_INIT_VOL) / 100.0f};
  float volRamp_ = static_cast<float>(AUDIO_INIT_VOL) / 100.0f;
  RoboSfx lastPlayId_ = SFX_NONE;
  uint32_t lastPlayMs_ = 0;
  int16_t taskBlock_[kTaskBlockSamples]{};

  float spB0_ = 1.0f;
  float spB1_ = 0.0f;
  float spB2_ = 0.0f;
  float spA1_ = 0.0f;
  float spA2_ = 0.0f;
  float spZ1_ = 0.0f;
  float spZ2_ = 0.0f;
  float spHpfA_ = 0.0f;
  float spHpfX_ = 0.0f;
  float spHpfY_ = 0.0f;

#ifdef ARDUINO
  i2s_chan_handle_t txChan_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;
  std::atomic<bool> stopTask_{false};
#endif

  void resetState() {
    for (int i = 0; i < kVoiceCount; ++i) {
      voices_[i] = RoboVoice{};
    }
    qHead_.store(0, std::memory_order_relaxed);
    qTail_.store(0, std::memory_order_relaxed);
    playing_.store(false, std::memory_order_relaxed);
    peakLevel_.store(0.0f, std::memory_order_relaxed);
    activeVoiceCount_.store(0, std::memory_order_relaxed);
    muted_.store(false, std::memory_order_relaxed);
    lastPlayId_ = SFX_NONE;
    lastPlayMs_ = 0;
    volRamp_ = static_cast<float>(AUDIO_INIT_VOL) / 100.0f;
    std::memset(taskBlock_, 0, sizeof(taskBlock_));
    prepareSpeakerEq();
  }

  void prepareSpeakerEq() {
    const float fs = static_cast<float>(kSampleHz);
    const float dt = 1.0f / fs;
    const float rc = 1.0f / (kRoboTwoPi * 160.0f);
    spHpfA_ = rc / (rc + dt);
    spHpfX_ = 0.0f;
    spHpfY_ = 0.0f;

    const float A = std::pow(10.0f, 3.5f / 40.0f);
    const float w0 = kRoboTwoPi * kPresenceHz / fs;
    const float cosw = std::cos(w0);
    const float sinw = std::sin(w0);
    const float alpha = sinw / (2.0f * 0.90f);
    const float b0 = 1.0f + alpha * A;
    const float b1 = -2.0f * cosw;
    const float b2 = 1.0f - alpha * A;
    const float a0 = 1.0f + alpha / A;
    const float a1 = -2.0f * cosw;
    const float a2 = 1.0f - alpha / A;
    spB0_ = b0 / a0;
    spB1_ = b1 / a0;
    spB2_ = b2 / a0;
    spA1_ = a1 / a0;
    spA2_ = a2 / a0;
    spZ1_ = 0.0f;
    spZ2_ = 0.0f;
  }

  float processSpeakerEq(float x) {
    const float hp = spHpfA_ * (spHpfY_ + x - spHpfX_);
    spHpfX_ = x;
    spHpfY_ = hp;
    const float y = spB0_ * hp + spZ1_;
    spZ1_ = spB1_ * hp - spA1_ * y + spZ2_;
    spZ2_ = spB2_ * hp - spA2_ * y;
    return y;
  }

  void drainQueue() {
    for (;;) {
      const uint32_t tail = qTail_.load(std::memory_order_relaxed);
      if (tail == qHead_.load(std::memory_order_acquire)) {
        break;
      }
      const PlayCmd cmd = queue_[tail];
      qTail_.store((tail + 1u) % static_cast<uint32_t>(kQueueSize),
                   std::memory_order_release);
      startCmd(cmd);
    }
  }

  void startCmd(const PlayCmd &cmd) {
    int slot = -1;
    uint32_t oldestAge = 0;
    int oldest = 0;
    for (int i = 0; i < kVoiceCount; ++i) {
      if (!voices_[i].active) {
        slot = i;
        break;
      }
      if (voices_[i].t >= oldestAge) {
        oldestAge = voices_[i].t;
        oldest = i;
      }
    }
    if (slot < 0) {
      slot = oldest;
    }
    startRoboVoice(voices_[slot], cmd.id, cmd.gain, kSampleHz, cmd.pitchScale);
  }

  static float sanitizeGain(float g) {
    if (!std::isfinite(g)) {
      return 1.0f;
    }
    return clampf(g, 0.0f, 2.0f);
  }

  static float sanitizePitch(float p) {
    if (!std::isfinite(p) || p <= 0.0f) {
      return 1.0f;
    }
    return clampf(p, 0.25f, 4.0f);
  }

  static uint32_t nowMs() {
#ifdef ARDUINO
    return static_cast<uint32_t>(millis());
#else
    static const std::chrono::steady_clock::time_point t0 =
        std::chrono::steady_clock::now();
    const auto dt = std::chrono::steady_clock::now() - t0;
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(dt).count());
#endif
  }

#ifdef ARDUINO
  static void taskThunk(void *arg) {
    static_cast<RoboAudio *>(arg)->taskLoop();
  }

  void taskLoop() {
    uint32_t blocks = 0;
    while (!stopTask_.load(std::memory_order_acquire)) {
      renderBlock(taskBlock_, kTaskFrames);
      size_t written = 0;
      const size_t bytes = kTaskFrames * 2u * sizeof(int16_t);
      const esp_err_t err =
          i2s_channel_write(txChan_, taskBlock_, bytes, &written, pdMS_TO_TICKS(40));
      const bool silent = !playing_.load(std::memory_order_relaxed);
      const bool failed = (err != ESP_OK) || (written != bytes);
      ++blocks;
      if (blocks >= 8u || silent || failed) {
        vTaskDelay(1);
        blocks = 0;
      }
    }
    taskHandle_ = nullptr;
    vTaskDelete(nullptr);
  }
#endif
};

}  // namespace roboeyes
