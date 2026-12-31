/*
  P2 host regression: gfxRoundToI16 NaN/Inf/huge clamps and RLE palette_len
  guards against out-of-range color indices.
*/
#include "app_types.h"
#include "board_pins.h"
#include "gfx/rle_sprite.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
    std::printf("  PASS  %s\n", name);
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

constexpr uint16_t kCanary = 0xC3A5;
constexpr uint16_t kBg = 0x2A55;
constexpr int kGuard = 16;

struct GuardedStrip {
  int w = 0;
  int h = 0;
  std::vector<uint16_t> mem;
  uint16_t *buf = nullptr;

  void init(int width, int height) {
    w = width;
    h = height;
    mem.assign(static_cast<size_t>(kGuard + w * h + kGuard), kCanary);
    buf = mem.data() + kGuard;
    for (int i = 0; i < w * h; ++i) buf[i] = kBg;
  }

  bool canariesIntact() const {
    for (int i = 0; i < kGuard; ++i) {
      if (mem[static_cast<size_t>(i)] != kCanary) return false;
      if (mem[static_cast<size_t>(kGuard + w * h + i)] != kCanary) return false;
    }
    return true;
  }

  int drawnCount() const {
    int n = 0;
    for (int i = 0; i < w * h; ++i) {
      if (buf[i] != kBg) ++n;
    }
    return n;
  }
};

void appendU16LE(std::vector<uint8_t> &out, uint16_t v) {
  out.push_back(static_cast<uint8_t>(v & 0xFFu));
  out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

std::vector<uint8_t> packRows(const std::vector<std::vector<uint8_t>> &rows) {
  std::vector<uint8_t> blob;
  const uint16_t tableBytes = static_cast<uint16_t>(rows.size() * 2u);
  uint16_t cursor = tableBytes;
  std::vector<uint16_t> offs;
  for (const auto &row : rows) {
    offs.push_back(cursor);
    cursor = static_cast<uint16_t>(cursor + row.size());
  }
  for (uint16_t o : offs) appendU16LE(blob, o);
  for (const auto &row : rows) blob.insert(blob.end(), row.begin(), row.end());
  return blob;
}

bool boundedI16(int16_t v) {
  const int wide = static_cast<int>(v);
  return wide >= -32768 && wide <= 32767;
}

}  // namespace

