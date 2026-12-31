/*
  Host C++17 tests for TotoroBuddy RLE codec, strip blitter, and real
  LinkClick sprite frames. Standalone: load TotoroBuddy/src/sprites.rle
  from disk rather than linking the firmware blob.
*/
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "app_types.h"
#include "board_pins.h"
#include "gfx/rle_sprite.h"
#include "sprites_meta.h"

// sprites_meta.h declares firmware blob symbols; this host test loads the
// binary from disk, so provide dummy definitions to satisfy the linker.
extern "C" {
const uint8_t sprites_rle_blob[1] = {0};
const uint8_t sprites_rle_blob_end[1] = {0};
}

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char *expr, const char *file, int line) {
  if (cond) {
    ++g_pass;
  } else {
    ++g_fail;
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
  }
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

constexpr uint16_t kCanary = 0xC3A5;
constexpr uint16_t kBg = 0x2A55;
constexpr int kGuard = 32;
constexpr int16_t kStripH = 16;
constexpr int kStripCount = (SCREEN_H + kStripH - 1) / kStripH;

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

  uint16_t at(int x, int y) const {
    return buf[y * w + x];
  }
};

uint16_t expectedRgb565BE(uint8_t r, uint8_t g, uint8_t b) {
  const uint16_t le =
      static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
  return static_cast<uint16_t>((le >> 8) | (le << 8));
}

void unpackBE(uint16_t be, int &r, int &g, int &b) {
  const uint16_t le = totoro::swap16(be);
  r = (le >> 11) & 0x1F;
  g = (le >> 5) & 0x3F;
  b = le & 0x1F;
}

