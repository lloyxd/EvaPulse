/*
  EvaPulse TotoroBuddy — 16px strip compositor with ping-pong buffers.
  15 strips cover the 320x240 landscape frame (20,480 bytes of strip RAM).
  Host tests call renderSingleStrip / renderFullFrame; ESP32 streams each
  composed strip inside one SPI transaction.
*/
#pragma once

#include <stdint.h>
#include <string.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "../display_driver.h"
#include "rle_sprite.h"
#include "scene_bg.h"
#include "particles.h"
#include "hud_overlay.h"

namespace totoro {

// Resolved sprite pack produced by the asset exporter (Drone 1).
struct SpriteCatalog {
  const uint8_t *rleBlob;
  const PackedFrameDesc *frames;
  uint16_t frameCount;
  const PackedAnimDesc *anims;  // [CHAR_COUNT][ANIM_SLOT_COUNT]
  PackedCharDesc chars[CHAR_COUNT];
  const uint16_t *paletteTable;  // global BIG-ENDIAN RGB565 palettes

  const PackedCharDesc &charDesc(CharId id) const {
    if (id >= CHAR_COUNT) id = CHAR_BIG;
    return chars[id];
  }

  const uint16_t *paletteFor(CharId id) const {
    if (!paletteTable) return nullptr;
    return paletteTable + charDesc(id).palette_off;
  }

  const PackedFrameDesc *frameFor(const ActorRenderState &actor) const {
    if (!frames || !anims) return nullptr;
    CharId id = actor.id;
    if (id >= CHAR_COUNT) id = CHAR_BIG;
    AnimSlot slot = actor.anim;
    if (slot >= ANIM_SLOT_COUNT) slot = ANIM_IDLE;
    const PackedAnimDesc &ad = anims[(int)id * (int)ANIM_SLOT_COUNT + (int)slot];
    uint8_t fi = actor.frame_index;
    if (ad.frame_count == 0) return nullptr;
    if (fi >= ad.frame_count) fi = (uint8_t)(fi % ad.frame_count);
    const uint16_t idx = (uint16_t)(ad.start_frame + fi);
    if (idx >= frameCount) return nullptr;
    return &frames[idx];
  }

  bool facingLeft(const ActorRenderState &actor) const {
    if (!anims) return actor.facing_left;
    CharId id = actor.id;
    if (id >= CHAR_COUNT) id = CHAR_BIG;
    AnimSlot slot = actor.anim;
    if (slot >= ANIM_SLOT_COUNT) slot = ANIM_IDLE;
    const PackedAnimDesc &ad = anims[(int)id * (int)ANIM_SLOT_COUNT + (int)slot];
    return ad.directional ? actor.facing_left : false;
  }
};

class StripCompositor {
public:
  static constexpr int16_t STRIP_H = 16;
  static constexpr int STRIP_COUNT = (SCREEN_H + STRIP_H - 1) / STRIP_H;

  StripCompositor()
      : shakeOffX_(0.0f),
        shakeOffY_(0.0f),
        shakeVelX_(0.0f),
        shakeVelY_(0.0f) {}

  uint16_t *stripBuffer(int slot) { return stripBuf_[slot & 1]; }
  const uint16_t *stripBuffer(int slot) const { return stripBuf_[slot & 1]; }

  void setShake(float ox, float oy) {
    shakeOffX_ = ox;
    shakeOffY_ = oy;
  }

  void addShake(float intensity) {
    if (intensity < 0.0f) intensity = -intensity;
    shakeVelX_ += intensity * 18.0f;
    shakeVelY_ += intensity * 12.0f;
  }

  void updateShake(float dtSec) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    shakeOffX_ += shakeVelX_ * dtSec;
    shakeOffY_ += shakeVelY_ * dtSec;
    const float decay = expf(-dtSec * 8.5f);
    shakeVelX_ *= decay;
    shakeVelY_ *= decay;
    shakeOffX_ *= decay;
    shakeOffY_ *= decay;
    if (fabsf(shakeOffX_) < 0.05f) shakeOffX_ = 0.0f;
    if (fabsf(shakeOffY_) < 0.05f) shakeOffY_ = 0.0f;
  }

  float shakeOffX() const { return shakeOffX_; }
  float shakeOffY() const { return shakeOffY_; }

