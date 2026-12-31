/*
  EvaPulse TotoroBuddy — per-strip FNV-1a dirty tracker.
  Hashes each 16px horizontal strip so unchanged sky bands can skip the
  ST7789 SPI push. 15 strips cover the 320x240 landscape frame.
*/
#pragma once

#include <stdint.h>
#include <stddef.h>

#include "../board_pins.h"

namespace totoro {

class DirtyStripTracker {
public:
  static constexpr int16_t STRIP_H = 16;
  static constexpr int STRIP_COUNT = SCREEN_H / STRIP_H;  // 15

  DirtyStripTracker() { resetState(); }

  void setEnabled(bool en) { enabled_ = en; }
  bool enabled() const { return enabled_; }

  // Call after rotation, color test, or boot so every strip is pushed once.
  void invalidateAll() {
    forceAll_ = true;
    for (int i = 0; i < STRIP_COUNT; ++i) {
      hashes_[i] = 0;
      valid_[i] = false;
    }
  }

  void beginFrame() {
    skippedLast_ = skippedThis_;
    skippedThis_ = 0;
    // Keep forceAll_ through the frame that follows invalidateAll().
    if (forceConsumed_) {
      forceAll_ = false;
      forceConsumed_ = false;
    }
  }

  uint8_t skippedLastFrame() const { return skippedLast_; }

  // Hash the composed strip in ~30 us. Returns true when the SPI push must
  // happen (content changed, tracker disabled, or forceAll_ is active).
  bool stripChanged(int stripIdx, const uint16_t *pixels, size_t count) {
    if (stripIdx < 0 || stripIdx >= STRIP_COUNT) return true;
    if (!pixels || count == 0) {
      valid_[stripIdx] = false;
      return true;
    }

    const uint32_t hash = hashStripWords(pixels, count);
    const bool same = valid_[stripIdx] && (hashes_[stripIdx] == hash);
    hashes_[stripIdx] = hash;
    valid_[stripIdx] = true;

    if (!enabled_ || forceAll_ || !same) {
      if (forceAll_) forceConsumed_ = true;
      return true;
    }

    if (skippedThis_ < 255) ++skippedThis_;
    return false;
  }

private:
  uint32_t hashes_[STRIP_COUNT];
  bool valid_[STRIP_COUNT];
  bool enabled_;
  bool forceAll_;
  bool forceConsumed_;
  uint8_t skippedThis_;
  uint8_t skippedLast_;

  void resetState() {
    enabled_ = true;
    forceAll_ = true;
    forceConsumed_ = false;
    skippedThis_ = 0;
    skippedLast_ = 0;
    for (int i = 0; i < STRIP_COUNT; ++i) {
      hashes_[i] = 0;
      valid_[i] = false;
    }
  }

  // FNV-1a over packed 32-bit words (two RGB565 pixels). Portable loads so
  // ESP32 never takes an unaligned-access fault.
  static uint32_t hashStripWords(const uint16_t *pixels, size_t count) {
    uint32_t h = 2166136261u;
    size_t i = 0;
    for (; i + 1 < count; i += 2) {
      const uint32_t word =
          (uint32_t)pixels[i] | ((uint32_t)pixels[i + 1] << 16);
      h ^= word;
      h *= 16777619u;
    }
    if (i < count) {
      h ^= (uint32_t)pixels[i];
      h *= 16777619u;
    }
    h ^= (uint32_t)count;
    h *= 16777619u;
    return h;
  }
};

}  // namespace totoro
