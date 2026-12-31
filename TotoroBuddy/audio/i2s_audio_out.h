/*
  EvaPulse TotoroBuddy — MAX98357A I2S TX via ESP-IDF 5.x native i2s_std.
  Host builds (ARDUINO undefined) compile a clean no-op stub.
*/
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../board_pins.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <driver/i2s_std.h>
#endif

namespace totoro {

class I2sAudioOut {
public:
  I2sAudioOut()
      : begun_(false), sampleHz_(AUDIO_SAMPLE_HZ)
#ifdef ARDUINO
        ,
        tx_(nullptr), enabled_(false)
#endif
  {
  }

  ~I2sAudioOut() { end(); }

  I2sAudioOut(const I2sAudioOut &) = delete;
  I2sAudioOut &operator=(const I2sAudioOut &) = delete;

  bool begin(uint32_t sampleHz = AUDIO_SAMPLE_HZ) {
    sampleHz_ = sampleHz ? sampleHz : (uint32_t)AUDIO_SAMPLE_HZ;
#ifdef ARDUINO
    if (begun_) end();

    if (AMP_SD_PIN >= 0) {
      pinMode(AMP_SD_PIN, OUTPUT);
      digitalWrite(AMP_SD_PIN, HIGH);
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 256;  // 256 / 22050 ≈ 11.6 ms per DMA chunk
    chan_cfg.auto_clear_after_cb = true;

    tx_ = nullptr;
    if (i2s_new_channel(&chan_cfg, &tx_, nullptr) != ESP_OK || tx_ == nullptr) {
      tx_ = nullptr;
      begun_ = false;
      return false;
    }

    i2s_std_config_t std_cfg = {};
    std_cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sampleHz_);
    std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                          I2S_SLOT_MODE_STEREO);
    std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    std_cfg.gpio_cfg.bclk = (gpio_num_t)I2S_BCLK;
    std_cfg.gpio_cfg.ws = (gpio_num_t)I2S_LRC;
    std_cfg.gpio_cfg.dout = (gpio_num_t)I2S_DIN;
    std_cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
    std_cfg.gpio_cfg.invert_flags.mclk_inv = 0;
    std_cfg.gpio_cfg.invert_flags.bclk_inv = 0;
    std_cfg.gpio_cfg.invert_flags.ws_inv = 0;

    if (i2s_channel_init_std_mode(tx_, &std_cfg) != ESP_OK) {
      i2s_del_channel(tx_);
      tx_ = nullptr;
      begun_ = false;
      return false;
    }
    if (i2s_channel_enable(tx_) != ESP_OK) {
      i2s_del_channel(tx_);
      tx_ = nullptr;
      begun_ = false;
      return false;
    }
    enabled_ = true;
    begun_ = true;
    return true;
#else
    begun_ = true;
    return true;
#endif
  }

  bool writeStereoBlock(const int16_t *interleavedLR, size_t frameCount) {
#ifdef ARDUINO
    if (!begun_ || tx_ == nullptr || interleavedLR == nullptr || frameCount == 0) {
      return false;
    }
    const size_t bytes = frameCount * 2u * sizeof(int16_t);
    size_t written = 0;
    const uint32_t timeoutMs = 40;
    const esp_err_t err = i2s_channel_write(tx_, interleavedLR, bytes, &written, timeoutMs);
    return err == ESP_OK && written == bytes;
#else
    (void)interleavedLR;
    (void)frameCount;
    return begun_;
#endif
  }

  void end() {
#ifdef ARDUINO
    if (tx_ != nullptr) {
      if (enabled_) {
        i2s_channel_disable(tx_);
        enabled_ = false;
      }
      i2s_del_channel(tx_);
      tx_ = nullptr;
    }
    if (AMP_SD_PIN >= 0) {
      digitalWrite(AMP_SD_PIN, LOW);
    }
#endif
    begun_ = false;
  }

  bool isBegun() const { return begun_; }
  uint32_t sampleHz() const { return sampleHz_; }

private:
  bool begun_;
  uint32_t sampleHz_;
#ifdef ARDUINO
  i2s_chan_handle_t tx_;
  bool enabled_;
#endif
};

}  // namespace totoro
