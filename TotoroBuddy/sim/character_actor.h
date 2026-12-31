/*
  EvaPulse TotoroBuddy — per-character animation actor.
  Pure C++17: consumes PackedAnimDesc tables via init() so host tests can mock
  LinkClick strips without including sprites_meta.h.
*/
#pragma once

#include "../app_types.h"
#include "physics_world.h"

#include <cmath>
#include <cstdint>

namespace totoro {

class CharacterActor {
public:
  CharacterActor() = default;

  void init(CharId id, const PackedAnimDesc *slots) {
    id_ = (static_cast<uint8_t>(id) < CHAR_COUNT) ? id : CHAR_BIG;
    anims_ = slots;
    facingLeft_ = false;
    animFinished_ = false;
    forcedHold_ = false;
    setState(ANIM_IDLE, true);
  }

  void setState(AnimSlot slot, bool forceRestart = false) {
    AnimSlot next = slot;
    if (static_cast<uint8_t>(next) >= ANIM_SLOT_COUNT) next = ANIM_IDLE;
    if (!forceRestart && next == state_ && !animFinished_) return;
    state_ = next;
    frame_ = 0;
    frameAccum_ = 0.0f;
    stateElapsed_ = 0.0f;
    animFinished_ = false;
    forcedHold_ = false;
  }

  void holdLastFrame() { forcedHold_ = true; }

  AnimSlot currentState() const { return state_; }
  uint8_t frameIndex() const { return frame_; }
  float stateElapsedSec() const { return stateElapsed_; }
  bool facingLeft() const { return facingLeft_; }
  void setFacingLeft(bool left) { facingLeft_ = left; }
  bool animFinished() const { return animFinished_; }
  CharId id() const { return id_; }

  // 1 = dithered translucent during Chibi invisible_pop mid-frames 2..5.
  uint8_t alphaMode() const {
    if (id_ == CHAR_CHIBI && state_ == ANIM_SPIN_DIZZY) {
      if (frame_ >= 2 && frame_ <= 5) return 1;
    }
    return 0;
  }

  void update(float dtSec) {
    float dt = dtSec;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    stateElapsed_ += dt;

    const PackedAnimDesc desc = currentDesc();
    float fps = static_cast<float>(desc.fps_x2) * 0.5f;
    if (fps < 0.5f) fps = 8.0f;
    const uint8_t frames = desc.frame_count == 0 ? 1 : desc.frame_count;

    if (forcedHold_) {
      frame_ = static_cast<uint8_t>(frames - 1);
      return;
    }

    frameAccum_ += dt * fps;
    while (frameAccum_ >= 1.0f) {
      frameAccum_ -= 1.0f;
      if (frame_ + 1 < frames) {
        ++frame_;
        continue;
      }
      if (desc.loop) {
        frame_ = 0;
        continue;
      }

      animFinished_ = true;
      const uint8_t chain = desc.chain_next;
      if (chain < ANIM_SLOT_COUNT && chain != static_cast<uint8_t>(state_)) {
        setState(static_cast<AnimSlot>(chain), true);
      } else {
        frame_ = static_cast<uint8_t>(frames - 1);
        forcedHold_ = true;
      }
      break;
    }
  }

  void fillRenderState(const PhysicsBody &body, float rhythmTimeSec,
                       ActorRenderState &out) const {
    out.id = id_;
    out.anim = state_;
    out.frame_index = frame_;
    out.x = body.x;
    out.y = body.y;
    out.vx = body.vx;
    out.vy = body.vy;

    float rhythm = 0.0f;
    if (state_ == ANIM_WALK) {
      rhythm = std::sin(rhythmTimeSec * 11.0f + static_cast<float>(id_) * 0.7f) * 1.8f;
    } else if (state_ == ANIM_IDLE || state_ == ANIM_SIT) {
      rhythm = std::sin(rhythmTimeSec * 2.6f + static_cast<float>(id_) * 1.1f) * 0.75f;
    } else if (state_ == ANIM_SLEEP) {
      rhythm = std::sin(rhythmTimeSec * 1.4f) * 0.45f;
    }

    const float stretch = rhythm * 0.012f;
    out.squash_x = body.squashX * (1.0f + stretch);
    out.squash_y = body.squashY * (1.0f - stretch);
    out.visual_off_y = rhythm;
    out.facing_left = facingLeft_;
    out.grounded = body.grounded;
    out.alpha_mode = alphaMode();
    out.z_order = zOrderOf(id_);
  }

private:
  static uint8_t zOrderOf(CharId id) {
    // Smaller drawn first (back-to-front).
    switch (id) {
      case CHAR_CHIBI: return 0;
      case CHAR_CHU: return 1;
      case CHAR_BIG: return 2;
      default: return 1;
    }
  }

  PackedAnimDesc currentDesc() const {
    PackedAnimDesc fallback{};
    fallback.start_frame = 0;
    fallback.frame_count = 1;
    fallback.fps_x2 = 16;
    fallback.loop = 1;
    fallback.directional = 1;
    fallback.chain_next = ANIM_IDLE;
    fallback.reserved = 0;
    if (anims_ == nullptr) return fallback;
    PackedAnimDesc d = anims_[state_];
    if (d.frame_count == 0) d.frame_count = 1;
    return d;
  }

  CharId id_ = CHAR_BIG;
  const PackedAnimDesc *anims_ = nullptr;
  AnimSlot state_ = ANIM_IDLE;
  uint8_t frame_ = 0;
  float frameAccum_ = 0.0f;
  float stateElapsed_ = 0.0f;
  bool facingLeft_ = false;
  bool animFinished_ = false;
  bool forcedHold_ = false;
};

}  // namespace totoro
