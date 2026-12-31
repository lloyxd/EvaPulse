/*
  EvaPulse TotoroBuddy — portable 2D physics world for the Totoro trio.
  Pure C++17: no Arduino, no sprites_meta.h. Host tests pass mock PackedCharDesc
  tables; ESP32 firmware passes the generated LinkClick character descriptors.
*/
#pragma once

#include "../app_types.h"
#include "../prng.h"

#include <cmath>
#include <cstdint>

namespace totoro {

#ifndef TOTORO_SANITIZE_FINITE_DEFINED
#define TOTORO_SANITIZE_FINITE_DEFINED
inline float sanitizeFinite(float v, float fallback = 0.0f) {
  return std::isfinite(v) ? v : fallback;
}
#endif

struct PhysicsBody {
  float x;
  float y;
  float vx;
  float vy;
  float mass;
  float restitution;
  bool grounded;
  float squashX;
  float squashY;
  float squashVelX;
  float squashVelY;
  float halfW;
  float bodyH;
  float walkTargetVx;
  bool walkDrive;
};

struct PhysicsEvents {
  bool bellyBounceEvent;
  CharId bellyBounceSmall;
  bool buddyBumpEvent;
  bool wallHit[CHAR_COUNT];
  bool floorHit[CHAR_COUNT];
  bool ceilingHit[CHAR_COUNT];
  bool landed[CHAR_COUNT];
  float wallHitX[CHAR_COUNT];
  float wallHitY[CHAR_COUNT];
};

using PhysicsCollisionFn = void (*)(CharId id, float x, float y, void *user);

class PhysicsWorld {
public:
  // SCREEN_W / SCREEN_H / GROUND_Y / CEIL_Y — named without macros so this
  // header stays independent of board_pins.h.
  static constexpr int ScreenW = 320;
  static constexpr int ScreenH = 240;
  static constexpr float GroundY = 218.0f;
  static constexpr float CeilY = 66.0f;

  static constexpr float kTiltAccel = 460.0f;
  static constexpr float kNormalGravity = 540.0f;
  static constexpr float kUpsideGravity = -140.0f;
  static constexpr float kFreefallG = 0.40f;
  static constexpr float kMassBig = 3.0f;
  static constexpr float kMassChu = 1.2f;
  static constexpr float kMassChibi = 0.7f;
  static constexpr float kRefMass = 1.2f;

  PhysicsWorld() { resetBodies(); }

  void init(const PackedCharDesc *chars) {
    chars_ = chars;
    resetBodies();
    for (int i = 0; i < CHAR_COUNT; ++i) {
      const CharId id = static_cast<CharId>(i);
      PhysicsBody &b = bodies_[i];
      b.halfW = halfWidthOf(id);
      b.bodyH = bodyHeightOf(id);
      b.x = spawnX(id);
      b.y = GroundY;
      clampToPlayfield(b);
    }
    timeSec_ = 0.0f;
    bellyCooldown_ = 0.0f;
    bumpCooldown_ = 0.0f;
  }

  void setCollisionCallback(PhysicsCollisionFn fn, void *user) {
    collisionFn_ = fn;
    collisionUser_ = user;
  }

  void step(float dtSec, const MotionState &motion, PhysicsEvents &eventsOut) {
    clearEvents(eventsOut);
    float dt = sanitizeFinite(dtSec, 0.0f);
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;

    MotionState safe = motion;
    safe.tilt_x_norm = sanitizeFinite(motion.tilt_x_norm);
    safe.tilt_y_norm = sanitizeFinite(motion.tilt_y_norm);
    safe.lin_ax = sanitizeFinite(motion.lin_ax);
    safe.lin_ay = sanitizeFinite(motion.lin_ay);
    safe.lin_az = sanitizeFinite(motion.lin_az);
    safe.total_accel_g = sanitizeFinite(motion.total_accel_g, 1.0f);
    safe.shake_energy = sanitizeFinite(motion.shake_energy);

    if (dt <= 0.0f) {
      sanitizeAllBodies();
      return;
    }

    timeSec_ = sanitizeFinite(timeSec_ + dt);
    if (bellyCooldown_ > 0.0f) bellyCooldown_ = sanitizeFinite(bellyCooldown_ - dt);
    if (bumpCooldown_ > 0.0f) bumpCooldown_ = sanitizeFinite(bumpCooldown_ - dt);

    const bool freefall = safe.total_accel_g < kFreefallG;
    const bool upside = safe.upside_down;

    for (int i = 0; i < CHAR_COUNT; ++i) {
      integrateBody(bodies_[i], static_cast<CharId>(i), dt, safe, freefall, upside);
    }

    for (int i = 0; i < CHAR_COUNT; ++i) {
      resolveWorldCollisions(bodies_[i], static_cast<CharId>(i), eventsOut);
      integrateSquash(bodies_[i], dt);
      sanitizeBody(bodies_[i], static_cast<CharId>(i));
    }

    resolveCharacterCollisions(eventsOut);
    sanitizeAllBodies();
  }

