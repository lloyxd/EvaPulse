/*
  EvaPulse TotoroBuddy — Studio Ghibli Susuwatari soot sprites.
  Six tiny fuzzy black meadow critters with blinking white eyes that look
  toward movement. Strip-clipped BIG-ENDIAN RGB565 writes, zero heap.
*/
#pragma once

#include <stdint.h>
#include <math.h>
#include <cmath>

#include "../app_types.h"
#include "../board_pins.h"
#include "../prng.h"
#include "rle_sprite.h"

namespace totoro {

class SootSprites {
public:
  static constexpr int COUNT = 6;
  static constexpr float GRASS_Y_MIN = 214.0f;
  static constexpr float GRASS_Y_MAX = 220.0f;

  SootSprites() { reset(); }

  void reset() {
    timeSec_ = 0.0f;
    for (int i = 0; i < COUNT; ++i) {
      Sprite &s = sprites_[i];
      s.x = 28.0f + 48.0f * (float)i;
      s.y = grassY(i);
      s.vx = (i & 1) ? 11.0f : -9.0f;
      s.vy = 0.0f;
      s.radius = (i & 1) ? 5 : 4;
      s.blinkT = 1.4f + 0.37f * (float)i;
      s.blinkHold = 0.0f;
      s.hopT = 0.8f + 0.55f * (float)i;
      s.scatterT = 0.0f;
      s.lookX = (s.vx >= 0.0f) ? 1 : -1;
      s.airborne = false;
    }
  }

  int activeCount() const { return COUNT; }

  float spriteX(int i) const {
    if (i < 0 || i >= COUNT) return 0.0f;
    return sprites_[i].x;
  }

  float spriteY(int i) const {
    if (i < 0 || i >= COUNT) return 0.0f;
    return sprites_[i].y;
  }

  void scatter(float impulse, float tiltX, Rng &rng) {
    if (!std::isfinite(impulse)) impulse = 0.6f;
    if (impulse < 0.0f) impulse = -impulse;
    if (impulse < 0.25f) impulse = 0.25f;
    if (impulse > 3.0f) impulse = 3.0f;
    if (!std::isfinite(tiltX)) tiltX = 0.0f;
    if (tiltX < -1.0f) tiltX = -1.0f;
    if (tiltX > 1.0f) tiltX = 1.0f;

    for (int i = 0; i < COUNT; ++i) {
      Sprite &s = sprites_[i];
      const float ang = rng.rangeFloat(0.0f, 6.2831853f);
      const float speed = rng.rangeFloat(42.0f, 96.0f) * impulse;
      s.vx = cosf(ang) * speed + tiltX * 28.0f * impulse;
      s.vy = -fabsf(sinf(ang)) * speed * 0.85f - rng.rangeFloat(36.0f, 78.0f) * impulse;
      s.airborne = true;
      s.scatterT = rng.rangeFloat(0.85f, 1.45f);
      s.hopT = 0.0f;
      s.lookX = (s.vx >= 0.0f) ? 1 : -1;
    }
  }

  void update(float dtSec, float tiltX, bool upsideDown, Rng &rng) {
    if (!std::isfinite(dtSec) || dtSec <= 0.0f) return;
    if (dtSec > 0.05f) dtSec = 0.05f;
    if (!std::isfinite(tiltX)) tiltX = 0.0f;
    if (tiltX < -1.0f) tiltX = -1.0f;
    if (tiltX > 1.0f) tiltX = 1.0f;
    timeSec_ += dtSec;

    const float gravity = upsideDown ? -168.0f : 168.0f;

    for (int i = 0; i < COUNT; ++i) {
      Sprite &s = sprites_[i];
      stepBlink(s, dtSec, rng);
      if (s.scatterT > 0.0f) {
        s.scatterT -= dtSec;
        if (s.scatterT < 0.0f) s.scatterT = 0.0f;
      }

      if (s.airborne || s.scatterT > 0.0f) {
        stepAirborne(s, i, dtSec, tiltX, gravity, upsideDown);
      } else {
        stepIdle(s, i, dtSec, tiltX, upsideDown, rng);
      }

      if (s.vx > 0.8f) s.lookX = 1;
      else if (s.vx < -0.8f) s.lookX = -1;
    }
  }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;
    for (int i = 0; i < COUNT; ++i) {
      drawSprite(stripBuf, stripY, stripH, stripW, sprites_[i]);
    }
  }

private:
  struct Sprite {
    float x;
    float y;
    float vx;
    float vy;
    int8_t radius;
    float blinkT;
    float blinkHold;
    float hopT;
    float scatterT;
    int8_t lookX;
    bool airborne;
  };

  Sprite sprites_[COUNT];
  float timeSec_;

  static float grassY(int i) {
    return GRASS_Y_MIN + (float)((i * 3) % 7);
  }

  static float restY(const Sprite &s, int i, bool upsideDown) {
    if (upsideDown) return 18.0f + (float)s.radius + (float)(i % 3);
    return grassY(i);
  }

  static void stepBlink(Sprite &s, float dtSec, Rng &rng) {
    if (s.blinkHold > 0.0f) {
      s.blinkHold -= dtSec;
      if (s.blinkHold < 0.0f) s.blinkHold = 0.0f;
      return;
    }
    s.blinkT -= dtSec;
    if (s.blinkT <= 0.0f) {
      s.blinkHold = 0.09f;
      s.blinkT = rng.rangeFloat(1.6f, 3.4f);
    }
  }

