/*
  Adversarial host tests for the TotoroBuddy RLE strip blitter.
  Uses canary-guarded buffers to catch OOB writes.
*/
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "app_types.h"
#include "board_pins.h"
#include "gfx/rle_sprite.h"

using namespace totoro;

static int gPass = 0;
static int gFail = 0;

#define CHECK(cond, name)                                                      \
  do {                                                                         \
    if (cond) {                                                                \
      ++gPass;                                                                 \
    } else {                                                                   \
      ++gFail;                                                                 \
      std::printf("FAIL: %s  (%s:%d)\n", name, __FILE__, __LINE__);             \
    }                                                                          \
  } while (0)

static constexpr uint16_t kCanary = 0xC3A5;
static constexpr uint16_t kBg = 0x2A55;
static constexpr int kGuard = 32;
static constexpr int16_t kStripH = 16;
static constexpr int kStripCount = (SCREEN_H + kStripH - 1) / kStripH;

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
    reset();
  }

  void reset() {
    for (int i = 0; i < kGuard; ++i) {
      mem[static_cast<size_t>(i)] = kCanary;
      mem[static_cast<size_t>(kGuard + w * h + i)] = kCanary;
    }
    std::fill(buf, buf + w * h, kBg);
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

struct SynthSprite {
  std::vector<uint8_t> blob;
  PackedFrameDesc frame{};
  PackedCharDesc ch{};
  uint16_t pal[8]{};
};

static void appendU16LE(std::vector<uint8_t> &out, uint16_t v) {
  out.push_back(static_cast<uint8_t>(v & 0xFFu));
  out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

static std::vector<uint8_t> packRows(const std::vector<std::vector<uint8_t>> &rows) {
  std::vector<uint8_t> blob;
  const uint16_t tableBytes = static_cast<uint16_t>(rows.size() * 2u);
  uint16_t cursor = tableBytes;
  std::vector<uint16_t> offs;
  offs.reserve(rows.size());
  for (const auto &row : rows) {
    offs.push_back(cursor);
    cursor = static_cast<uint16_t>(cursor + row.size());
  }
  for (uint16_t o : offs) appendU16LE(blob, o);
  for (const auto &row : rows) blob.insert(blob.end(), row.begin(), row.end());
  return blob;
}

static void fillPalette(SynthSprite &s) {
  s.pal[0] = rgb565BE(0, 0, 0);
  s.pal[1] = rgb565BE(255, 0, 0);
  s.pal[2] = rgb565BE(0, 255, 0);
  s.pal[3] = rgb565BE(0, 0, 255);
  s.ch.palette_len = 4;
  s.ch.palette_off = 0;
}

static SynthSprite makeEmptySprite() {
  SynthSprite s;
  s.blob = {0x00};
  s.frame.data_offset = 0;
  s.frame.row_table_off = 0;
  s.frame.bbox_x = 0;
  s.frame.bbox_y = 0;
  s.frame.bbox_w = 0;
  s.frame.bbox_h = 0;
  s.ch.frame_w = 16;
  s.ch.frame_h = 16;
  s.ch.foot_y = 15;
  s.ch.body_half_w = 4;
  s.ch.body_h = 8;
  fillPalette(s);
  return s;
}

static SynthSprite makeOnePixelSprite() {
  SynthSprite s;
  s.blob = packRows({{0x80, 0x01, 0x00}});
  s.frame.data_offset = 0;
  s.frame.row_table_off = 0;
  s.frame.bbox_x = 0;
  s.frame.bbox_y = 0;
  s.frame.bbox_w = 1;
  s.frame.bbox_h = 1;
  s.ch.frame_w = 1;
  s.ch.frame_h = 1;
  s.ch.foot_y = 0;
  s.ch.body_half_w = 1;
  s.ch.body_h = 1;
  fillPalette(s);
  return s;
}

static SynthSprite makeMaxRunSprite(bool literal) {
  SynthSprite s;
  std::vector<uint8_t> row;
  if (literal) {
    row.push_back(0xFF);  // 64-pixel literal run
    for (int i = 0; i < 64; ++i) row.push_back(0x01);
  } else {
    row.push_back(0xBF);  // 64-pixel solid run
    row.push_back(0x02);
  }
  row.push_back(0x00);
  s.blob = packRows({row});
  s.frame.data_offset = 0;
  s.frame.row_table_off = 0;
  s.frame.bbox_x = 0;
  s.frame.bbox_y = 0;
  s.frame.bbox_w = 64;
  s.frame.bbox_h = 1;
  s.ch.frame_w = 64;
  s.ch.frame_h = 8;
  s.ch.foot_y = 7;
  s.ch.body_half_w = 20;
  s.ch.body_h = 6;
  fillPalette(s);
  return s;
}

static SynthSprite makeMarkerSprite() {
  SynthSprite s;
  const std::vector<std::vector<uint8_t>> rows = {
      {0x80, 0x01, 0x0E, 0x80, 0x02, 0x00},
      {0x81, 0x03, 0x0E, 0x00},
      {0x8F, 0x01, 0x00},
      {0xC3, 0x01, 0x02, 0x03, 0x01, 0x0C, 0x00},
  };
  s.blob = packRows(rows);
  s.frame.data_offset = 0;
  s.frame.row_table_off = 0;
  s.frame.bbox_x = 0;
  s.frame.bbox_y = 0;
  s.frame.bbox_w = 16;
  s.frame.bbox_h = 4;
  s.ch.frame_w = 16;
  s.ch.frame_h = 8;
  s.ch.foot_y = 7;
  s.ch.body_half_w = 6;
  s.ch.body_h = 6;
  fillPalette(s);
  return s;
}

struct BlitStats {
  int drawn = 0;
  bool canaryOk = true;
};

static BlitStats blitAllStrips(const SynthSprite &s, float footX, float footY,
                               bool facingLeft, float squashY, float visualOffY,
                               uint8_t alphaMode) {
  BlitStats stats;
  GuardedStrip strip;
  for (int i = 0; i < kStripCount; ++i) {
    const int16_t y = static_cast<int16_t>(i * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = static_cast<int16_t>(SCREEN_H - y);
    strip.init(SCREEN_W, h);
    blitRleSpriteToStrip(strip.buf, y, h, SCREEN_W, s.blob.data(), s.frame, s.ch,
                         s.pal, footX, footY, facingLeft, squashY, visualOffY,
                         alphaMode);
    if (!strip.canariesIntact()) stats.canaryOk = false;
    stats.drawn += strip.drawnCount();
  }
  return stats;
}

static void testEmptyBbox() {
  const SynthSprite s = makeEmptySprite();
  const BlitStats st = blitAllStrips(s, 160.0f, 200.0f, false, 1.0f, 0.0f, 0);
  CHECK(st.canaryOk, "empty 0x0 bbox leaves canaries intact");
  CHECK(st.drawn == 0, "empty 0x0 bbox draws no pixels");

  SynthSprite w0 = makeOnePixelSprite();
  w0.frame.bbox_w = 0;
  const BlitStats stW = blitAllStrips(w0, 40.0f, 40.0f, false, 1.0f, 0.0f, 0);
  CHECK(stW.canaryOk && stW.drawn == 0, "bbox_w==0 is a no-op");

  SynthSprite h0 = makeOnePixelSprite();
  h0.frame.bbox_h = 0;
  const BlitStats stH = blitAllStrips(h0, 40.0f, 40.0f, false, 1.0f, 0.0f, 0);
  CHECK(stH.canaryOk && stH.drawn == 0, "bbox_h==0 is a no-op");
}

static void testOnePixelSprite() {
  const SynthSprite s = makeOnePixelSprite();
  GuardedStrip strip;
  strip.init(SCREEN_W, kStripH);
  const int16_t stripY = 32;
  blitRleSpriteToStrip(strip.buf, stripY, kStripH, SCREEN_W, s.blob.data(),
                       s.frame, s.ch, s.pal, 10.0f, 40.0f, false, 1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact(), "1x1 sprite leaves canaries intact");
  CHECK(strip.drawnCount() == 1, "1x1 sprite draws exactly one pixel");
  const int localY = 40 - stripY;
  CHECK(strip.buf[localY * SCREEN_W + 10] == s.pal[1],
        "1x1 sprite lands at the foot coordinate");

  const BlitStats all = blitAllStrips(s, 10.0f, 40.0f, true, 1.0f, 0.0f, 0);
  CHECK(all.canaryOk, "flipped 1x1 sprite leaves canaries intact");
  CHECK(all.drawn == 1, "flipped 1x1 sprite still draws one pixel");
}

static void testMaxRuns() {
  const SynthSprite solid = makeMaxRunSprite(false);
  GuardedStrip strip;
  strip.init(SCREEN_W, kStripH);
  // foot_y=7, bbox row 0 -> destY = footY + (0-7) = 33 when footY=40
  blitRleSpriteToStrip(strip.buf, 32, kStripH, SCREEN_W, solid.blob.data(),
                       solid.frame, solid.ch, solid.pal, 160.0f, 40.0f, false,
                       1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact(), "64-pixel solid run leaves canaries intact");
  CHECK(strip.drawnCount() == 64, "64-pixel solid run draws 64 pixels");

  const int originX = 160 - (64 / 2);
  const int localY = 33 - 32;
  bool solidOk = true;
  for (int x = 0; x < 64; ++x) {
    if (strip.buf[localY * SCREEN_W + originX + x] != solid.pal[2]) solidOk = false;
  }
  CHECK(solidOk, "64-pixel solid run paints the expected color");

  const SynthSprite lit = makeMaxRunSprite(true);
  strip.reset();
  blitRleSpriteToStrip(strip.buf, 32, kStripH, SCREEN_W, lit.blob.data(),
                       lit.frame, lit.ch, lit.pal, 160.0f, 40.0f, false, 1.0f,
                       0.0f, 0);
  CHECK(strip.canariesIntact(), "64-pixel literal run leaves canaries intact");
  CHECK(strip.drawnCount() == 64, "64-pixel literal run draws 64 pixels");
  bool litOk = true;
  for (int x = 0; x < 64; ++x) {
    if (strip.buf[localY * SCREEN_W + originX + x] != lit.pal[1]) litOk = false;
  }
  CHECK(litOk, "64-pixel literal run paints the expected color");

  const BlitStats flipped = blitAllStrips(solid, 160.0f, 40.0f, true, 1.0f, 0.0f, 0);
  CHECK(flipped.canaryOk, "flipped 64-pixel solid run leaves canaries intact");
  CHECK(flipped.drawn == 64, "flipped 64-pixel solid run still draws 64 pixels");
}

static void testExtremeSquash() {
  const SynthSprite s = makeMarkerSprite();
  const BlitStats squashed = blitAllStrips(s, 160.0f, 180.0f, false, 0.25f, 0.0f, 0);
  CHECK(squashed.canaryOk, "squash 0.25 leaves canaries intact");
  CHECK(squashed.drawn > 0, "squash 0.25 still draws pixels");

  const BlitStats stretched = blitAllStrips(s, 160.0f, 180.0f, false, 2.5f, 0.0f, 0);
  CHECK(stretched.canaryOk, "squash 2.5 leaves canaries intact");
  CHECK(stretched.drawn > squashed.drawn, "squash 2.5 covers more pixels than 0.25");

  const BlitStats under = blitAllStrips(s, 160.0f, 180.0f, false, 0.01f, 0.0f, 0);
  CHECK(under.canaryOk, "squash below clamp leaves canaries intact");
  const BlitStats over = blitAllStrips(s, 160.0f, 180.0f, false, 9.0f, 0.0f, 0);
  CHECK(over.canaryOk, "squash above clamp leaves canaries intact");
}

static void testExtremeOffscreen() {
  const SynthSprite s = makeMarkerSprite();
  const float xs[] = {-1000.0f, 1000.0f};
  const float ys[] = {-500.0f, 500.0f};
  for (float x : xs) {
    const BlitStats st = blitAllStrips(s, x, 120.0f, false, 1.0f, 0.0f, 0);
    CHECK(st.canaryOk, "extreme X placement leaves canaries intact");
    CHECK(st.drawn == 0, "extreme X placement draws nothing on-screen");
  }
  for (float y : ys) {
    const BlitStats st = blitAllStrips(s, 160.0f, y, false, 1.0f, 0.0f, 0);
    CHECK(st.canaryOk, "extreme Y placement leaves canaries intact");
    CHECK(st.drawn == 0, "extreme Y placement draws nothing on-screen");
  }

  const BlitStats combo =
      blitAllStrips(s, -1000.0f, -500.0f, true, 2.5f, 0.0f, 1);
  CHECK(combo.canaryOk, "combined extreme offscreen blit leaves canaries intact");
  CHECK(combo.drawn == 0, "combined extreme offscreen blit draws nothing");
}

static void testFlippedDitheredSquashed() {
  const SynthSprite s = makeMarkerSprite();
  const BlitStats plain = blitAllStrips(s, 160.0f, 180.0f, false, 1.0f, 0.0f, 0);
  const BlitStats combo =
      blitAllStrips(s, 160.0f, 180.0f, true, 0.25f, -3.0f, 1);
  CHECK(plain.canaryOk, "baseline marker blit leaves canaries intact");
  CHECK(combo.canaryOk, "flipped+dithered+squashed blit leaves canaries intact");
  CHECK(combo.drawn > 0, "flipped+dithered+squashed blit still draws pixels");
  CHECK(combo.drawn < plain.drawn,
        "dither+squash draws fewer pixels than the opaque baseline");

  const BlitStats stretch =
      blitAllStrips(s, 8.0f, 20.0f, true, 2.5f, 4.0f, 1);
  CHECK(stretch.canaryOk,
        "flipped+dithered+stretched near the top-left leaves canaries intact");
}

static void testNullPointerSafety() {
  const SynthSprite s = makeMarkerSprite();
  GuardedStrip strip;
  strip.init(SCREEN_W, kStripH);

  blitRleSpriteToStrip(nullptr, 0, kStripH, SCREEN_W, s.blob.data(), s.frame,
                       s.ch, s.pal, 160.0f, 12.0f, false, 1.0f, 0.0f, 0);
  CHECK(true, "null strip buffer does not crash");

  blitRleSpriteToStrip(strip.buf, 0, kStripH, SCREEN_W, nullptr, s.frame, s.ch,
                       s.pal, 160.0f, 12.0f, false, 1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact() && strip.drawnCount() == 0,
        "null blob is a no-op");

  blitRleSpriteToStrip(strip.buf, 0, kStripH, SCREEN_W, s.blob.data(), s.frame,
                       s.ch, nullptr, 160.0f, 12.0f, false, 1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact() && strip.drawnCount() == 0,
        "null palette is a no-op");

  blitRleRowToStrip(nullptr, 0, kStripH, SCREEN_W, s.blob.data() + 2, s.frame.bbox_w,
                    s.pal, s.ch.palette_len, 0, 0, 0, s.ch.frame_w, false, 0);
  CHECK(true, "null row destination does not crash");

  blitRleRowToStrip(strip.buf, 0, kStripH, SCREEN_W, nullptr, s.frame.bbox_w,
                    s.pal, s.ch.palette_len, 0, 0, 0, s.ch.frame_w, false, 0);
  CHECK(strip.canariesIntact() && strip.drawnCount() == 0,
        "null row pointer is a no-op");

  blitRleRowToStrip(strip.buf, 0, kStripH, SCREEN_W, s.blob.data() + 2,
                    s.frame.bbox_w, nullptr, s.ch.palette_len, 0, 0, 0,
                    s.ch.frame_w, false, 0);
  CHECK(strip.canariesIntact() && strip.drawnCount() == 0,
        "null row palette is a no-op");

  blitRleSpriteToStrip(strip.buf, 0, 0, SCREEN_W, s.blob.data(), s.frame, s.ch,
                       s.pal, 160.0f, 12.0f, false, 1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact() && strip.drawnCount() == 0,
        "zero strip height is a no-op");
}

int main() {
  testEmptyBbox();
  testOnePixelSprite();
  testMaxRuns();
  testExtremeSquash();
  testExtremeOffscreen();
  testFlippedDitheredSquashed();
  testNullPointerSafety();

  const int total = gPass + gFail;
  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, total);
  std::printf("test_rle_edge_cases: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