  void applyImpulse(CharId id, float dvx, float dvy) {
    if (!validId(id)) return;
    PhysicsBody &b = bodies_[id];
    const float safeDvx = sanitizeFinite(dvx);
    const float safeDvy = sanitizeFinite(dvy);
    b.vx += safeDvx;
    b.vy += safeDvy;
    if (safeDvy < -8.0f || safeDvy > 8.0f) b.grounded = false;
    punchSquash(b, 0.08f, -0.10f);
    sanitizeBody(b, id);
  }

  void applyQuakeLaunch(float intensity, Rng &rng) {
    float mag = sanitizeFinite(intensity);
    if (mag < 0.15f) mag = 0.15f;
    if (mag > 1.0f) mag = 1.0f;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      PhysicsBody &b = bodies_[i];
      const float invMass = kRefMass / b.mass;
      b.vx += rng.rangeFloat(-210.0f, 210.0f) * mag * invMass;
      b.vy += rng.rangeFloat(-340.0f, -190.0f) * mag * (0.65f + 0.35f * invMass);
      b.grounded = false;
      punchSquash(b, -0.16f, 0.22f);
      sanitizeBody(b, static_cast<CharId>(i));
    }
  }

  void setWalkDrive(CharId id, float targetVx) {
    if (!validId(id)) return;
    const float safeVx = sanitizeFinite(targetVx);
    bodies_[id].walkTargetVx = safeVx;
    bodies_[id].walkDrive = (safeVx > 1.0f || safeVx < -1.0f);
  }

  const PhysicsBody &body(CharId id) const {
    if (!validId(id)) return bodies_[CHAR_BIG];
    return bodies_[id];
  }

  PhysicsBody &body(CharId id) {
    if (!validId(id)) return bodies_[CHAR_BIG];
    return bodies_[id];
  }

  float timeSec() const { return timeSec_; }

private:
  static bool validId(CharId id) { return static_cast<uint8_t>(id) < CHAR_COUNT; }

  static float clampf(float v, float lo, float hi) {
    v = sanitizeFinite(v, lo);
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
  }

  void sanitizeBody(PhysicsBody &b, CharId id) const {
    b.x = sanitizeFinite(b.x, spawnX(id));
    b.y = sanitizeFinite(b.y, GroundY);
    b.vx = sanitizeFinite(b.vx);
    b.vy = sanitizeFinite(b.vy);
    b.squashX = sanitizeFinite(b.squashX, 1.0f);
    b.squashY = sanitizeFinite(b.squashY, 1.0f);
    b.squashVelX = sanitizeFinite(b.squashVelX);
    b.squashVelY = sanitizeFinite(b.squashVelY);
    b.walkTargetVx = sanitizeFinite(b.walkTargetVx);
    b.halfW = sanitizeFinite(b.halfW, halfWidthOf(id));
    b.bodyH = sanitizeFinite(b.bodyH, bodyHeightOf(id));
    b.mass = sanitizeFinite(b.mass, massOf(id));
    if (b.mass <= 0.0f) b.mass = massOf(id);
    b.restitution = sanitizeFinite(b.restitution, restitutionOf(id));
    clampToPlayfield(b);
    b.squashX = clampf(b.squashX, 0.58f, 1.48f);
    b.squashY = clampf(b.squashY, 0.54f, 1.52f);
  }