  void renderSingleStrip(uint16_t *dst, int16_t stripY, int16_t stripH,
                         const SceneBackground &sceneBg,
                         const ParticleSystem &particles, const HudOverlay &hud,
                         const ActorRenderState *actors, int actorCount,
                         const SpriteCatalog *catalog) const {
    if (!dst || stripH <= 0) return;
    const int16_t stripW = SCREEN_W;

    sceneBg.renderStrip(dst, stripY, stripH, stripW);

    int order[CHAR_COUNT];
    int n = 0;
    if (actors && actorCount > 0) {
      if (actorCount > CHAR_COUNT) actorCount = CHAR_COUNT;
      for (int i = 0; i < actorCount; ++i) order[n++] = i;
      // Smaller z_order (then smaller y) is drawn first: back-to-front.
      for (int i = 0; i < n - 1; ++i) {
        int best = i;
        for (int j = i + 1; j < n; ++j) {
          if (actorDrawnBefore(actors[order[j]], actors[order[best]])) best = j;
        }
        if (best != i) {
          const int tmp = order[i];
          order[i] = order[best];
          order[best] = tmp;
        }
      }
    }

    // Ground contact shadows first so sprites sit on top of them.
    if (actors) {
      for (int i = 0; i < n; ++i) {
        const ActorRenderState &a = actors[order[i]];
        int16_t rx = 14;
        int16_t ry = 4;
        if (catalog) {
          rx = (int16_t)catalog->charDesc(a.id).body_half_w;
          if (rx < 8) rx = 8;
          ry = (int16_t)(rx / 4);
          if (ry < 3) ry = 3;
        }
        if (!a.grounded) {
          rx = (int16_t)(rx * 2 / 3);
          ry = (int16_t)(ry * 2 / 3);
        }
        const uint8_t dark = a.grounded ? 110 : 60;
        drawEllipseShadowToStrip(dst, stripY, stripH, stripW,
                                 a.x + shakeOffX_, a.y + shakeOffY_, rx, ry,
                                 dark);
      }
    }

    if (actors && catalog && catalog->rleBlob) {
      for (int i = 0; i < n; ++i) {
        const ActorRenderState &a = actors[order[i]];
        const PackedFrameDesc *frame = catalog->frameFor(a);
        const uint16_t *pal = catalog->paletteFor(a.id);
        if (!frame || !pal) continue;
        blitRleSpriteToStrip(dst, stripY, stripH, stripW, catalog->rleBlob, *frame,
                             catalog->charDesc(a.id), pal, a.x + shakeOffX_,
                             a.y + shakeOffY_, catalog->facingLeft(a), a.squash_y,
                             a.visual_off_y, a.alpha_mode);
      }
    }

    particles.renderToStrip(dst, stripY, stripH, stripW);
    hud.renderToStrip(dst, stripY, stripH, stripW);
  }

  void renderFullFrame(uint16_t *frameBE, const SceneBackground &sceneBg,
                       const ParticleSystem &particles, const HudOverlay &hud,
                       const ActorRenderState *actors, int actorCount,
                       const SpriteCatalog *catalog) {
    if (!frameBE) return;
    for (int s = 0; s < STRIP_COUNT; ++s) {
      const int16_t y = (int16_t)(s * STRIP_H);
      int16_t h = STRIP_H;
      if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
      uint16_t *buf = stripBuf_[s & 1];
      renderSingleStrip(buf, y, h, sceneBg, particles, hud, actors, actorCount,
                        catalog);
      memcpy(frameBE + (int)y * SCREEN_W, buf, (size_t)SCREEN_W * (size_t)h * 2u);
    }
  }

#ifdef ARDUINO
  void presentFrame(DisplayDriver &display, const SceneBackground &sceneBg,
                    const ParticleSystem &particles, const HudOverlay &hud,
                    const ActorRenderState *actors, int actorCount,
                    const SpriteCatalog *catalog) {
    display.startFrame();
    for (int s = 0; s < STRIP_COUNT; ++s) {
      const int16_t y = (int16_t)(s * STRIP_H);
      int16_t h = STRIP_H;
      if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
      uint16_t *buf = stripBuf_[s & 1];
      renderSingleStrip(buf, y, h, sceneBg, particles, hud, actors, actorCount,
                        catalog);
      display.pushStrip(y, h, buf);
    }
    display.endFrame();
  }
#endif

private:
  uint16_t stripBuf_[2][SCREEN_W * STRIP_H];
  float shakeOffX_;
  float shakeOffY_;
  float shakeVelX_;
  float shakeVelY_;

  // Smaller z_order is farther back; ties break on smaller y.
  static bool actorDrawnBefore(const ActorRenderState &a,
                               const ActorRenderState &b) {
    if (a.z_order != b.z_order) return a.z_order < b.z_order;
    return a.y < b.y;
  }
};

}  // namespace totoro
