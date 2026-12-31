/*
  Host C++17 tests for TotoroBuddy Susuwatari soot sprites: count, bounds,
  scatter/settle, and strip rendering of dark bodies plus white eyes.
*/
#include "board_pins.h"
#include "gfx/rle_sprite.h"
#include "gfx/soot_sprites.h"
#include "prng.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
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

constexpr uint16_t kCanary = 0x5AA5;
constexpr uint16_t kBg = 0x1B2C;
constexpr int kGuard = 24;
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
    for (int i = 0; i < w * h; ++i) buf[i] = kBg;
  }

  bool canariesIntact() const {
    for (int i = 0; i < kGuard; ++i) {
      if (mem[static_cast<size_t>(i)] != kCanary) return false;
      if (mem[static_cast<size_t>(kGuard + w * h + i)] != kCanary) return false;
    }
    return true;
  }
};

bool finitef(float v) { return std::isfinite(static_cast<double>(v)) != 0; }

bool inScreen(float x, float y) {
  return finitef(x) && finitef(y) && x >= 0.0f && x <= static_cast<float>(SCREEN_W) &&
         y >= 0.0f && y <= static_cast<float>(SCREEN_H);
}

bool allFiniteInBounds(const SootSprites &sprites) {
  if (sprites.activeCount() != SootSprites::COUNT) return false;
  for (int i = 0; i < SootSprites::COUNT; ++i) {
    if (!inScreen(sprites.spriteX(i), sprites.spriteY(i))) return false;
  }
  return true;
}

void renderAllStrips(const SootSprites &sprites, std::vector<uint16_t> &frame,
                     bool *canaryOk) {
  frame.assign(static_cast<size_t>(SCREEN_W * SCREEN_H), kBg);
  bool ok = true;
  GuardedStrip strip;
  for (int s = 0; s < kStripCount; ++s) {
    const int16_t y = static_cast<int16_t>(s * kStripH);
    int16_t h = kStripH;
    if (y + h > SCREEN_H) h = static_cast<int16_t>(SCREEN_H - y);
    strip.init(SCREEN_W, h);
    sprites.renderToStrip(strip.buf, y, h, SCREEN_W);
    if (!strip.canariesIntact()) ok = false;
    for (int row = 0; row < h; ++row) {
      for (int x = 0; x < SCREEN_W; ++x) {
        frame[static_cast<size_t>((y + row) * SCREEN_W + x)] =
            strip.buf[row * SCREEN_W + x];
      }
    }
  }
  if (canaryOk) *canaryOk = ok;
}

int countColor(const std::vector<uint16_t> &frame, uint16_t c) {
  int n = 0;
  for (uint16_t p : frame) {
    if (p == c) ++n;
  }
  return n;
}

}  // namespace

int main() {
  std::printf("SootSprites host tests\n");

  SootSprites sprites;
  Rng rng(0x51A7C0DEULL);

  check(SootSprites::COUNT == 6, "SootSprites::COUNT is 6");
  check(sprites.activeCount() == 6, "six soot sprites are active after reset");
  check(allFiniteInBounds(sprites), "reset places all 6 sprites finite and on-screen");

  const float dt = 1.0f / 60.0f;
  bool boundsOk = true;
  for (int frame = 0; frame < 200; ++frame) {
    float tiltX = 0.0f;
    bool upsideDown = false;
    if (frame < 70) {
      tiltX = -0.85f;
    } else if (frame < 140) {
      tiltX = 0.85f;
    } else {
      tiltX = 0.15f;
      upsideDown = true;
    }
    sprites.update(dt, tiltX, upsideDown, rng);
    if (!allFiniteInBounds(sprites)) boundsOk = false;
  }
  check(boundsOk,
        "update keeps all 6 sprites finite and inside screen bounds for 200 frames");

  sprites.reset();
  rng.seed(0x51A7C0DEULL);
  sprites.scatter(1.0f, 0.0f, rng);

  bool launched = false;
  for (int i = 0; i < 18; ++i) {
    sprites.update(dt, 0.0f, false, rng);
    for (int s = 0; s < SootSprites::COUNT; ++s) {
      if (sprites.spriteY(s) < 210.0f) launched = true;
    }
  }
  check(launched, "scatter launches sprites upward (y < 210)");
  check(allFiniteInBounds(sprites), "scattered sprites stay finite and on-screen");

  bool settled = false;
  for (int i = 0; i < 240; ++i) {
    sprites.update(dt, 0.0f, false, rng);
    int onGrass = 0;
    for (int s = 0; s < SootSprites::COUNT; ++s) {
      const float y = sprites.spriteY(s);
      if (y >= 210.0f && y <= 222.0f) ++onGrass;
    }
    if (onGrass == SootSprites::COUNT) {
      settled = true;
      break;
    }
  }
  check(settled, "scattered sprites settle back onto meadow grass");
  check(allFiniteInBounds(sprites), "settled sprites remain finite and on-screen");

  sprites.reset();
  std::vector<uint16_t> frame;
  bool canaryOk = false;
  renderAllStrips(sprites, frame, &canaryOk);
  check(canaryOk, "renderToStrip keeps canary guards intact across strips");

  const uint16_t body = rgb565BE(16, 14, 18);
  const uint16_t fuzz = rgb565BE(38, 34, 42);
  const uint16_t eye = rgb565BE(248, 248, 252);
  const int dark = countColor(frame, body) + countColor(frame, fuzz);
  const int eyes = countColor(frame, eye);
  check(dark > 0, "renderToStrip draws dark soot pixels");
  check(eyes > 0, "renderToStrip draws bright white eye pixels");

  sprites.scatter(1.2f, -0.4f, rng);
  for (int i = 0; i < 8; ++i) sprites.update(dt, -0.4f, false, rng);
  renderAllStrips(sprites, frame, &canaryOk);
  check(canaryOk, "airborne renderToStrip keeps canary guards intact");
  check(countColor(frame, body) + countColor(frame, fuzz) > 0,
        "airborne render still draws dark soot pixels");

  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  std::printf("test_soot_sprites: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
