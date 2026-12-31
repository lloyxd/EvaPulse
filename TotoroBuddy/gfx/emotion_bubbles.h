/*
  EvaPulse TotoroBuddy — per-character floating emotion speech bubbles.
  One mini bubble per actor, pop-in bounce, crisp 9x9 pixel icons, drawn
  into any horizontal strip with BIG-ENDIAN RGB565 writes.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "rle_sprite.h"

namespace totoro {

enum EmotionKind : uint8_t {
  EMOTE_NONE = 0,
  EMOTE_EXCLAMATION,
  EMOTE_QUESTION,
  EMOTE_HEART,
  EMOTE_NOTE,
  EMOTE_DIZZY,
  EMOTE_SLEEP,
  EMOTE_HAPPY_SPARK,
  EMOTE_COUNT
};

class EmotionBubbles {
public:
  EmotionBubbles() { clear(); }

  void clear() {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      slots_[i].kind = EMOTE_NONE;
      slots_[i].life = 0.0f;
      slots_[i].maxLife = 0.0f;
      slots_[i].age = 0.0f;
    }
  }

  void trigger(CharId id, EmotionKind kind, float durationSec = 1.4f) {
    if (id >= CHAR_COUNT) return;
    if (kind == EMOTE_NONE || kind >= EMOTE_COUNT) {
      slots_[id].kind = EMOTE_NONE;
      slots_[id].life = 0.0f;
      return;
    }
    if (durationSec < 0.20f) durationSec = 0.20f;
    if (durationSec > 6.0f) durationSec = 6.0f;
    Slot &s = slots_[id];
    s.kind = kind;
    s.life = durationSec;
    s.maxLife = durationSec;
    s.age = 0.0f;
  }

  void update(float dtSec) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    if (dtSec > 0.05f) dtSec = 0.05f;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      Slot &s = slots_[i];
      if (s.kind == EMOTE_NONE) continue;
      s.age += dtSec;
      s.life -= dtSec;
      if (s.life <= 0.0f) {
        s.kind = EMOTE_NONE;
        s.life = 0.0f;
      }
    }
  }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW, const ActorRenderState *actors,
                     int actorCount) {
    if (!stripBuf || stripH <= 0 || stripW <= 0 || !actors || actorCount <= 0) {
      return;
    }
    if (actorCount > CHAR_COUNT) actorCount = CHAR_COUNT;

    for (int i = 0; i < actorCount; ++i) {
      const ActorRenderState &a = actors[i];
      CharId id = a.id;
      if (id >= CHAR_COUNT) continue;
      const Slot &s = slots_[id];
      if (s.kind == EMOTE_NONE) continue;
      drawBubble(stripBuf, stripY, stripH, stripW, a, s);
    }
  }

private:
  struct Slot {
    EmotionKind kind;
    float life;
    float maxLife;
    float age;
  };

  Slot slots_[CHAR_COUNT];

  static int16_t headHeight(CharId id) {
    switch (id) {
      case CHAR_CHU: return 82;
      case CHAR_CHIBI: return 63;
      case CHAR_BIG:
      default: return 108;
    }
  }

  static float popScale(float age) {
    // Pop-in bounce: overshoot then settle over ~0.28 s.
    if (age <= 0.0f) return 0.20f;
    if (age < 0.10f) return 0.20f + 1.05f * (age / 0.10f);
    if (age < 0.18f) return 1.25f - 0.30f * ((age - 0.10f) / 0.08f);
    if (age < 0.28f) return 0.95f + 0.05f * ((age - 0.18f) / 0.10f);
    return 1.0f;
  }

  static uint8_t fadeAlpha(const Slot &s) {
    if (s.life < 0.18f) {
      const float t = s.life / 0.18f;
      int a = (int)(t * 255.0f);
      if (a < 0) a = 0;
      if (a > 255) a = 255;
      return (uint8_t)a;
    }
    return 255;
  }

  static void plotBlend(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                        int16_t stripW, int16_t x, int16_t y, uint16_t color,
                        uint8_t alpha) {
    if (alpha == 0) return;
    if (alpha == 255) {
      plotStripPixel(stripBuf, stripY, stripH, stripW, x, y, color);
      return;
    }
    uint16_t *px = stripPixelPtr(stripBuf, stripY, stripH, stripW, x, y);
    if (px) *px = blendBE(*px, color, alpha);
  }

  // 9x9 icons, bit 8 = leftmost pixel.
  static uint16_t iconRow(EmotionKind kind, int row) {
    static const uint16_t kExclaim[9] = {
        0x038, 0x038, 0x038, 0x038, 0x038, 0x000, 0x038, 0x038, 0x000};
    static const uint16_t kQuestion[9] = {
        0x07C, 0x0C6, 0x006, 0x00C, 0x018, 0x000, 0x018, 0x018, 0x000};
    static const uint16_t kHeart[9] = {
        0x06C, 0x0FE, 0x0FE, 0x0FE, 0x07C, 0x038, 0x010, 0x000, 0x000};
    static const uint16_t kNote[9] = {
        0x00C, 0x00E, 0x00D, 0x00C, 0x00C, 0x03C, 0x07C, 0x038, 0x000};
    static const uint16_t kDizzy[9] = {
        0x0C6, 0x06C, 0x038, 0x06C, 0x0C6, 0x000, 0x054, 0x0AA, 0x054};
    static const uint16_t kSleep[9] = {
        0x0FE, 0x006, 0x00C, 0x018, 0x030, 0x060, 0x0FE, 0x000, 0x000};
    static const uint16_t kSpark[9] = {
        0x010, 0x054, 0x038, 0x1FF, 0x038, 0x054, 0x010, 0x000, 0x000};

    if (row < 0 || row > 8) return 0;
    switch (kind) {
      case EMOTE_EXCLAMATION: return kExclaim[row];
      case EMOTE_QUESTION: return kQuestion[row];
      case EMOTE_HEART: return kHeart[row];
      case EMOTE_NOTE: return kNote[row];
      case EMOTE_DIZZY: return kDizzy[row];
      case EMOTE_SLEEP: return kSleep[row];
      case EMOTE_HAPPY_SPARK: return kSpark[row];
      default: return 0;
    }
  }

  static uint16_t iconColor(EmotionKind kind) {
    switch (kind) {
      case EMOTE_HEART: return rgb565BE(220, 48, 72);
      case EMOTE_NOTE: return rgb565BE(48, 72, 168);
      case EMOTE_DIZZY: return rgb565BE(168, 96, 32);
      case EMOTE_SLEEP: return rgb565BE(72, 88, 140);
      case EMOTE_HAPPY_SPARK: return rgb565BE(220, 160, 24);
      case EMOTE_QUESTION: return rgb565BE(40, 96, 168);
      case EMOTE_EXCLAMATION:
      default: return rgb565BE(196, 48, 40);
    }
  }

  static void drawBubble(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                         int16_t stripW, const ActorRenderState &a,
                         const Slot &s) {
    const float scale = popScale(s.age);
    const uint8_t alpha = fadeAlpha(s);
    if (alpha == 0) return;

    const int16_t headY =
        gfxRoundToI16(a.y + a.visual_off_y) - headHeight(a.id);
    const int16_t bob = gfxRoundToI16(sinf(s.age * 5.5f) * 1.6f);
    const int16_t side = a.facing_left ? (int16_t)-10 : (int16_t)10;
    const int16_t cx = gfxRoundToI16(a.x) + side;
    const int16_t cy = (int16_t)(headY - 14 + bob);

    const int16_t halfW = gfxRoundToI16(8.0f * scale);
    const int16_t halfH = gfxRoundToI16(8.0f * scale);
    if (halfW < 2 || halfH < 2) return;

    const uint16_t fill = rgb565BE(252, 248, 236);
    const uint16_t rim = rgb565BE(48, 40, 36);
    const uint16_t ink = iconColor(s.kind);

    const int16_t y0 = (int16_t)(cy - halfH);
    const int16_t y1 = (int16_t)(cy + halfH);
    const int16_t stripBot = (int16_t)(stripY + stripH - 1);
    if (y1 + 4 < stripY || y0 > stripBot) return;

    for (int16_t y = y0; y <= y1; ++y) {
      if (y < stripY || y > stripBot) continue;
      const int16_t dy = (int16_t)(y - cy);
      for (int16_t x = (int16_t)(cx - halfW); x <= (int16_t)(cx + halfW); ++x) {
        const int16_t dx = (int16_t)(x - cx);
        const int32_t nx = (int32_t)dx * (int32_t)halfH;
        const int32_t ny = (int32_t)dy * (int32_t)halfW;
        const int32_t lim = (int32_t)halfW * (int32_t)halfH;
        if (nx * nx + ny * ny > lim * lim) continue;
        const bool edge =
            (nx * nx + ny * ny) >= ((lim - (int32_t)halfW) * (lim - (int32_t)halfW));
        plotBlend(stripBuf, stripY, stripH, stripW, x, y, edge ? rim : fill,
                  alpha);
      }
    }

    // Tail pointing toward the character's head.
    const int16_t tailX = gfxRoundToI16(a.x);
    plotBlend(stripBuf, stripY, stripH, stripW, tailX, (int16_t)(y1 + 1), fill,
              alpha);
    plotBlend(stripBuf, stripY, stripH, stripW, (int16_t)(tailX + (a.facing_left ? 1 : -1)),
              (int16_t)(y1 + 1), rim, alpha);
    plotBlend(stripBuf, stripY, stripH, stripW, tailX, (int16_t)(y1 + 2), rim,
              alpha);

    if (scale < 0.70f) return;

    const int16_t ix0 = (int16_t)(cx - 4);
    const int16_t iy0 = (int16_t)(cy - 4);
    for (int row = 0; row < 9; ++row) {
      const uint16_t bits = iconRow(s.kind, row);
      for (int col = 0; col < 9; ++col) {
        if ((bits & (uint16_t)(1u << (8 - col))) == 0) continue;
        plotBlend(stripBuf, stripY, stripH, stripW, (int16_t)(ix0 + col),
                  (int16_t)(iy0 + row), ink, alpha);
      }
    }
  }
};

}  // namespace totoro
