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
#include "dirty_strip_tracker.h"
#include "emotion_bubbles.h"
#include "ground_props.h"
#include "soot_sprites.h"
#include "transition_fx.h"

#ifdef ARDUINO
#include <Arduino.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

namespace totoro {

// Resolved sprite pack produced by the asset exporter (Drone 1).
struct SpriteCatalog {
  const uint8_t *rleBlob;
  const PackedFrameDesc *frames;
  uint16_t frameCount;
  const PackedAnimDesc *anims;  // [CHAR_COUNT][ANIM_SLOT_COUNT]
  PackedCharDesc chars[CHAR_COUNT];
  const uint16_t *paletteTable;  // global BIG-ENDIAN RGB565 palettes
  uint32_t rleBlobSize;          // 0 = unbounded walk (legacy / host tests)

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
  using MidFrameHook = void (*)(void *);

  StripCompositor()
      : shakeOffX_(0.0f),
        shakeOffY_(0.0f),
        shakeVelX_(0.0f),
        shakeVelY_(0.0f),
        groundProps_(nullptr),
        soot_(nullptr),
        emotionBubbles_(nullptr),
        transitionFx_(nullptr),
        midFrameHook_(nullptr),
        midFrameCtx_(nullptr) {
    dirtyTracker_.setEnabled(true);
  }

  void setMidFrameHook(MidFrameHook fn, void *ctx = nullptr) {
    midFrameHook_ = fn;
    midFrameCtx_ = ctx;
  }

  void attachWorldLayers(const GroundProps *props = nullptr,
                         const EmotionBubbles *emotes = nullptr,
                         const TransitionFx *fx = nullptr) {
    groundProps_ = props;
    emotionBubbles_ = emotes;
    transitionFx_ = fx;
  }

  void attachSootSprites(const SootSprites *soot = nullptr) { soot_ = soot; }

  void setDirtySkipping(bool enable) { dirtyTracker_.setEnabled(enable); }

  void invalidateAllStrips() { dirtyTracker_.invalidateAll(); }

  uint8_t skippedStripsLastFrame() const {
    return dirtyTracker_.skippedLastFrame();
  }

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

    if (groundProps_) {
      groundProps_->renderToStrip(dst, stripY, stripH, stripW);
    }

    if (soot_) {
      soot_->renderToStrip(dst, stripY, stripH, stripW);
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
                             a.visual_off_y, a.alpha_mode, catalog->rleBlobSize);
      }
    }

    particles.renderToStrip(dst, stripY, stripH, stripW);
    if (emotionBubbles_) {
      // EmotionBubbles::renderToStrip is non-const but does not mutate state.
      const_cast<EmotionBubbles *>(emotionBubbles_)
          ->renderToStrip(dst, stripY, stripH, stripW, actors, actorCount);
    }
    if (transitionFx_) {
      transitionFx_->renderToStrip(dst, stripY, stripH, stripW);
    }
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
  // Launch a Core 0 compositor worker. presentFrame() stays synchronous until
  // this succeeds, so existing firmware keeps working with zero call-site edits.
  void beginAsyncPipeline() {
    if (asyncPipeline_) return;

    stripJobSem_ = xSemaphoreCreateBinary();
    stripReadySem_ = xSemaphoreCreateBinary();
    if (!stripJobSem_ || !stripReadySem_) {
      if (stripJobSem_) {
        vSemaphoreDelete(stripJobSem_);
        stripJobSem_ = nullptr;
      }
      if (stripReadySem_) {
        vSemaphoreDelete(stripReadySem_);
        stripReadySem_ = nullptr;
      }
      return;
    }

    const BaseType_t ok = xTaskCreatePinnedToCore(
        pipelineWorkerThunk, "stripComp0", 4096, this, 1, &pipelineTask_, 0);
    if (ok != pdPASS) {
      vSemaphoreDelete(stripJobSem_);
      vSemaphoreDelete(stripReadySem_);
      stripJobSem_ = nullptr;
      stripReadySem_ = nullptr;
      pipelineTask_ = nullptr;
      return;
    }
    asyncPipeline_ = true;
  }

  void presentFrame(DisplayDriver &display, const SceneBackground &sceneBg,
                    const ParticleSystem &particles, const HudOverlay &hud,
                    const ActorRenderState *actors, int actorCount,
                    const SpriteCatalog *catalog) {
    dirtyTracker_.beginFrame();

    if (!asyncPipeline_) {
      bool frameOpen = false;
      for (int s = 0; s < STRIP_COUNT; ++s) {
        const int16_t y = (int16_t)(s * STRIP_H);
        int16_t h = STRIP_H;
        if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
        uint16_t *buf = stripBuf_[s & 1];
        renderSingleStrip(buf, y, h, sceneBg, particles, hud, actors, actorCount,
                          catalog);
        pushStripIfDirty(display, frameOpen, s, y, h, buf);
        if (s == 7) runMidFrameHook(display, frameOpen);
      }
      if (frameOpen) display.endFrame();
      return;
    }

    pipelineSceneBg_ = &sceneBg;
    pipelineParticles_ = &particles;
    pipelineHud_ = &hud;
    pipelineCatalog_ = catalog;
    pipelineActorCount_ = 0;
    if (actors && actorCount > 0) {
      int n = actorCount;
      if (n > CHAR_COUNT) n = CHAR_COUNT;
      memcpy(pipelineActors_, actors, (size_t)n * sizeof(ActorRenderState));
      pipelineActorCount_ = n;
    }

    bool frameOpen = false;
    bool pipelineLive = true;
    requestPipelineStrip(0);
    for (int s = 0; s < STRIP_COUNT; ++s) {
      const int16_t y = (int16_t)(s * STRIP_H);
      int16_t h = STRIP_H;
      if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
      uint16_t *buf = stripBuf_[s & 1];
      if (pipelineLive) {
        if (xSemaphoreTake(stripReadySem_, pdMS_TO_TICKS(40)) != pdTRUE) {
          pipelineLive = false;
        }
      }
      if (!pipelineLive) {
        // Core 0 missed the 40 ms deadline: composite on Core 1 so the
        // display path cannot deadlock inside loop().
        renderSingleStrip(buf, y, h, sceneBg, particles, hud, actors, actorCount,
                          catalog);
      } else if (s + 1 < STRIP_COUNT) {
        // Core 0 composites the next ping-pong slot while Core 1 streams this one.
        requestPipelineStrip(s + 1);
      }
      // Hash on Core 1 immediately before SPI so the tracker never races Core 0.
      pushStripIfDirty(display, frameOpen, s, y, h, buf);
      if (s == 7) runMidFrameHook(display, frameOpen);
    }
    if (frameOpen) display.endFrame();
    if (!pipelineLive) {
      if (xSemaphoreTake(stripReadySem_, pdMS_TO_TICKS(40)) != pdTRUE) {
        asyncPipeline_ = false;
      }
    }
  }