  void stepIdle(Sprite &s, int i, float dtSec, float tiltX, bool upsideDown,
                Rng &rng) {
    s.hopT -= dtSec;
    s.vx += tiltX * 46.0f * dtSec;
    const float wander = sinf(timeSec_ * (1.15f + 0.18f * (float)i) + (float)i);
    s.vx += wander * 18.0f * dtSec;
    s.vx *= (1.0f - 1.35f * dtSec);
    if (s.vx > 22.0f) s.vx = 22.0f;
    if (s.vx < -22.0f) s.vx = -22.0f;

    if (s.hopT <= 0.0f) {
      s.vy = upsideDown ? rng.rangeFloat(18.0f, 32.0f)
                        : rng.rangeFloat(-32.0f, -18.0f);
      s.airborne = true;
      s.hopT = rng.rangeFloat(1.8f, 4.2f);
    }

    s.x += s.vx * dtSec;
    const float targetY = restY(s, i, upsideDown);
    const float bob = sinf(timeSec_ * 5.2f + (float)i * 1.3f) * 0.7f;
    s.y += (targetY + bob - s.y) * (8.0f * dtSec);
    wrapX(s);
  }

  void stepAirborne(Sprite &s, int i, float dtSec, float tiltX, float gravity,
                    bool upsideDown) {
    s.vx += tiltX * 70.0f * dtSec;
    s.vy += gravity * dtSec;
    s.vx *= (1.0f - 0.35f * dtSec);
    s.x += s.vx * dtSec;
    s.y += s.vy * dtSec;
    wrapX(s);

    const float floorY = restY(s, i, upsideDown);
    const bool landed = upsideDown ? (s.y <= floorY) : (s.y >= floorY);
    if (landed) {
      s.y = floorY;
      if (fabsf(s.vy) > 22.0f && s.scatterT > 0.15f) {
        s.vy = -s.vy * 0.38f;
        s.vx *= 0.82f;
      } else {
        s.vy = 0.0f;
        s.airborne = false;
        s.vx *= 0.55f;
      }
    }

    if (upsideDown) {
      if (s.y > (float)(SCREEN_H - 8)) {
        s.y = (float)(SCREEN_H - 8);
        s.vy = -fabsf(s.vy) * 0.3f;
      }
    } else if (s.y < 10.0f) {
      s.y = 10.0f;
      s.vy = fabsf(s.vy) * 0.3f;
    }
  }

  static void wrapX(Sprite &s) {
    const float r = (float)s.radius + 2.0f;
    if (s.x < r) {
      s.x = r;
      s.vx = fabsf(s.vx) * 0.7f;
    } else if (s.x > (float)SCREEN_W - r) {
      s.x = (float)SCREEN_W - r;
      s.vx = -fabsf(s.vx) * 0.7f;
    }
  }

  static void drawSprite(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                         int16_t stripW, const Sprite &s) {
    const int16_t cx = gfxRoundToI16(s.x);
    const int16_t cy = gfxRoundToI16(s.y);
    const int16_t r = (int16_t)s.radius;
    const int16_t stripBot = (int16_t)(stripY + stripH - 1);
    if (cy + r + 2 < stripY || cy - r - 2 > stripBot) return;

    const uint16_t body = rgb565BE(16, 14, 18);
    const uint16_t fuzz = rgb565BE(38, 34, 42);
    const uint16_t eye = rgb565BE(248, 248, 252);
    const uint16_t pupil = rgb565BE(8, 8, 10);

    for (int16_t dy = (int16_t)(-r); dy <= r; ++dy) {
      for (int16_t dx = (int16_t)(-r); dx <= r; ++dx) {
        const int d2 = (int)dx * (int)dx + (int)dy * (int)dy;
        if (d2 > (int)r * (int)r) continue;
        plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(cx + dx),
                       (int16_t)(cy + dy), body);
      }
    }

    // Fuzzy spiky edge dots so the silhouette reads as soot, not a marble.
    static const int8_t kSpike[8][2] = {
        {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};
    for (int k = 0; k < 8; ++k) {
      const int16_t sx = (int16_t)(cx + (int)kSpike[k][0] * (r + 1));
      const int16_t sy = (int16_t)(cy + (int)kSpike[k][1] * (r + 1));
      plotStripPixel(stripBuf, stripY, stripH, stripW, sx, sy, fuzz);
      if ((k & 1) == 0) {
        plotStripPixel(stripBuf, stripY, stripH, stripW,
                       (int16_t)(sx + kSpike[k][0]),
                       (int16_t)(sy + kSpike[k][1]), body);
      }
    }

    const int16_t eyeY = (int16_t)(cy - 1);
    const int16_t leftX = (int16_t)(cx - 2);
    const int16_t rightX = (int16_t)(cx + 1);
    if (s.blinkHold > 0.0f) {
      plotStripPixel(stripBuf, stripY, stripH, stripW, leftX, eyeY, fuzz);
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(leftX + 1),
                     eyeY, fuzz);
      plotStripPixel(stripBuf, stripY, stripH, stripW, rightX, eyeY, fuzz);
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(rightX + 1),
                     eyeY, fuzz);
      return;
    }

    plotStripPixel(stripBuf, stripY, stripH, stripW, leftX, eyeY, eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(leftX + 1), eyeY,
                   eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, leftX, (int16_t)(eyeY + 1),
                   eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(leftX + 1),
                   (int16_t)(eyeY + 1), eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, rightX, eyeY, eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(rightX + 1), eyeY,
                   eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, rightX, (int16_t)(eyeY + 1),
                   eye);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(rightX + 1),
                   (int16_t)(eyeY + 1), eye);

    const int16_t look = (s.lookX >= 0) ? 1 : 0;
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(leftX + look),
                   eyeY, pupil);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(rightX + look),
                   eyeY, pupil);
  }
};

}  // namespace totoro
