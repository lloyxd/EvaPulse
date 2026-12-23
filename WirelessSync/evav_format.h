#pragma once
#include <stdint.h>
#include <stddef.h>

// Self-contained EvaPulse MJPEG container (.evav) header layout (16 bytes LE):
//   0..3:   "EVAV" magic
//   4..5:   uint16_t version (1)
//   6..7:   uint16_t width
//   8..9:   uint16_t height
//   10..11: uint16_t fps
//   12..15: uint32_t frameCount
// Followed by (frameCount + 1) uint32_t LE byte offsets, then raw baseline JPEGs.

static constexpr size_t EVAV_HEADER_SIZE = 16;
static constexpr uint16_t EVAV_VERSION   = 1;

struct EvavHeader {
  uint16_t version;
  uint16_t width;
  uint16_t height;
  uint16_t fps;
  uint32_t frameCount;
};

static inline uint16_t readU16LE(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t readU32LE(const uint8_t *p) {
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static inline bool parseEvavHeader(const uint8_t *buf, size_t len, EvavHeader &out) {
  if (!buf || len < EVAV_HEADER_SIZE) return false;
  if (buf[0] != 'E' || buf[1] != 'V' || buf[2] != 'A' || buf[3] != 'V') return false;
  out.version    = readU16LE(buf + 4);
  out.width      = readU16LE(buf + 6);
  out.height     = readU16LE(buf + 8);
  out.fps        = readU16LE(buf + 10);
  out.frameCount = readU32LE(buf + 12);
  return (out.version == EVAV_VERSION && out.frameCount > 0);
}