void appendU16LE(std::vector<uint8_t> &out, uint16_t v) {
  out.push_back(static_cast<uint8_t>(v & 0xFFu));
  out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

std::vector<uint8_t> packRows(const std::vector<std::vector<uint8_t>> &rows) {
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

struct SynthSprite {
  std::vector<uint8_t> blob;
  totoro::PackedFrameDesc frame{};
  totoro::PackedCharDesc ch{};
  uint16_t pal[8]{};
};

SynthSprite makeOpcodeSprite() {
  SynthSprite s;
  // 16x4 bbox covering the top of a 16x8 canonical canvas.
  // Row 0: skip + solid runs
  // Row 1: literal run + skip
  // Row 2: skip + 1px solid + 1px literal + skip
  // Row 3: full-width solid run
  const std::vector<std::vector<uint8_t>> rows = {
      {0x04, 0x83, 0x01, 0x04, 0x83, 0x02, 0x00},
      {0xC3, 0x01, 0x02, 0x03, 0x01, 0x0C, 0x00},
      {0x02, 0x80, 0x03, 0xC0, 0x02, 0x0C, 0x00},
      {0x8F, 0x01, 0x00},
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
  s.ch.palette_len = 4;
  s.ch.palette_off = 0;
  s.pal[0] = totoro::rgb565BE(0, 0, 0);
  s.pal[1] = totoro::rgb565BE(255, 0, 0);
  s.pal[2] = totoro::rgb565BE(0, 255, 0);
  s.pal[3] = totoro::rgb565BE(0, 0, 255);
  return s;
}

SynthSprite makeMarkerSprite() {
  // Unique left-edge marker so horizontal flip is easy to verify.
  SynthSprite s;
  const std::vector<std::vector<uint8_t>> rows = {
      {0x80, 0x01, 0x0E, 0x80, 0x02, 0x00},  // red at x=0, green at x=15
      {0x81, 0x03, 0x0E, 0x00},              // two blue pixels at x=0,1
  };
  s.blob = packRows(rows);
  s.frame.data_offset = 0;
  s.frame.row_table_off = 0;
  s.frame.bbox_x = 0;
  s.frame.bbox_y = 0;
  s.frame.bbox_w = 16;
  s.frame.bbox_h = 2;
  s.ch.frame_w = 16;
  s.ch.frame_h = 4;
  s.ch.foot_y = 3;
  s.ch.body_half_w = 6;
  s.ch.body_h = 3;
  s.ch.palette_len = 4;
  s.ch.palette_off = 0;
  s.pal[0] = totoro::rgb565BE(0, 0, 0);
  s.pal[1] = totoro::rgb565BE(255, 0, 0);
  s.pal[2] = totoro::rgb565BE(0, 255, 0);
  s.pal[3] = totoro::rgb565BE(0, 0, 255);
  return s;
}

void blitSynth(GuardedStrip &strip, int16_t stripY, int16_t stripH,
               const SynthSprite &s, float footX, float footY, bool facingLeft,
               float squashY, float visualOffY, uint8_t alphaMode) {
  totoro::blitRleSpriteToStrip(strip.buf, stripY, stripH, SCREEN_W, s.blob.data(),
                               s.frame, s.ch, s.pal, footX, footY, facingLeft,
                               squashY, visualOffY, alphaMode);
}

int blitSynthAllStrips(const SynthSprite &s, float footX, float footY,
                       bool facingLeft, float squashY, float visualOffY,
                       uint8_t alphaMode, bool *canaryOk) {
  int drawn = 0;
  bool ok = true;
  GuardedStrip strip;
  for (int i = 0; i < kStripCount; ++i) {
    const int16_t y = static_cast<int16_t>(i * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = static_cast<int16_t>(SCREEN_H - y);
    strip.init(SCREEN_W, h);
    blitSynth(strip, y, h, s, footX, footY, facingLeft, squashY, visualOffY,
              alphaMode);
    if (!strip.canariesIntact()) ok = false;
    drawn += strip.drawnCount();
  }
  if (canaryOk) *canaryOk = ok;
  return drawn;
}

bool loadFile(const std::string &path, std::vector<uint8_t> &out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff n = in.tellg();
  if (n <= 0) return false;
  in.seekg(0, std::ios::beg);
  out.resize(static_cast<size_t>(n));
  in.read(reinterpret_cast<char *>(out.data()), n);
  return static_cast<bool>(in) || in.eof();
}

bool loadSpritesRle(std::vector<uint8_t> &out) {
  const char *candidates[] = {
      "TotoroBuddy/src/sprites.rle",
      "src/sprites.rle",
      "../src/sprites.rle",
      "TotoroBuddy\\src\\sprites.rle",
  };
  for (const char *p : candidates) {
    if (loadFile(p, out)) return true;
  }
  return false;
}

totoro::CharId charForFrame(uint16_t frameIndex) {
  for (int c = 0; c < totoro::CHAR_COUNT; ++c) {
    uint16_t lo = 0xFFFFu;
    uint16_t hi = 0;
    for (int a = 0; a < totoro::ANIM_SLOT_COUNT; ++a) {
      const totoro::PackedAnimDesc &ad = totoro::sprites_anims[c][a];
      if (ad.frame_count == 0) continue;
      if (ad.start_frame < lo) lo = ad.start_frame;
      const uint16_t end =
          static_cast<uint16_t>(ad.start_frame + ad.frame_count - 1);
      if (end > hi) hi = end;
    }
    if (frameIndex >= lo && frameIndex <= hi) {
      return static_cast<totoro::CharId>(c);
    }
  }
  return totoro::CHAR_BIG;
}

bool frameOffsetsSafe(const std::vector<uint8_t> &blob,
                      const totoro::PackedFrameDesc &fr) {
  if (fr.bbox_w == 0 || fr.bbox_h == 0) return true;
  const size_t tableAt =
      static_cast<size_t>(fr.data_offset) + static_cast<size_t>(fr.row_table_off);
  const size_t tableBytes = static_cast<size_t>(fr.bbox_h) * 2u;
  if (tableAt + tableBytes > blob.size()) return false;
  for (uint8_t r = 0; r < fr.bbox_h; ++r) {
    const uint16_t rowOff =
        totoro::readU16LE(blob.data() + tableAt + static_cast<size_t>(r) * 2u);
    const size_t rowAt = static_cast<size_t>(fr.data_offset) + rowOff;
    if (rowAt >= blob.size()) return false;
  }
  return true;
}

void testRgb565BE() {
  CHECK(totoro::rgb565BE(255, 0, 0) == 0x00F8);
  CHECK(totoro::rgb565BE(0, 255, 0) == 0xE007);
  CHECK(totoro::rgb565BE(0, 0, 255) == 0x1F00);
  CHECK(totoro::rgb565BE(255, 255, 255) == 0xFFFF);
  CHECK(totoro::rgb565BE(0, 0, 0) == 0x0000);

  CHECK(totoro::rgb565BE(128, 128, 128) == 0x1084);
  CHECK(totoro::rgb565BE(64, 128, 192) == 0x1844);
  CHECK(totoro::rgb565BE(255, 128, 0) == 0x00FC);
  CHECK(totoro::rgb565BE(16, 32, 48) == 0x0611);
  CHECK(totoro::rgb565BE(192, 64, 32) == 0x04C2);

  CHECK(totoro::rgb565BE(255, 0, 0) == expectedRgb565BE(255, 0, 0));
  CHECK(totoro::rgb565BE(0, 255, 0) == expectedRgb565BE(0, 255, 0));
  CHECK(totoro::rgb565BE(0, 0, 255) == expectedRgb565BE(0, 0, 255));
  CHECK(totoro::rgb565BE(128, 128, 128) == expectedRgb565BE(128, 128, 128));
  CHECK(totoro::rgb565BE(7, 3, 7) == totoro::rgb565BE(0, 0, 0));
  CHECK(totoro::swap16(totoro::rgb565BE(255, 0, 0)) == 0xF800);
  CHECK(totoro::swap16(totoro::rgb565BE(0, 255, 0)) == 0x07E0);
  CHECK(totoro::swap16(totoro::rgb565BE(0, 0, 255)) == 0x001F);
}

void testBlendBE() {
  const uint16_t dst = totoro::rgb565BE(16, 32, 48);
  const uint16_t src = totoro::rgb565BE(240, 200, 80);
  CHECK(totoro::blendBE(dst, src, 0) == dst);
  CHECK(totoro::blendBE(dst, src, 255) == src);
  CHECK(totoro::blendBE(src, dst, 0) == src);
  CHECK(totoro::blendBE(src, dst, 255) == dst);

  const uint16_t black = totoro::rgb565BE(0, 0, 0);
  const uint16_t white = totoro::rgb565BE(255, 255, 255);
  int prevR = -1, prevG = -1, prevB = -1;
  bool mono = true;
  for (int a = 0; a <= 255; a += 5) {
    const uint16_t mixed =
        totoro::blendBE(black, white, static_cast<uint8_t>(a));
    int r = 0, g = 0, b = 0;
    unpackBE(mixed, r, g, b);
    if (a == 0) {
      CHECK(mixed == black);
    }
    if (a >= 255) {
      CHECK(mixed == white);
    }
    if (prevR >= 0) {
      if (r < prevR || g < prevG || b < prevB) mono = false;
    }
    prevR = r;
    prevG = g;
    prevB = b;
  }
  CHECK(mono);

  const uint16_t mid = totoro::blendBE(black, white, 128);
  int mr = 0, mg = 0, mb = 0;
  unpackBE(mid, mr, mg, mb);
  CHECK(mr > 0 && mr < 31);
  CHECK(mg > 0 && mg < 63);
  CHECK(mb > 0 && mb < 31);

  const uint16_t red = totoro::rgb565BE(255, 0, 0);
  const uint16_t blue = totoro::rgb565BE(0, 0, 255);
  int pR = 32, pB = -1;
  bool rbMono = true;
  for (int a = 0; a <= 255; a += 15) {
    int r = 0, g = 0, b = 0;
    unpackBE(totoro::blendBE(red, blue, static_cast<uint8_t>(a)), r, g, b);
    if (r > pR || b < pB) rbMono = false;
    pR = r;
    pB = b;
  }
  CHECK(rbMono);
}

void testSyntheticOpcodes() {
  const SynthSprite s = makeOpcodeSprite();
  GuardedStrip strip;
  strip.init(SCREEN_W, SCREEN_H);

  const float footX = 160.0f;
  const float footY = 100.0f;
  blitSynth(strip, 0, SCREEN_H, s, footX, footY, false, 1.0f, 0.0f, 0);
  CHECK(strip.canariesIntact());

  const int16_t originX =
      static_cast<int16_t>(totoro::gfxRoundToI16(footX) - (s.ch.frame_w / 2));
  // squash=1, visualOff=0: destY = footY + (canonY - foot_y)
  const int destY0 = totoro::gfxRoundToI16(footY + (0.0f - s.ch.foot_y));
  const uint16_t red = s.pal[1];
  const uint16_t green = s.pal[2];
  const uint16_t blue = s.pal[3];

  // Row 0: skip 4, 4 red, skip 4, 4 green
  for (int x = 0; x < 4; ++x) CHECK(strip.at(originX + x, destY0) == kBg);
  for (int x = 4; x < 8; ++x) CHECK(strip.at(originX + x, destY0) == red);
  for (int x = 8; x < 12; ++x) CHECK(strip.at(originX + x, destY0) == kBg);
  for (int x = 12; x < 16; ++x) CHECK(strip.at(originX + x, destY0) == green);

  // Row 1: literal 1,2,3,1 then skip
  CHECK(strip.at(originX + 0, destY0 + 1) == red);
  CHECK(strip.at(originX + 1, destY0 + 1) == green);
  CHECK(strip.at(originX + 2, destY0 + 1) == blue);
  CHECK(strip.at(originX + 3, destY0 + 1) == red);
  for (int x = 4; x < 16; ++x) CHECK(strip.at(originX + x, destY0 + 1) == kBg);

  // Row 2: skip 2, solid blue, literal green, skip rest
  CHECK(strip.at(originX + 0, destY0 + 2) == kBg);
  CHECK(strip.at(originX + 1, destY0 + 2) == kBg);
  CHECK(strip.at(originX + 2, destY0 + 2) == blue);
  CHECK(strip.at(originX + 3, destY0 + 2) == green);
  for (int x = 4; x < 16; ++x) CHECK(strip.at(originX + x, destY0 + 2) == kBg);

  // Row 3: solid red across the bbox
  for (int x = 0; x < 16; ++x) CHECK(strip.at(originX + x, destY0 + 3) == red);

  CHECK(strip.drawnCount() == (4 + 4 + 4 + 2 + 16));

  // Direct row blit also honours EOR and skip.
  GuardedStrip rowStrip;
  rowStrip.init(SCREEN_W, 1);
  const uint8_t row[] = {0x02, 0x81, 0x02, 0x00, 0x80, 0x01};
  totoro::blitRleRowToStrip(rowStrip.buf, 10, 1, SCREEN_W, row, 8, s.pal, 4, 10,
                            20, 0, 16, false, 0);
  CHECK(rowStrip.canariesIntact());
  CHECK(rowStrip.at(20, 0) == kBg);
  CHECK(rowStrip.at(21, 0) == kBg);
  CHECK(rowStrip.at(22, 0) == green);
  CHECK(rowStrip.at(23, 0) == green);
  CHECK(rowStrip.at(24, 0) == kBg);
}

void testHorizontalFlip() {
  const SynthSprite s = makeMarkerSprite();
  GuardedStrip a;
  GuardedStrip b;
  a.init(SCREEN_W, SCREEN_H);
  b.init(SCREEN_W, SCREEN_H);

  const float footX = 160.0f;
  const float footY = 80.0f;
  blitSynth(a, 0, SCREEN_H, s, footX, footY, false, 1.0f, 0.0f, 0);
  blitSynth(b, 0, SCREEN_H, s, footX, footY, true, 1.0f, 0.0f, 0);
  CHECK(a.canariesIntact());
  CHECK(b.canariesIntact());

  const int originX =
      totoro::gfxRoundToI16(footX) - static_cast<int>(s.ch.frame_w / 2);
  const int destY0 = totoro::gfxRoundToI16(footY + (0.0f - s.ch.foot_y));
  const int frameW = s.ch.frame_w;

  CHECK(a.at(originX + 0, destY0) == s.pal[1]);
  CHECK(a.at(originX + 15, destY0) == s.pal[2]);
  CHECK(b.at(originX + (frameW - 1 - 0), destY0) == s.pal[1]);
  CHECK(b.at(originX + (frameW - 1 - 15), destY0) == s.pal[2]);

  bool mirrored = true;
  for (int y = 0; y < SCREEN_H; ++y) {
    for (int x = 0; x < frameW; ++x) {
      const uint16_t left = a.at(originX + x, y);
      const uint16_t right = b.at(originX + (frameW - 1 - x), y);
      if (left != right) mirrored = false;
    }
  }
  CHECK(mirrored);
  CHECK(a.drawnCount() == b.drawnCount());
}

void testSquashAndVisualOffY() {
  const SynthSprite s = makeOpcodeSprite();
  const float footX = 160.0f;
  const float footY = 120.0f;

  bool canary = false;
  const int drawn075 =
      blitSynthAllStrips(s, footX, footY, false, 0.75f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawn075 > 0);

  const int drawn125 =
      blitSynthAllStrips(s, footX, footY, false, 1.25f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawn125 > 0);

  const int drawnUp =
      blitSynthAllStrips(s, footX, footY, false, 1.0f, -18.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawnUp > 0);

  const int drawnDown =
      blitSynthAllStrips(s, footX, footY, false, 1.0f, 18.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawnDown > 0);

  // Extreme squash still clamps and stays inside guarded strips.
  const int drawnTiny =
      blitSynthAllStrips(s, footX, footY, false, 0.05f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawnTiny >= 0);

  const int drawnHuge =
      blitSynthAllStrips(s, footX, 200.0f, false, 2.80f, 12.0f, 0, &canary);
  CHECK(canary);
  CHECK(drawnHuge >= 0);

  // visualOffY that pushes the sprite off the top/bottom must not smash canaries.
  blitSynthAllStrips(s, footX, 8.0f, false, 1.25f, -40.0f, 0, &canary);
  CHECK(canary);
  blitSynthAllStrips(s, footX, 232.0f, true, 0.75f, 40.0f, 0, &canary);
  CHECK(canary);
}

void testEdgeClipping() {
  const SynthSprite s = makeOpcodeSprite();
  bool canary = false;

  const int onScreen =
      blitSynthAllStrips(s, 160.0f, 120.0f, false, 1.0f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(onScreen > 0);

  const int leftPartial =
      blitSynthAllStrips(s, 4.0f, 120.0f, false, 1.0f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(leftPartial > 0);
  CHECK(leftPartial < onScreen);

  const int rightPartial = blitSynthAllStrips(
      s, static_cast<float>(SCREEN_W - 4), 120.0f, false, 1.0f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(rightPartial > 0);
  CHECK(rightPartial < onScreen);

  const int topPartial =
      blitSynthAllStrips(s, 160.0f, 4.0f, false, 1.0f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(topPartial >= 0);
  CHECK(topPartial < onScreen);

  // Opcode bbox sits at the top of the 8px canvas, so the foot must sit
  // below the last visible row before the bbox itself clips the bottom edge.
  const int botPartial = blitSynthAllStrips(
      s, 160.0f, static_cast<float>(SCREEN_H + 4), false, 1.0f, 0.0f, 0, &canary);
  CHECK(canary);
  CHECK(botPartial >= 0);
  CHECK(botPartial < onScreen);

  CHECK(blitSynthAllStrips(s, -80.0f, 120.0f, false, 1.0f, 0.0f, 0, &canary) == 0);
  CHECK(canary);
  CHECK(blitSynthAllStrips(s, static_cast<float>(SCREEN_W + 80), 120.0f, false,
                           1.0f, 0.0f, 0, &canary) == 0);
  CHECK(canary);
  CHECK(blitSynthAllStrips(s, 160.0f, -80.0f, false, 1.0f, 0.0f, 0, &canary) == 0);
  CHECK(canary);
  CHECK(blitSynthAllStrips(s, 160.0f, static_cast<float>(SCREEN_H + 80), false,
                           1.0f, 0.0f, 0, &canary) == 0);
  CHECK(canary);

  // Flipped partial clips must also stay in range.
  blitSynthAllStrips(s, 2.0f, 2.0f, true, 1.25f, -6.0f, 0, &canary);
  CHECK(canary);
  blitSynthAllStrips(s, static_cast<float>(SCREEN_W - 2),
                     static_cast<float>(SCREEN_H - 2), true, 0.75f, 6.0f, 0,
                     &canary);
  CHECK(canary);
}

void testDitheredTransparency() {
  const SynthSprite s = makeOpcodeSprite();
  GuardedStrip opaque;
  GuardedStrip dither;
  opaque.init(SCREEN_W, SCREEN_H);
  dither.init(SCREEN_W, SCREEN_H);

  const float footX = 160.0f;
  const float footY = 100.0f;
  blitSynth(opaque, 0, SCREEN_H, s, footX, footY, false, 1.0f, 0.0f, 0);
  blitSynth(dither, 0, SCREEN_H, s, footX, footY, false, 1.0f, 0.0f, 1);
  CHECK(opaque.canariesIntact());
  CHECK(dither.canariesIntact());

  const int opaqueN = opaque.drawnCount();
  const int ditherN = dither.drawnCount();
  CHECK(opaqueN > 0);
  CHECK(ditherN > 0);
  CHECK(ditherN < opaqueN);

  const double ratio =
      static_cast<double>(ditherN) / static_cast<double>(opaqueN);
  CHECK(ratio > 0.35 && ratio < 0.65);

  bool checkerOk = true;
  for (int y = 0; y < SCREEN_H; ++y) {
    for (int x = 0; x < SCREEN_W; ++x) {
      const uint16_t o = opaque.at(x, y);
      const uint16_t d = dither.at(x, y);
      if (o == kBg) {
        if (d != kBg) checkerOk = false;
      } else if (((x + y) & 1) != 0) {
        if (d != kBg) checkerOk = false;
      } else if (d != o) {
        checkerOk = false;
      }
    }
  }
  CHECK(checkerOk);
}

void testEllipseShadow() {
  GuardedStrip strip;
  strip.init(SCREEN_W, SCREEN_H);
  const uint16_t fill = totoro::rgb565BE(180, 180, 180);
  std::fill(strip.buf, strip.buf + SCREEN_W * SCREEN_H, fill);

  const float footX = 160.0f;
  const float footY = 120.0f;
  const int16_t rx = 20;
  const int16_t ry = 6;
  const uint8_t darken = 160;
  totoro::drawEllipseShadowToStrip(strip.buf, 0, SCREEN_H, SCREEN_W, footX, footY,
                                   rx, ry, darken);
  CHECK(strip.canariesIntact());

  const int cx = totoro::gfxRoundToI16(footX);
  const int cy = totoro::gfxRoundToI16(footY);
  const int32_t rx2 = static_cast<int32_t>(rx) * rx;
  const int32_t ry2 = static_cast<int32_t>(ry) * ry;
  const int32_t rx2ry2 = rx2 * ry2;

  int fillR = 0, fillG = 0, fillB = 0;
  unpackBE(fill, fillR, fillG, fillB);

  bool exteriorUntouched = true;
  bool interiorDarker = true;
  int interiorChecked = 0;
  for (int y = cy - ry - 3; y <= cy + ry + 3; ++y) {
    for (int x = cx - rx - 3; x <= cx + rx + 3; ++x) {
      if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) continue;
      const int32_t dx = x - cx;
      const int32_t dy = y - cy;
      const int32_t metric = dx * dx * ry2 + dy * dy * rx2;
      const uint16_t px = strip.at(x, y);
      if (metric > rx2ry2) {
        if (px != fill) exteriorUntouched = false;
      } else if (metric * 2 < rx2ry2) {
        int r = 0, g = 0, b = 0;
        unpackBE(px, r, g, b);
        if (!(r <= fillR && g <= fillG && b <= fillB && px != fill)) {
          interiorDarker = false;
        }
        ++interiorChecked;
      }
    }
  }
  CHECK(exteriorUntouched);
  CHECK(interiorDarker);
  CHECK(interiorChecked > 0);

  int cr = 0, cg = 0, cb = 0;
  unpackBE(strip.at(cx, cy), cr, cg, cb);
  CHECK(cr < fillR && cg < fillG && cb < fillB);

  // Far pixels stay at the original fill.
  CHECK(strip.at(0, 0) == fill);
  CHECK(strip.at(SCREEN_W - 1, SCREEN_H - 1) == fill);
  CHECK(strip.at(cx + rx + 2, cy) == fill);
  CHECK(strip.at(cx, cy + ry + 2) == fill);

  // Zero darken / non-positive radii are no-ops and stay in bounds.
  GuardedStrip noop;
  noop.init(SCREEN_W, kStripH);
  totoro::drawEllipseShadowToStrip(noop.buf, 112, kStripH, SCREEN_W, footX, 120.0f,
                                   rx, ry, 0);
  CHECK(noop.canariesIntact());
  CHECK(noop.drawnCount() == 0);
  totoro::drawEllipseShadowToStrip(noop.buf, 112, kStripH, SCREEN_W, footX, 120.0f,
                                   0, ry, darken);
  CHECK(noop.canariesIntact());
  CHECK(noop.drawnCount() == 0);

  // Shadow clipped by a single strip must not write past the strip.
  GuardedStrip clipped;
  clipped.init(SCREEN_W, kStripH);
  std::fill(clipped.buf, clipped.buf + SCREEN_W * kStripH, fill);
  totoro::drawEllipseShadowToStrip(clipped.buf, 112, kStripH, SCREEN_W, 4.0f,
                                   118.0f, rx, ry, darken);
  CHECK(clipped.canariesIntact());
}

void testRealLinkClickSprites() {
  std::vector<uint8_t> blob;
  CHECK(loadSpritesRle(blob));
  if (blob.empty()) {
    std::fprintf(stderr, "FAIL: could not load TotoroBuddy/src/sprites.rle\n");
    return;
  }
  CHECK(blob.size() == totoro::SPRITES_TOTAL_BYTES);
  CHECK(totoro::SPRITES_TOTAL_FRAMES == 521);

  int emptyFrames = 0;
  int nonemptyFrames = 0;
  int framesWithPixels = 0;
  int oobFailures = 0;
  int offsetFailures = 0;
  int seenChar[totoro::CHAR_COUNT] = {0, 0, 0};

  GuardedStrip strip;
  for (uint16_t fi = 0; fi < totoro::SPRITES_TOTAL_FRAMES; ++fi) {
    const totoro::PackedFrameDesc &fr = totoro::sprites_frames[fi];
    const totoro::CharId cid = charForFrame(fi);
    seenChar[cid] += 1;
    const totoro::PackedCharDesc &ch = totoro::sprites_chars[cid];
    const uint16_t *pal = totoro::sprites_palette + ch.palette_off;

    if (!frameOffsetsSafe(blob, fr)) {
      ++offsetFailures;
      std::fprintf(stderr, "FAIL: frame %u has out-of-range RLE offsets\n",
                   static_cast<unsigned>(fi));
      continue;
    }

    const bool empty = (fr.bbox_w == 0 || fr.bbox_h == 0);
    if (empty) ++emptyFrames;
    else ++nonemptyFrames;

    int drawn = 0;
    bool canaryOk = true;
    const float footX = 160.0f;
    const float footY = 200.0f;
    for (int s = 0; s < kStripCount; ++s) {
      const int16_t y = static_cast<int16_t>(s * kStripH);
      int16_t h = kStripH;
      if (y + h > SCREEN_H) h = static_cast<int16_t>(SCREEN_H - y);
      strip.init(SCREEN_W, h);
      totoro::blitRleSpriteToStrip(strip.buf, y, h, SCREEN_W, blob.data(), fr, ch,
                                   pal, footX, footY, false, 1.0f, 0.0f, 0);
      if (!strip.canariesIntact()) {
        canaryOk = false;
        ++oobFailures;
        std::fprintf(stderr, "FAIL: OOB write frame %u strip %d\n",
                     static_cast<unsigned>(fi), s);
      }
      drawn += strip.drawnCount();
    }

    if (!canaryOk) continue;
    if (empty) {
      if (drawn != 0) {
        ++g_fail;
        std::fprintf(stderr, "FAIL: empty frame %u drew %d pixels\n",
                     static_cast<unsigned>(fi), drawn);
      } else {
        ++g_pass;
      }
    } else if (drawn <= 0) {
      ++g_fail;
      std::fprintf(stderr, "FAIL: non-empty frame %u drew 0 pixels\n",
                   static_cast<unsigned>(fi));
    } else {
      ++framesWithPixels;
      ++g_pass;
    }

    // Extra coverage: flipped + squash on a subset of strips still stays in bounds.
    if ((fi % 17u) == 0u) {
      for (int s = 0; s < kStripCount; ++s) {
        const int16_t y = static_cast<int16_t>(s * kStripH);
        strip.init(SCREEN_W, kStripH);
        totoro::blitRleSpriteToStrip(strip.buf, y, kStripH, SCREEN_W, blob.data(),
                                     fr, ch, pal, 24.0f, 30.0f, true, 0.75f,
                                     -4.0f, 1);
        if (!strip.canariesIntact()) {
          ++oobFailures;
          std::fprintf(stderr,
                       "FAIL: OOB write (flip/squash) frame %u strip %d\n",
                       static_cast<unsigned>(fi), s);
        }
      }
    }
  }

  CHECK(offsetFailures == 0);
  CHECK(oobFailures == 0);
  CHECK(seenChar[totoro::CHAR_BIG] > 0);
  CHECK(seenChar[totoro::CHAR_CHU] > 0);
  CHECK(seenChar[totoro::CHAR_CHIBI] > 0);
  CHECK(seenChar[totoro::CHAR_BIG] + seenChar[totoro::CHAR_CHU] +
            seenChar[totoro::CHAR_CHIBI] ==
        totoro::SPRITES_TOTAL_FRAMES);
  CHECK(nonemptyFrames + emptyFrames == totoro::SPRITES_TOTAL_FRAMES);
  CHECK(framesWithPixels == nonemptyFrames);
  CHECK(kStripCount == 15);

  std::printf(
      "real sprites: frames=%u nonempty=%d empty=%d drawn_ok=%d "
      "big=%d chu=%d chibi=%d strips=%d blob=%zu\n",
      static_cast<unsigned>(totoro::SPRITES_TOTAL_FRAMES), nonemptyFrames,
      emptyFrames, framesWithPixels, seenChar[totoro::CHAR_BIG],
      seenChar[totoro::CHAR_CHU], seenChar[totoro::CHAR_CHIBI], kStripCount,
      blob.size());
}

}  // namespace

int main() {
  testRgb565BE();
  testBlendBE();
  testSyntheticOpcodes();
  testHorizontalFlip();
  testSquashAndVisualOffY();
  testEdgeClipping();
  testDitheredTransparency();
  testEllipseShadow();
  testRealLinkClickSprites();

  std::printf("test_rle_codec: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail == 0 ? 0 : 1;
}