  void sanitizeAllBodies() {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      sanitizeBody(bodies_[i], static_cast<CharId>(i));
    }
  }

  static float massOf(CharId id) {
    switch (id) {
      case CHAR_BIG: return kMassBig;
      case CHAR_CHU: return kMassChu;
      case CHAR_CHIBI: return kMassChibi;
      default: return kRefMass;
    }
  }

  static float restitutionOf(CharId id) {
    switch (id) {
      case CHAR_BIG: return 0.46f;
      case CHAR_CHU: return 0.62f;
      case CHAR_CHIBI: return 0.74f;
      default: return 0.58f;
    }
  }

  float halfWidthOf(CharId id) const {
    if (chars_ != nullptr) {
      const uint8_t hw = chars_[id].body_half_w;
      if (hw > 0) return static_cast<float>(hw);
    }
    switch (id) {
      case CHAR_BIG: return 28.0f;
      case CHAR_CHU: return 20.0f;
      case CHAR_CHIBI: return 16.0f;
      default: return 18.0f;
    }
  }

  float bodyHeightOf(CharId id) const {
    if (chars_ != nullptr) {
      const uint8_t h = chars_[id].body_h;
      if (h > 0) return static_cast<float>(h);
    }
    switch (id) {
      case CHAR_BIG: return 96.0f;
      case CHAR_CHU: return 74.0f;
      case CHAR_CHIBI: return 58.0f;
      default: return 70.0f;
    }
  }

  static float spawnX(CharId id) {
    switch (id) {
      case CHAR_BIG: return 168.0f;
      case CHAR_CHU: return 86.0f;
      case CHAR_CHIBI: return 242.0f;
      default: return 160.0f;
    }
  }

  void resetBodies() {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      PhysicsBody &b = bodies_[i];
      const CharId id = static_cast<CharId>(i);
      b.x = spawnX(id);
      b.y = GroundY;
      b.vx = 0.0f;
      b.vy = 0.0f;
      b.mass = massOf(id);
      b.restitution = restitutionOf(id);
      b.grounded = true;
      b.squashX = 1.0f;
      b.squashY = 1.0f;
      b.squashVelX = 0.0f;
      b.squashVelY = 0.0f;
      b.halfW = halfWidthOf(id);
      b.bodyH = bodyHeightOf(id);
      b.walkTargetVx = 0.0f;
      b.walkDrive = false;
    }
  }

  static void clearEvents(PhysicsEvents &e) {
    e.bellyBounceEvent = false;
    e.bellyBounceSmall = CHAR_CHIBI;
    e.buddyBumpEvent = false;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      e.wallHit[i] = false;
      e.floorHit[i] = false;
      e.ceilingHit[i] = false;
      e.landed[i] = false;
      e.wallHitX[i] = 0.0f;
      e.wallHitY[i] = 0.0f;
    }
  }

  void clampToPlayfield(PhysicsBody &b) const {
    const float minX = b.halfW;
    const float maxX = static_cast<float>(ScreenW) - b.halfW;
    const float minY = CeilY + b.bodyH;
    b.x = clampf(b.x, minX, maxX);
    b.y = clampf(b.y, minY, GroundY);
  }

  void integrateBody(PhysicsBody &b, CharId id, float dt, const MotionState &motion,
                     bool freefall, bool upside) {
    const float massScale = kRefMass / b.mass;

    float ax = motion.tilt_x_norm * kTiltAccel * massScale;
    float ay = 0.0f;

    if (upside) {
      ay += kUpsideGravity * (0.72f + 0.28f * massScale);
      ax += 18.0f * std::sin(timeSec_ * 2.4f + b.x * 0.03f) * massScale;
    } else if (freefall) {
      ay += 14.0f * massScale;
      ax += 22.0f * std::sin(timeSec_ * 1.7f + static_cast<float>(id) * 1.3f) * massScale;
      ay += 10.0f * std::cos(timeSec_ * 2.1f + b.y * 0.04f) * massScale;
    } else {
      ay += kNormalGravity;
    }

    // Direct linear-acceleration coupling so flicks/shakes jolt in real time.
    ax += motion.lin_ax * 620.0f * massScale;
    ay += motion.lin_ay * 620.0f * massScale;
    ay += motion.lin_az * 480.0f * massScale;

    // Vertical shake bumps characters up into tactile mini-hops.
    const float vertJolt =
        std::fabs(motion.lin_ay) + 0.88f * std::fabs(motion.lin_az);
    if (!upside && !freefall && vertJolt > 0.10f) {
      const float hop =
          clampf(42.0f + vertJolt * 118.0f, 34.0f, 98.0f) * (0.68f + 0.32f * massScale);
      if (b.grounded || b.vy > -28.0f) {
        b.vy -= hop;
        b.grounded = false;
        punchSquash(b, -0.07f, 0.11f);
      } else {
        ay -= hop * 2.4f;
      }
    }

    if (b.walkDrive && b.grounded && !upside && !freefall) {
      const float err = b.walkTargetVx - b.vx;
      ax += err * 9.5f;
    }

    b.vx += ax * dt;
    b.vy += ay * dt;

    if (b.grounded && !upside && !freefall) {
      const float friction = b.walkDrive ? 1.6f : 4.8f;
      b.vx -= b.vx * friction * dt;
      if (!b.walkDrive && b.vx < 6.0f && b.vx > -6.0f &&
          motion.tilt_x_norm < 0.08f && motion.tilt_x_norm > -0.08f) {
        b.vx = 0.0f;
      }
    } else {
      b.vx *= (1.0f - 0.35f * dt);
      b.vy *= (1.0f - 0.18f * dt);
    }

    b.x += b.vx * dt;
    b.y += b.vy * dt;

    if (b.y < GroundY - 0.6f) b.grounded = false;
  }

  void resolveWorldCollisions(PhysicsBody &b, CharId id, PhysicsEvents &events) {
    const float minX = b.halfW;
    const float maxX = static_cast<float>(ScreenW) - b.halfW;
    const float minY = CeilY + b.bodyH;

    if (b.x < minX) {
      b.x = minX;
      if (b.vx < 0.0f) {
        applyWallBounce(b, -b.vx);
        events.wallHit[id] = true;
        events.wallHitX[id] = b.x;
        events.wallHitY[id] = b.y;
        fireCollision(id, b.x, b.y);
      }
    } else if (b.x > maxX) {
      b.x = maxX;
      if (b.vx > 0.0f) {
        applyWallBounce(b, b.vx);
        events.wallHit[id] = true;
        events.wallHitX[id] = b.x;
        events.wallHitY[id] = b.y;
        fireCollision(id, b.x, b.y);
      }
    }

    if (b.y > GroundY) {
      const float impact = b.vy;
      b.y = GroundY;
      events.floorHit[id] = true;
      if (impact > 28.0f) {
        b.vy = -impact * b.restitution;
        b.grounded = false;
        const float squashAmt = clampf(impact / 420.0f, 0.10f, 0.34f);
        punchSquash(b, squashAmt, -squashAmt * 1.15f);
        fireCollision(id, b.x, b.y);
      } else {
        b.vy = 0.0f;
        if (!b.grounded) {
          events.landed[id] = true;
          punchSquash(b, 0.12f, -0.16f);
        }
        b.grounded = true;
      }
    } else if (b.y >= GroundY - 0.4f && b.vy >= 0.0f) {
      b.y = GroundY;
      b.vy = 0.0f;
      b.grounded = true;
    }

    if (b.y < minY) {
      b.y = minY;
      if (b.vy < 0.0f) {
        b.vy = -b.vy * b.restitution * 0.85f;
        punchSquash(b, 0.12f, -0.14f);
        events.ceilingHit[id] = true;
        fireCollision(id, b.x, b.y);
      }
      b.grounded = false;
    }
  }

  static bool verticalOverlap(const PhysicsBody &a, const PhysicsBody &b) {
    const float aTop = a.y - a.bodyH;
    const float bTop = b.y - b.bodyH;
    return (a.y > bTop + 4.0f) && (b.y > aTop + 4.0f);
  }

  void resolveCharacterCollisions(PhysicsEvents &events) {
    PhysicsBody &big = bodies_[CHAR_BIG];
    tryBellyBounce(CHAR_CHU, big, events);
    tryBellyBounce(CHAR_CHIBI, big, events);
    tryBuddyBump(events);
  }

  void tryBellyBounce(CharId smallId, PhysicsBody &big, PhysicsEvents &events) {
    PhysicsBody &sm = bodies_[smallId];
    const float reach = sm.halfW + big.halfW * 0.78f;
    const float dx = sm.x - big.x;
    if (std::fabs(dx) >= reach) return;
    if (!verticalOverlap(sm, big)) return;

    const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
    const float overlap = reach - std::fabs(dx);
    sm.x += dir * (overlap * 0.62f + 1.5f);
    big.x -= dir * (overlap * 0.18f);

    const float launch = 168.0f + 42.0f * (kRefMass / sm.mass);
    sm.vx = dir * launch + big.vx * 0.25f;
    sm.vy = -210.0f - 30.0f * (kRefMass / sm.mass);
    sm.grounded = false;
    punchSquash(sm, -0.20f, 0.26f);

    big.vx -= dir * 28.0f / (big.mass / kRefMass);
    punchSquash(big, 0.22f, -0.18f);  // joyful belly wobble

    clampToPlayfield(sm);
    clampToPlayfield(big);

    if (bellyCooldown_ <= 0.0f) {
      events.bellyBounceEvent = true;
      events.bellyBounceSmall = smallId;
      bellyCooldown_ = 0.38f;
    }
  }

  void tryBuddyBump(PhysicsEvents &events) {
    PhysicsBody &chu = bodies_[CHAR_CHU];
    PhysicsBody &chibi = bodies_[CHAR_CHIBI];
    const float reach = chu.halfW + chibi.halfW;
    const float dx = chibi.x - chu.x;
    if (std::fabs(dx) >= reach) return;
    if (!verticalOverlap(chu, chibi)) return;

    const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
    const float overlap = reach - std::fabs(dx);
    chu.x -= dir * overlap * 0.45f;
    chibi.x += dir * overlap * 0.55f;

    const float rel = chibi.vx - chu.vx;
    chu.vx -= dir * 46.0f + rel * 0.15f;
    chibi.vx += dir * 62.0f - rel * 0.15f;
    chu.vy -= 36.0f;
    chibi.vy -= 58.0f;
    chu.grounded = false;
    chibi.grounded = false;
    punchSquash(chu, -0.10f, 0.12f);
    punchSquash(chibi, -0.14f, 0.16f);
    clampToPlayfield(chu);
    clampToPlayfield(chibi);

    if (bumpCooldown_ <= 0.0f) {
      events.buddyBumpEvent = true;
      bumpCooldown_ = 0.42f;
    }
  }

  static void applyWallBounce(PhysicsBody &b, float impactSpeed) {
    b.vx = -b.vx * b.restitution;
    const float squashAmt = clampf(0.16f + impactSpeed / 520.0f, 0.18f, 0.34f);
    punchSquash(b, -squashAmt, squashAmt * 0.82f);
    if (impactSpeed > 48.0f) {
      const float hop = clampf(impactSpeed * 0.24f, 26.0f, 92.0f);
      b.vy -= hop;
      b.grounded = false;
      punchSquash(b, -0.06f, 0.10f);
    }
  }

  static void punchSquash(PhysicsBody &b, float dx, float dy) {
    b.squashX = clampf(b.squashX + dx, 0.62f, 1.42f);
    b.squashY = clampf(b.squashY + dy, 0.58f, 1.46f);
    b.squashVelX += dx * 8.0f;
    b.squashVelY += dy * 8.0f;
  }

  static void integrateSquash(PhysicsBody &b, float dt) {
    constexpr float kSpring = 86.0f;
    constexpr float kDamp = 11.5f;
    const float ax = -kSpring * (b.squashX - 1.0f) - kDamp * b.squashVelX;
    const float ay = -kSpring * (b.squashY - 1.0f) - kDamp * b.squashVelY;
    b.squashVelX += ax * dt;
    b.squashVelY += ay * dt;
    b.squashX += b.squashVelX * dt;
    b.squashY += b.squashVelY * dt;
    b.squashX = clampf(b.squashX, 0.58f, 1.48f);
    b.squashY = clampf(b.squashY, 0.54f, 1.52f);
  }

  void fireCollision(CharId id, float x, float y) {
    if (collisionFn_ != nullptr) collisionFn_(id, x, y, collisionUser_);
  }

  PhysicsBody bodies_[CHAR_COUNT]{};
  const PackedCharDesc *chars_ = nullptr;
  PhysicsCollisionFn collisionFn_ = nullptr;
  void *collisionUser_ = nullptr;
  float timeSec_ = 0.0f;
  float bellyCooldown_ = 0.0f;
  float bumpCooldown_ = 0.0f;
};

}  // namespace totoro
