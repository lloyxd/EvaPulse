/*
  EvaPulse TotoroBuddy — 40-slot zero-heap particle system.
  Leaves, rain, acorns, sparkles, sleepy Zs, landing puffs, and musical notes.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "../prng.h"
#include "rle_sprite.h"

namespace totoro {

enum ParticleType : uint8_t {
  PARTICLE_LEAF = 0,
  PARTICLE_RAIN,
  PARTICLE_ACORN,
  PARTICLE_SPARKLE,
  PARTICLE_ZZZ,
  PARTICLE_PUFF,
  PARTICLE_NOTE,
  PARTICLE_TYPE_COUNT
};

class ParticleSystem {
public:
  static constexpr int MAX_PARTICLES = 40;
  static constexpr int16_t GROUND_Y = 218;

  ParticleSystem() { clear(); }

  void clear() {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
      slots_[i].active = false;
    }
    liveCount_ = 0;
  }

  int liveCount() const { return liveCount_; }

  void update(float dtSec, float gravX, float gravY) {
    if (dtSec <= 0.0f) return;
    if (dtSec > 0.05f) dtSec = 0.05f;
    liveCount_ = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
      Particle &p = slots_[i];
      if (!p.active) continue;
      p.life -= dtSec;
      if (p.life <= 0.0f) {
        p.active = false;
        continue;
      }
      stepParticle(p, dtSec, gravX, gravY);
      if (p.active) ++liveCount_;
    }
  }

  void spawnBurst(ParticleType t, float x, float y, int count, Rng &rng) {
    if (count <= 0) return;
    for (int n = 0; n < count; ++n) {
      Particle *slot = allocSlot();
      if (!slot) return;
      Particle &p = *slot;
      p.active = true;
      p.type = t;
      p.x = x + rng.rangeFloat(-4.0f, 4.0f);
      p.y = y + rng.rangeFloat(-3.0f, 3.0f);
      p.age = 0.0f;
      p.phase = rng.rangeFloat(0.0f, 6.2831853f);
      p.spin = rng.rangeFloat(-4.0f, 4.0f);
      switch (t) {
        case PARTICLE_LEAF:
          p.vx = rng.rangeFloat(-18.0f, 18.0f);
          p.vy = rng.rangeFloat(-28.0f, -8.0f);
          p.maxLife = rng.rangeFloat(1.4f, 2.4f);
          p.size = rng.rangeFloat(2.0f, 3.5f);
          break;
        case PARTICLE_RAIN:
          p.vx = rng.rangeFloat(-8.0f, 8.0f);
          p.vy = rng.rangeFloat(90.0f, 140.0f);
          p.maxLife = rng.rangeFloat(0.6f, 1.1f);
          p.size = rng.rangeFloat(4.0f, 7.0f);
          break;
        case PARTICLE_ACORN:
          p.vx = rng.rangeFloat(-40.0f, 40.0f);
          p.vy = rng.rangeFloat(-70.0f, -30.0f);
          p.maxLife = rng.rangeFloat(1.6f, 2.6f);
          p.size = 3.0f;
          break;
        case PARTICLE_SPARKLE:
          p.vx = rng.rangeFloat(-12.0f, 12.0f);
          p.vy = rng.rangeFloat(-16.0f, 4.0f);
          p.maxLife = rng.rangeFloat(0.35f, 0.7f);
          p.size = rng.rangeFloat(2.0f, 4.0f);
          break;
        case PARTICLE_ZZZ:
          p.vx = rng.rangeFloat(4.0f, 12.0f);
          p.vy = rng.rangeFloat(-18.0f, -10.0f);
          p.maxLife = rng.rangeFloat(1.2f, 2.0f);
          p.size = rng.rangeFloat(3.0f, 5.0f);
          break;
        case PARTICLE_PUFF:
          p.vx = rng.rangeFloat(-16.0f, 16.0f);
          p.vy = rng.rangeFloat(-10.0f, -2.0f);
          p.maxLife = rng.rangeFloat(0.28f, 0.5f);
          p.size = rng.rangeFloat(2.0f, 4.0f);
          break;
        case PARTICLE_NOTE:
        default:
          p.vx = rng.rangeFloat(-10.0f, 10.0f);
          p.vy = rng.rangeFloat(-26.0f, -14.0f);
          p.maxLife = rng.rangeFloat(0.9f, 1.6f);
          p.size = 4.0f;
          break;
      }
      p.life = p.maxLife;
    }
  }

  void spawnRain(int count, Rng &rng) {
    if (count <= 0) return;
    for (int n = 0; n < count; ++n) {
      Particle *slot = allocSlot();
      if (!slot) return;
      Particle &p = *slot;
      p.active = true;
      p.type = PARTICLE_RAIN;
      p.x = rng.rangeFloat(0.0f, (float)(SCREEN_W - 1));
      p.y = rng.rangeFloat(-20.0f, 8.0f);
      p.vx = rng.rangeFloat(-6.0f, 6.0f);
      p.vy = rng.rangeFloat(100.0f, 150.0f);
      p.maxLife = rng.rangeFloat(1.4f, 2.2f);
      p.life = p.maxLife;
      p.age = 0.0f;
      p.phase = rng.rangeFloat(0.0f, 6.2831853f);
      p.spin = 0.0f;
      p.size = rng.rangeFloat(5.0f, 8.0f);
    }
  }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
      const Particle &p = slots_[i];
      if (!p.active) continue;
      drawParticle(stripBuf, stripY, stripH, stripW, p);
    }
  }

private:
  struct Particle {
    bool active;
    ParticleType type;
    float x, y;
    float vx, vy;
    float life, maxLife;
    float age;
    float phase;
    float spin;
    float size;
  };

  Particle slots_[MAX_PARTICLES];
  int liveCount_;

  Particle *allocSlot() {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
      if (!slots_[i].active) return &slots_[i];
    }
    // Recycle the slot closest to expiry.
    int best = 0;
    float bestLife = slots_[0].life;
    for (int i = 1; i < MAX_PARTICLES; ++i) {
      if (slots_[i].life < bestLife) {
        bestLife = slots_[i].life;
        best = i;
      }
    }
    return &slots_[best];
  }

  void stepParticle(Particle &p, float dt, float gravX, float gravY) {
    p.age += dt;
    p.phase += p.spin * dt;
    switch (p.type) {
      case PARTICLE_LEAF:
        p.vx += gravX * 18.0f * dt + sinf(p.age * 5.0f + p.phase) * 22.0f * dt;
        p.vy += (8.0f + gravY * 10.0f) * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        break;
      case PARTICLE_RAIN:
        p.vx += gravX * 80.0f * dt;
        p.vy += (40.0f + gravY * 50.0f) * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.y > (float)SCREEN_H + 8.0f) p.active = false;
        break;
      case PARTICLE_ACORN:
        p.vx += gravX * 30.0f * dt;
        p.vy += (140.0f + gravY * 40.0f) * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.y >= (float)GROUND_Y) {
          p.y = (float)GROUND_Y;
          p.vy = -p.vy * 0.45f;
          p.vx *= 0.72f;
          if (p.vy > -12.0f && p.vy < 12.0f) p.vy = 0.0f;
        }
        break;
      case PARTICLE_SPARKLE:
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        break;
      case PARTICLE_ZZZ:
        p.x += (p.vx + sinf(p.age * 3.0f) * 6.0f) * dt;
        p.y += p.vy * dt;
        break;
      case PARTICLE_PUFF:
        p.size += 10.0f * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.vx *= 0.92f;
        break;
      case PARTICLE_NOTE:
      default:
        p.x += (p.vx + sinf(p.age * 4.0f + p.phase) * 8.0f) * dt;
        p.y += p.vy * dt;
        break;
    }
    if (p.x < -12.0f || p.x > (float)SCREEN_W + 12.0f) {
      if (p.type != PARTICLE_RAIN) p.active = false;
    }
  }

  static void plot(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW, int16_t x, int16_t y, uint16_t c) {
    plotStripPixel(stripBuf, stripY, stripH, stripW, x, y, c);
  }

  static void drawParticle(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                           int16_t stripW, const Particle &p) {
    const int16_t x = gfxRoundToI16(p.x);
    const int16_t y = gfxRoundToI16(p.y);
    const float fade = (p.maxLife > 0.0f) ? (p.life / p.maxLife) : 0.0f;
    switch (p.type) {
      case PARTICLE_LEAF: {
        const uint16_t c = rgb565BE(70, (uint8_t)(140 + (int)(40.0f * fade)), 48);
        plot(stripBuf, stripY, stripH, stripW, x, y, c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y, c);
        plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x - 1), y,
             rgb565BE(46, 110, 40));
        break;
      }
      case PARTICLE_RAIN: {
        const uint16_t c = rgb565BE(150, 186, 220);
        const int16_t len = (int16_t)p.size;
        const int16_t dx = (p.vx >= 0.0f) ? 1 : -1;
        for (int16_t i = 0; i < len; ++i) {
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + dx * (i / 3)),
               (int16_t)(y + i), c);
        }
        break;
      }
      case PARTICLE_ACORN: {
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
        break;
      }
      case PARTICLE_SPARKLE: {
        const bool gold = ((int)(p.phase * 10.0f) & 1) == 0;
        const uint16_t c =
            gold ? rgb565BE(255, 220, 80) : rgb565BE(120, 230, 240);
        const int16_t arm = (fade > 0.5f) ? 2 : 1;
        plot(stripBuf, stripY, stripH, stripW, x, y, rgb565BE(255, 255, 230));
        for (int16_t i = 1; i <= arm; ++i) {
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + i), y, c);
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x - i), y, c);
          plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + i), c);
          plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y - i), c);
        }
        break;
      }
      case PARTICLE_ZZZ: {
        const uint16_t c = rgb565BE(230, 230, 240);
        const int16_t s = (int16_t)p.size;
        for (int16_t i = 0; i < s; ++i) {
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + i), y, c);
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + s - 1 - i),
               (int16_t)(y + i), c);
          plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + i),
               (int16_t)(y + s - 1), c);
        }
        break;
      }
      case PARTICLE_PUFF: {
        const uint8_t a = (uint8_t)(180.0f * fade);
        const uint16_t c = rgb565BE(240, 240, 236);
        const int16_t r = (int16_t)p.size;
        for (int16_t dy = (int16_t)(-r); dy <= r; ++dy) {
          for (int16_t dx = (int16_t)(-r); dx <= r; ++dx) {
            if (dx * dx + dy * dy > r * r) continue;
            uint16_t *px = stripPixelPtr(stripBuf, stripY, stripH, stripW,
                                         (int16_t)(x + dx), (int16_t)(y + dy));
            if (px) *px = blendBE(*px, c, a);
          }
        }
        break;
      }
      case PARTICLE_NOTE:
      default: {
        const uint16_t c = rgb565BE(40, 40, 48);
        plot(stripBuf, stripY, stripH, stripW, x, y, c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y, c);
        plot(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 2), (int16_t)(y - 3),
             c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 2), (int16_t)(y - 2),
             c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 2), (int16_t)(y - 1),
             c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 2), y, c);
        plot(stripBuf, stripY, stripH, stripW, (int16_t)(x + 3), (int16_t)(y - 3),
             c);
        break;
      }
    }
  }
};

}  // namespace totoro