int main() {
  std::printf("P2 RLE / gfxRoundToI16 guards\n");

  const float nanV = std::numeric_limits<float>::quiet_NaN();
  const float pInf = std::numeric_limits<float>::infinity();
  const float nInf = -std::numeric_limits<float>::infinity();

  const int16_t rNan = gfxRoundToI16(nanV);
  const int16_t rPInf = gfxRoundToI16(pInf);
  const int16_t rNInf = gfxRoundToI16(nInf);
  const int16_t rHi = gfxRoundToI16(1.0e9f);
  const int16_t rLo = gfxRoundToI16(-1.0e9f);

  check(boundedI16(rNan), "gfxRoundToI16(NaN) returns a bounded int16_t");
  check(boundedI16(rPInf), "gfxRoundToI16(+Inf) returns a bounded int16_t");
  check(boundedI16(rNInf), "gfxRoundToI16(-Inf) returns a bounded int16_t");
  check(boundedI16(rHi), "gfxRoundToI16(1e9f) returns a bounded int16_t");
  check(boundedI16(rLo), "gfxRoundToI16(-1e9f) returns a bounded int16_t");
  check(rNan == 0, "gfxRoundToI16(NaN) sanitizes to 0");
  check(rPInf == 0, "gfxRoundToI16(+Inf) sanitizes to 0");
  check(rNInf == 0, "gfxRoundToI16(-Inf) sanitizes to 0");
  check(rHi <= 32000 && rHi >= 31999, "gfxRoundToI16(1e9f) clamps near +32000");
  check(rLo >= -32000 && rLo <= -31999, "gfxRoundToI16(-1e9f) clamps near -32000");

  // Tiny 4-entry palette with canaries so an OOB palette write/read setup is obvious.
  uint16_t palMem[4 + kGuard * 2];
  for (int i = 0; i < 4 + kGuard * 2; ++i) palMem[i] = kCanary;
  uint16_t *pal = palMem + kGuard;
  pal[0] = rgb565BE(0, 0, 0);
  pal[1] = rgb565BE(255, 0, 0);
  pal[2] = rgb565BE(0, 255, 0);
  pal[3] = rgb565BE(0, 0, 255);

  PackedCharDesc ch{};
  ch.frame_w = 8;
  ch.frame_h = 4;
  ch.foot_y = 3;
  ch.body_half_w = 3;
  ch.body_h = 3;
  ch.palette_len = 4;
  ch.palette_off = 0;

  PackedFrameDesc frame{};
  frame.data_offset = 0;
  frame.row_table_off = 0;
  frame.bbox_x = 0;
  frame.bbox_y = 0;
  frame.bbox_w = 8;
  frame.bbox_h = 2;

  // Solid run colorIdx=7 (>= palette_len) and literal run with 9 and 200.
  const std::vector<std::vector<uint8_t>> rows = {
      {0x83, 0x07, 0x00},
      {0xC3, 0x09, 0xC8, 0x01, 0x07, 0x00},
  };
  const std::vector<uint8_t> blob = packRows(rows);

  GuardedStrip strip;
  strip.init(SCREEN_W, 16);
  blitRleSpriteToStrip(strip.buf, 0, 16, SCREEN_W, blob.data(), frame, ch, pal,
                       40.0f, 8.0f, false, 1.0f, 0.0f, 0,
                       static_cast<uint32_t>(blob.size()));
  check(strip.canariesIntact(),
        "out-of-range palette indices do not smash strip canaries");

  bool palCanaryOk = true;
  for (int i = 0; i < kGuard; ++i) {
    if (palMem[i] != kCanary) palCanaryOk = false;
    if (palMem[kGuard + 4 + i] != kCanary) palCanaryOk = false;
  }
  check(palCanaryOk, "tiny 4-entry palette canaries stay intact");
  check(pal[1] == rgb565BE(255, 0, 0) && pal[3] == rgb565BE(0, 0, 255),
        "in-range palette entries are unchanged");

  // Valid index 1 on a later blit still draws, proving the decoder stayed alive.
  const std::vector<std::vector<uint8_t>> okRows = {
      {0x83, 0x01, 0x00},
      {0xC1, 0x02, 0x03, 0x00},
  };
  const std::vector<uint8_t> okBlob = packRows(okRows);
  strip.init(SCREEN_W, 16);
  blitRleSpriteToStrip(strip.buf, 0, 16, SCREEN_W, okBlob.data(), frame, ch, pal,
                       40.0f, 8.0f, false, 1.0f, 0.0f, 0,
                       static_cast<uint32_t>(okBlob.size()));
  check(strip.canariesIntact(), "in-range palette blit keeps strip canaries");
  check(strip.drawnCount() > 0, "in-range palette indices still draw pixels");

  // Direct row blit with a hostile solid index against paletteLen=4.
  strip.init(SCREEN_W, 16);
  const uint8_t hostileSolid[] = {0x87, 0xFF, 0x00};
  blitRleRowToStrip(strip.buf, 0, 16, SCREEN_W, hostileSolid, 8, pal, 4, 0, 0, 0,
                    8, false, 0);
  check(strip.canariesIntact() && strip.drawnCount() == 0,
        "solid run with colorIdx >= palette_len is skipped");

  const uint8_t hostileLit[] = {0xC2, 0x04, 0x05, 0xFE, 0x00};
  blitRleRowToStrip(strip.buf, 0, 16, SCREEN_W, hostileLit, 8, pal, 4, 1, 0, 0, 8,
                    false, 0);
  check(strip.canariesIntact() && strip.drawnCount() == 0,
        "literal run with colorIdx >= palette_len is skipped");

  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  std::printf("test_p2_rle_guards: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
