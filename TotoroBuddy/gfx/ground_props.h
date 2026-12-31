/*
  EvaPulse TotoroBuddy — interactive meadow-floor props.
  Rolling red play-ball (tilt + Chu/Chibi bounce), three seed-dance sprouts,
  and a dropped bouncing acorn during earthquake shakes. Strip-clipped
  BIG-ENDIAN RGB565 writes, zero heap.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "rle_sprite.h"

namespace totoro {

class GroundProps {
public:
  static constexpr int16_t GROUND_Y = 218;
  static constexpr int SPROUT_COUNT = 3;
  static constexpr float BALL_RADIUS = 6.0f;

  GroundProps() { reset(); }

  void reset() {
    ballX_ = 160.0f;
    ballY_ = (float)GROUND_Y - BALL_RADIUS;
    ballVx_ = 28.0f;
    ballVy_ = 0.0f;
    ballSpin_ = 0.0f;
    timeSec_ = 0.0f;
    lastScene_ = SCENE_FREE_ROAM;
    sproutGrow_ = 0.18f;
    acornActive_ = false;
    acornX_ = 0.0f;
    acornY_ = 0.0f;
    acornVx_ = 0.0f;
    acornVy_ = 0.0f;
    acornLife_ = 0.0f;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      actorX_[i] = 80.0f + 70.0f * (float)i;
      actorY_[i] = (float)GROUND_Y;
      actorHalfW_[i] = (i == 0) ? 26.0f : ((i == 1) ? 15.0f : 9.0f);
      actorPresent_[i] = false;
    }
  }

  void kickBall(float vx, float vy) {
    ballVx_ += vx;
    ballVy_ += vy;
    clampBallSpeed();
  }

  void dropAcorn(float x = 160.0f) {
    acornActive_ = true;
    acornX_ = x;
    if (acornX_ < 12.0f) acornX_ = 12.0f;
    if (acornX_ > (float)(SCREEN_W - 12)) acornX_ = (float)(SCREEN_W - 12);
    acornY_ = 150.0f;
    acornVx_ = (x < 160.0f) ? 36.0f : -36.0f;
    acornVy_ = -20.0f;
    acornLife_ = 2.8f;
  }

  float ballX() const { return ballX_; }
  float ballY() const { return ballY_; }
  float sproutGrow() const { return sproutGrow_; }
  bool acornActive() const { return acornActive_; }

  void update(float dtSec, float tiltX, TrioScene scene,
              const ActorRenderState *actors) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    if (dtSec > 0.05f) dtSec = 0.05f;
    if (tiltX < -1.0f) tiltX = -1.0f;
    if (tiltX > 1.0f) tiltX = 1.0f;
    timeSec_ += dtSec;

    cacheActors(actors);

    if (scene == SCENE_EARTHQUAKE && lastScene_ != SCENE_EARTHQUAKE) {
      dropAcorn(96.0f + 40.0f * sinf(timeSec_ * 3.1f));
      kickBall(tiltX * 40.0f, -90.0f);
    }
    lastScene_ = scene;

    stepBall(dtSec, tiltX, scene);
    stepSprouts(dtSec, scene);
    stepAcorn(dtSec, tiltX);
  }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;
    drawSprouts(stripBuf, stripY, stripH, stripW);
    if (acornActive_) drawAcorn(stripBuf, stripY, stripH, stripW);
    drawBall(stripBuf, stripY, stripH, stripW);
  }

private:
  float ballX_;
  float ballY_;
  float ballVx_;
  float ballVy_;
  float ballSpin_;
  float timeSec_;
  TrioScene lastScene_;
  float sproutGrow_;
  bool acornActive_;
  float acornX_;
  float acornY_;
  float acornVx_;
  float acornVy_;
  float acornLife_;
  float actorX_[CHAR_COUNT];
  float actorY_[CHAR_COUNT];
  float actorHalfW_[CHAR_COUNT];
  bool actorPresent_[CHAR_COUNT];

  static constexpr int16_t kSproutX[SPROUT_COUNT] = {46, 128, 214};

  void cacheActors(const ActorRenderState *actors) {
    for (int i = 0; i < CHAR_COUNT; ++i) actorPresent_[i] = false;
    if (!actors) return;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      const ActorRenderState &a = actors[i];
      CharId id = a.id;
      if (id >= CHAR_COUNT) id = (CharId)i;
      actorX_[id] = a.x;
      actorY_[id] = a.y;
      actorPresent_[id] = true;
    }
  }

  void clampBallSpeed() {
    if (ballVx_ > 180.0f) ballVx_ = 180.0f;
    if (ballVx_ < -180.0f) ballVx_ = -180.0f;
    if (ballVy_ > 220.0f) ballVy_ = 220.0f;
    if (ballVy_ < -220.0f) ballVy_ = -220.0f;
  }

  void stepBall(float dt, float tiltX, TrioScene scene) {
    const float gravity = 210.0f;
    ballVx_ += tiltX * 140.0f * dt;
    ballVy_ += gravity * dt;
    ballVx_ *= (1.0f - 0.55f * dt);
    ballX_ += ballVx_ * dt;
    ballY_ += ballVy_ * dt;
    ballSpin_ += ballVx_ * dt * 0.18f;

    const float r = BALL_RADIUS;
    if (ballX_ < r) {
      ballX_ = r;
      ballVx_ = fabsf(ballVx_) * 0.78f;
    } else if (ballX_ > (float)SCREEN_W - r) {
      ballX_ = (float)SCREEN_W - r;
      ballVx_ = -fabsf(ballVx_) * 0.78f;
    }

    const float floorY = (float)GROUND_Y - r;
    if (ballY_ > floorY) {
      ballY_ = floorY;
      if (ballVy_ > 18.0f) {
        ballVy_ = -ballVy_ * 0.52f;
      } else {
        ballVy_ = 0.0f;
      }
      ballVx_ *= 0.985f;
    }
    if (ballY_ < r + 8.0f) {
      ballY_ = r + 8.0f;
      ballVy_ = fabsf(ballVy_) * 0.40f;
    }

    bounceOffActor(CHAR_CHU);
    bounceOffActor(CHAR_CHIBI);
    if (scene == SCENE_BALL_PASS) {
      bounceOffActor(CHAR_BIG);
    }
    clampBallSpeed();
  }

  void bounceOffActor(CharId id) {
    if (id >= CHAR_COUNT || !actorPresent_[id]) return;
    const float dx = ballX_ - actorX_[id];
    const float dy = ballY_ - (actorY_[id] - 10.0f);
    const float reach = actorHalfW_[id] + BALL_RADIUS;
    if (dx * dx + dy * dy > reach * reach) return;
    if (fabsf(dx) < 0.001f && fabsf(dy) < 0.001f) {
      ballVx_ = (ballVx_ >= 0.0f) ? 70.0f : -70.0f;
      ballVy_ = -80.0f;
      return;
    }
    const float dist = sqrtf(dx * dx + dy * dy);
    const float nx = dx / dist;
    const float ny = dy / dist;
    const float vn = ballVx_ * nx + ballVy_ * ny;
    if (vn < 0.0f) {
      ballVx_ -= 1.65f * vn * nx;
      ballVy_ -= 1.65f * vn * ny;
    } else {
      ballVx_ += nx * 55.0f;
      ballVy_ += ny * 35.0f - 40.0f;
    }
    ballX_ = actorX_[id] + nx * (reach + 0.4f);
    ballY_ = (actorY_[id] - 10.0f) + ny * (reach + 0.4f);
  }

  void stepSprouts(float dt, TrioScene scene) {
    const float target = (scene == SCENE_SEED_DANCE) ? 1.0f : 0.18f;
    const float rate = (scene == SCENE_SEED_DANCE) ? 0.55f : 0.35f;
    if (sproutGrow_ < target) {
      sproutGrow_ += rate * dt;
      if (sproutGrow_ > target) sproutGrow_ = target;
    } else if (sproutGrow_ > target) {
      sproutGrow_ -= rate * dt;
      if (sproutGrow_ < target) sproutGrow_ = target;
    }
  }

  void stepAcorn(float dt, float tiltX) {
    if (!acornActive_) return;
    acornLife_ -= dt;
    acornVx_ += tiltX * 50.0f * dt;
    acornVy_ += 240.0f * dt;
    acornX_ += acornVx_ * dt;
    acornY_ += acornVy_ * dt;
    if (acornX_ < 6.0f) {
      acornX_ = 6.0f;
      acornVx_ = fabsf(acornVx_) * 0.6f;
    } else if (acornX_ > (float)(SCREEN_W - 6)) {
      acornX_ = (float)(SCREEN_W - 6);
      acornVx_ = -fabsf(acornVx_) * 0.6f;
    }
    if (acornY_ >= (float)GROUND_Y - 2.0f) {
      acornY_ = (float)GROUND_Y - 2.0f;
      acornVy_ = -acornVy_ * 0.48f;
      acornVx_ *= 0.74f;
      if (acornVy_ > -14.0f && acornVy_ < 14.0f) acornVy_ = 0.0f;
    }
    if (acornLife_ <= 0.0f) acornActive_ = false;
  }

  static void plot(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW, int16_t x, int16_t y, uint16_t c) {
    plotStripPixel(stripBuf, stripY, stripH, stripW, x, y, c);
  }

  void drawBall(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                int16_t stripW) const {
    const int16_t cx = gfxRoundToI16(ballX_);
    const int16_t cy = gfxRoundToI16(ballY_);
    const int16_t r = (int16_t)BALL_RADIUS;
    const int16_t stripBot = (int16_t)(stripY + stripH - 1);
    if (cy + r < stripY || cy - r > stripBot) return;

    const uint16_t red = rgb565BE(214, 42, 48);
    const uint16_t dark = rgb565BE(132, 22, 28);
    const uint16_t shine = rgb565BE(255, 196, 188);
    const uint16_t stripe = rgb565BE(248, 236, 220);

    for (int16_t dy = (int16_t)(-r); dy <= r; ++dy) {
      const int16_t y = (int16_t)(cy + dy);
      if (y < stripY || y > stripBot) continue;
      for (int16_t dx = (int16_t)(-r); dx <= r; ++dx) {
        if (dx * dx + dy * dy > r * r) continue;
        const int16_t x = (int16_t)(cx + dx);
        uint16_t c = red;
        if (dx * dx + dy * dy >= (r - 1) * (r - 1)) c = dark;
        const int spin = (int)ballSpin_;
        if (((dx + spin) & 3) == 0 && dy > -2 && dy < 3) c = stripe;
        if (dx == -2 && dy == -2) c = shine;
        plot(stripBuf, stripY, stripH, stripW, x, y, c);
      }
    }
  }

  void drawSprouts(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW) const {
    const uint16_t stem = rgb565BE(46, 122, 42);
    const uint16_t leaf = rgb565BE(78, 168, 58);
    const uint16_t leafDark = rgb565BE(36, 96, 34);
    const int16_t height = (int16_t)(4.0f + sproutGrow_ * 16.0f);

    for (int i = 0; i < SPROUT_COUNT; ++i) {
      const int16_t x = kSproutX[i];
      const int sway =
          (int)gfxRoundToI16(sinf(timeSec_ * 3.4f + (float)i * 1.7f) * (1.0f + sproutGrow_ * 2.0f));
      for (int16_t h = 0; h < height; ++h) {
        const int16_t y = (int16_t)(GROUND_Y - 1 - h);
        const int16_t sx = (int16_t)(x + (sway * h) / (height > 0 ? height : 1));
        plot(stripBuf, stripY, stripH, stripW, sx, y, stem);
      }
      const int16_t topY = (int16_t)(GROUND_Y - height);
      const int16_t topX = (int16_t)(x + sway);
      plot(stripBuf, stripY, stripH, stripW, topX, topY, leaf);
      plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX - 2),
           (int16_t)(topY + 1), leafDark);
      plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX - 1), topY, leaf);
      plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX + 1), topY, leaf);
      plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX + 2),
           (int16_t)(topY + 1), leaf);
      if (sproutGrow_ > 0.55f) {
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX - 3),
             (int16_t)(topY + 2), leaf);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(topX + 3),
             (int16_t)(topY + 2), leafDark);
      }
    }
  }

  void drawAcorn(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                 int16_t stripW) const {
    const int16_t x = gfxRoundToI16(acornX_);
    const int16_t y = gfxRoundToI16(acornY_);
    const uint16_t body = rgb565BE(168, 112, 48);
    const uint16_t cap = rgb565BE(96, 64, 28);
    plot(stripBuf, stripY, stripH, stripW, x, y, body);
    plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y, body);
    plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), body);
    plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), (int16_t)(y + 1),
         body);
    plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y - 1), cap);
    plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), (int16_t)(y - 1),
         cap);
    plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), (int16_t)(y - 2),
         cap);
  }
};

}  // namespace totoro
