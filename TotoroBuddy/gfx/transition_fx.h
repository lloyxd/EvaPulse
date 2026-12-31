/*
  EvaPulse TotoroBuddy — motion-reactive screen-edge camera FX.
  Wind-gust streaks on tilt / quake / spin, a soft flash pulse on double-tap
  and belly-bounce, and zero-G star borders during float / freefall.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "rle_sprite.h"

namespace totoro {

class TransitionFx {
public:
  TransitionFx()
      : timeSec_(0.0f),
        tiltX_(0.0f),
        shake_(0.0f),
        spin_(0.0f),
        wind_(0.0f),
        flash_(0.0f),
        zeroG_(0.0f) {}

  void pulseFlash(float intensity = 1.0f) {
    if (intensity < 0.0f) intensity = 0.0f;
    if (intensity > 1.0f) intensity = 1.0f;
    if (intensity > flash_) flash_ = intensity;
  }

  void update(float dtSec, const MotionState &motion, TrioScene scene) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    if (dtSec > 0.05f) dtSec = 0.05f;
    timeSec_ += dtSec;

    tiltX_ = motion.tilt_x_norm;
    if (tiltX_ < -1.0f) tiltX_ = -1.0f;
    if (tiltX_ > 1.0f) tiltX_ = 1.0f;
    shake_ = motion.shake_energy;
    if (shake_ < 0.0f) shake_ = 0.0f;
    if (shake_ > 1.0f) shake_ = 1.0f;

    const bool spinning = (scene == SCENE_SPIN_VORTEX) ||
                          (motion.gesture == GESTURE_SPIN_CW) ||
                          (motion.gesture == GESTURE_SPIN_CCW);
    spin_ = spinning ? 1.0f : (spin_ * expf(-dtSec * 6.0f));
    if (spin_ < 0.02f) spin_ = 0.0f;

    float windTarget = fabsf(tiltX_);
    if (scene == SCENE_EARTHQUAKE) windTarget = 1.0f;
    if (shake_ > windTarget) windTarget = shake_;
    if (spin_ > windTarget) windTarget = spin_;
    if (windTarget < 0.12f) windTarget = 0.0f;
    wind_ += (windTarget - wind_) * (1.0f - expf(-dtSec * 8.0f));

    const bool zeroGScene = (scene == SCENE_UPSIDE_DOWN_FLOAT) ||
                            (scene == SCENE_FREEFALL_ZERO_G) ||
                            motion.upside_down ||
                            (motion.gesture == GESTURE_FREEFALL) ||
                            (motion.gesture == GESTURE_FLIP_UPSIDE_DOWN);
    const float zTarget = zeroGScene ? 1.0f : 0.0f;
    zeroG_ += (zTarget - zeroG_) * (1.0f - expf(-dtSec * 7.0f));
    if (zeroG_ < 0.02f) zeroG_ = 0.0f;

    if (motion.gesture == GESTURE_DOUBLE_TAP) pulseFlash(0.85f);
    if (scene == SCENE_BELLY_BOUNCE) pulseFlash(0.70f);
    if (scene == SCENE_SPIN_VORTEX && motion.gesture == GESTURE_SPIN_CW) {
      pulseFlash(0.35f);
    }

    flash_ *= expf(-dtSec * 7.5f);
    if (flash_ < 0.02f) flash_ = 0.0f;
  }

  float windIntensity() const { return wind_; }
  float flashIntensity() const { return flash_; }
  float zeroGIntensity() const { return zeroG_; }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;
    if (wind_ > 0.04f) drawWind(stripBuf, stripY, stripH, stripW);
    if (zeroG_ > 0.04f) drawZeroGStars(stripBuf, stripY, stripH, stripW);
    if (flash_ > 0.02f) drawFlash(stripBuf, stripY, stripH, stripW);
  }

private:
  float timeSec_;
  float tiltX_;
  float shake_;
  float spin_;
  float wind_;
  float flash_;
  float zeroG_;

  static void blendPx(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                      int16_t stripW, int16_t x, int16_t y, uint16_t color,
                      uint8_t alpha) {
    uint16_t *px = stripPixelPtr(stripBuf, stripY, stripH, stripW, x, y);
    if (!px) return;
    *px = blendBE(*px, color, alpha);
  }

  void drawWind(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                int16_t stripW) const {
    const int16_t w = (stripW < SCREEN_W) ? stripW : (int16_t)SCREEN_W;
    const int dir = (tiltX_ < 0.0f) ? -1 : 1;
    const uint8_t alpha = (uint8_t)(40.0f + wind_ * 140.0f);
    const uint16_t c = rgb565BE(236, 244, 250);
    const int streaks = 4 + (int)(wind_ * 6.0f);
    const int16_t yEnd = (int16_t)(stripY + stripH);

    for (int i = 0; i < streaks; ++i) {
      const float phase = timeSec_ * (18.0f + 10.0f * wind_) + (float)i * 1.37f;
      const int16_t y =
          (int16_t)(8 + ((int)(phase * 13.0f + (float)(i * 29)) % (SCREEN_H - 16)));
      if (y < stripY || y >= yEnd) continue;
      const int16_t len = (int16_t)(10 + (int)(wind_ * 22.0f) + (i & 3));
      int16_t x0;
      if (dir > 0) {
        x0 = (int16_t)((int)(phase * 40.0f) % (w + 20) - 10);
      } else {
        x0 = (int16_t)(w - ((int)(phase * 40.0f) % (w + 20)));
      }
      for (int16_t k = 0; k < len; ++k) {
        const int16_t x = (int16_t)(x0 + dir * k);
        const int16_t yy = (int16_t)(y + ((k & 4) ? 1 : 0) * ((i & 1) ? 1 : -1));
        blendPx(stripBuf, stripY, stripH, stripW, x, yy, c, alpha);
      }
    }

    // Extra edge streaks during quake / spin so the cue reads at the rim.
    if (shake_ > 0.25f || spin_ > 0.25f) {
      const uint8_t edgeA = (uint8_t)(50.0f + 80.0f * wind_);
      for (int16_t y = stripY; y < yEnd; ++y) {
        if (y < 0 || y >= SCREEN_H) continue;
        if (((y + (int)(timeSec_ * 30.0f)) & 3) != 0) continue;
        blendPx(stripBuf, stripY, stripH, stripW, 1, y, c, edgeA);
        blendPx(stripBuf, stripY, stripH, stripW, (int16_t)(w - 2), y, c, edgeA);
      }
    }
  }

  void drawFlash(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                 int16_t stripW) const {
    const int16_t w = (stripW < SCREEN_W) ? stripW : (int16_t)SCREEN_W;
    const uint16_t white = rgb565BE(255, 252, 240);
    const uint8_t core = (uint8_t)(flash_ * 90.0f);
    const uint8_t rim = (uint8_t)(flash_ * 170.0f);
    const int16_t yEnd = (int16_t)(stripY + stripH);

    for (int16_t y = stripY; y < yEnd; ++y) {
      if (y < 0 || y >= SCREEN_H) continue;
      uint16_t *row = &stripBuf[(int)(y - stripY) * (int)stripW];
      const bool yEdge = (y < 6) || (y >= SCREEN_H - 6);
      for (int16_t x = 0; x < w; ++x) {
        const bool xEdge = (x < 6) || (x >= w - 6);
        const uint8_t a = (xEdge || yEdge) ? rim : core;
        if (a == 0) continue;
        row[x] = blendBE(row[x], white, a);
      }
    }
  }

  void drawZeroGStars(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                      int16_t stripW) const {
    const int16_t w = (stripW < SCREEN_W) ? stripW : (int16_t)SCREEN_W;
    const uint8_t alpha = (uint8_t)(80.0f + zeroG_ * 150.0f);
    const uint16_t gold = rgb565BE(255, 236, 160);
    const uint16_t ice = rgb565BE(180, 220, 255);
    const int tw = (int)(timeSec_ * 10.0f);

    auto star = [&](int16_t x, int16_t y, uint16_t color) {
      blendPx(stripBuf, stripY, stripH, stripW, x, y, color, alpha);
      blendPx(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y, color,
              (uint8_t)(alpha / 2));
      blendPx(stripBuf, stripY, stripH, stripW, (int16_t)(x - 1), y, color,
              (uint8_t)(alpha / 2));
      blendPx(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), color,
              (uint8_t)(alpha / 2));
      blendPx(stripBuf, stripY, stripH, stripW, x, (int16_t)(y - 1), color,
              (uint8_t)(alpha / 2));
    };

    for (int i = 0; i < 10; ++i) {
      const int16_t x = (int16_t)(12 + i * 30);
      const int16_t yTop = (int16_t)(3 + ((tw + i * 3) & 3));
      const int16_t yBot = (int16_t)(SCREEN_H - 5 - ((tw + i * 5) & 3));
      star(x, yTop, (i & 1) ? gold : ice);
      star(x, yBot, (i & 1) ? ice : gold);
    }
    for (int i = 0; i < 6; ++i) {
      const int16_t y = (int16_t)(28 + i * 34);
      const int16_t xL = (int16_t)(3 + ((tw + i) & 2));
      const int16_t xR = (int16_t)(w - 5 - ((tw + i * 2) & 2));
      star(xL, y, gold);
      star(xR, y, ice);
    }
  }
};

}  // namespace totoro