#endif

private:
  uint16_t stripBuf_[2][SCREEN_W * STRIP_H];
  float shakeOffX_;
  float shakeOffY_;
  float shakeVelX_;
  float shakeVelY_;
  const GroundProps *groundProps_;
  const SootSprites *soot_;
  const EmotionBubbles *emotionBubbles_;
  const TransitionFx *transitionFx_;
  DirtyStripTracker dirtyTracker_;
  MidFrameHook midFrameHook_;
  void *midFrameCtx_;

#ifdef ARDUINO
  bool asyncPipeline_ = false;
  TaskHandle_t pipelineTask_ = nullptr;
  SemaphoreHandle_t stripJobSem_ = nullptr;
  SemaphoreHandle_t stripReadySem_ = nullptr;
  const SceneBackground *pipelineSceneBg_ = nullptr;
  const ParticleSystem *pipelineParticles_ = nullptr;
  const HudOverlay *pipelineHud_ = nullptr;
  ActorRenderState pipelineActors_[CHAR_COUNT]{};
  int pipelineActorCount_ = 0;
  const SpriteCatalog *pipelineCatalog_ = nullptr;
  int16_t pipelineStripY_ = 0;
  int16_t pipelineStripH_ = 0;
  uint16_t *pipelineDst_ = nullptr;

  void pushStripIfDirty(DisplayDriver &display, bool &frameOpen, int s,
                        int16_t y, int16_t h, const uint16_t *buf) {
    if (!dirtyTracker_.stripChanged(s, buf, (size_t)SCREEN_W * (size_t)h)) {
      return;
    }
    if (!frameOpen) {
      display.startFrame();
      frameOpen = true;
    }
    display.pushStrip(y, h, buf);
  }

  void runMidFrameHook(DisplayDriver &display, bool &frameOpen) {
    if (!midFrameHook_) return;
    if (frameOpen) {
      display.endFrame();
      frameOpen = false;
    }
    midFrameHook_(midFrameCtx_);
  }

  void requestPipelineStrip(int s) {
    const int16_t y = (int16_t)(s * STRIP_H);
    int16_t h = STRIP_H;
    if (y + h > SCREEN_H) h = (int16_t)(SCREEN_H - y);
    pipelineStripY_ = y;
    pipelineStripH_ = h;
    pipelineDst_ = stripBuf_[s & 1];
    xSemaphoreGive(stripJobSem_);
  }

  void pipelineWorkerLoop() {
    for (;;) {
      xSemaphoreTake(stripJobSem_, portMAX_DELAY);
      if (pipelineDst_ && pipelineSceneBg_ && pipelineParticles_ && pipelineHud_) {
        renderSingleStrip(pipelineDst_, pipelineStripY_, pipelineStripH_,
                          *pipelineSceneBg_, *pipelineParticles_, *pipelineHud_,
                          pipelineActors_, pipelineActorCount_, pipelineCatalog_);
      }
      xSemaphoreGive(stripReadySem_);
    }
  }

  static void pipelineWorkerThunk(void *arg) {
    static_cast<StripCompositor *>(arg)->pipelineWorkerLoop();
  }
#endif

  // Smaller z_order is farther back; ties break on smaller y.
  static bool actorDrawnBefore(const ActorRenderState &a,
                               const ActorRenderState &b) {
    if (a.z_order != b.z_order) return a.z_order < b.z_order;
    return a.y < b.y;
  }
};

}  // namespace totoro
