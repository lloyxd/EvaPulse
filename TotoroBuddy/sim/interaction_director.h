/*
  EvaPulse TotoroBuddy — trio interaction director.
  Maps MPU-6050 gestures, physics collisions, and autonomous LinkClick
  choreography onto animation, SFX, particles, weather, and HUD banners.
  Pure C++17; animation/physics tables are injected through init().
*/
#pragma once

#include "../app_types.h"
#include "../audio/music_box.h"
#include "../gfx/emotion_bubbles.h"
#include "../prng.h"
#include "character_actor.h"
#include "choreography_patterns.h"
#include "friendship_system.h"
#include "physics_materials.h"
#include "physics_world.h"

#include <cmath>
#include <cstdint>

namespace totoro {

#ifndef TOTORO_SANITIZE_FINITE_DEFINED
#define TOTORO_SANITIZE_FINITE_DEFINED
inline float sanitizeFinite(float v, float fallback = 0.0f) {
  return std::isfinite(v) ? v : fallback;
}
#endif

struct DirectorOutputs {
  SfxId sfxQueue[4];
  uint8_t sfxCount;
  float sfxPitch[4];
  bool leafBurst;
  bool rainActive;
  bool acornBurst;
  bool sparkleBurst;
  bool zzzActive;
  bool noteBurst;
  int8_t puffChar;  // -1 = none, else CharId
  float screenShakeMag;
  WeatherMood weather;
  TrioScene activeScene;
  const char *bannerText;
  EmotionKind emoteCue[CHAR_COUNT];
  MelodyId melodyCue;
  bool flashFx;
  float windFx;
};

class InteractionDirector {
public:
  InteractionDirector() = default;

  void init(const PackedCharDesc *chars,
            const PackedAnimDesc (*anims)[ANIM_SLOT_COUNT],
            uint64_t seed = 0x544F544F524F3031ULL) {
    chars_ = chars;
    anims_ = anims;
    rng_.seed(seed);
    world_.init(chars);
    for (int i = 0; i < CHAR_COUNT; ++i) {
      const PackedAnimDesc *slots = (anims != nullptr) ? anims[i] : nullptr;
      actors_[i].init(static_cast<CharId>(i), slots);
      render_[i] = ActorRenderState{};
      forceLock_[i] = false;
    }
    scene_ = SCENE_FREE_ROAM;
    weather_ = WEATHER_SUNNY;
    sceneTime_ = 0.0f;
    idleTime_ = 0.0f;
    autoSceneTimer_ = 0.0f;
    bannerHold_ = 0.0f;
    bannerText_ = "";
    lastGestureSeq_ = 0;
    autoIndex_ = 0;
    spinThenDance_ = false;
    shakeCombo_ = 0;
    shakeComboWindow_ = 0.0f;
    tapWaveTime_ = -1.0f;
    tapChuPending_ = false;
    tapChibiPending_ = false;
    sfxPitchHint_ = 1.0f;
    pendingSfxCount_ = 0;
    pendingLeaf_ = false;
    pendingAcorn_ = false;
    pendingSparkle_ = false;
    pendingNote_ = false;
    pendingPuff_ = -1;
    pendingShake_ = 0.0f;
    pendingMelody_ = MELODY_NONE;
    pendingFlash_ = false;
    pendingWind_ = 0.0f;
    sceneCued_ = false;
    huddleCued_ = false;
    napCued_ = false;
    friendship_.reset();
    pendingCurious_ = -1;
    for (int i = 0; i < 4; ++i) pendingSfxPitch_[i] = 1.0f;
    for (int i = 0; i < CHAR_COUNT; ++i) pendingEmote_[i] = EMOTE_NONE;
    enterScene(SCENE_FREE_ROAM, false);
    rebuildRender(0.0f);
  }

  void tick(float dtSec, const MotionState &motion, DirectorOutputs &out) {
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
    safe.gesture_intensity = sanitizeFinite(motion.gesture_intensity, 0.75f);

    friendship_.update(dt);
    clearOutputs(out);
    sceneTime_ = sanitizeFinite(sceneTime_ + dt);
    idleTime_ = sanitizeFinite(idleTime_ + dt);
    if (scene_ == SCENE_FREE_ROAM || scene_ == SCENE_BELLY_BOUNCE) {
      autoSceneTimer_ = sanitizeFinite(autoSceneTimer_ + dt);
    } else if (scene_ != SCENE_COZY_NAP && scene_ != SCENE_EARTHQUAKE &&
               scene_ != SCENE_UPSIDE_DOWN_FLOAT && scene_ != SCENE_FREEFALL_ZERO_G) {
      // Keep the autonomous clock alive through short incidental scenes so a
      // bounce loop cannot starve the 120 s choreography cycle.
      autoSceneTimer_ = sanitizeFinite(autoSceneTimer_ + dt * 0.35f);
    }
    if (shakeComboWindow_ > 0.0f) {
      shakeComboWindow_ = sanitizeFinite(shakeComboWindow_ - dt);
      if (shakeComboWindow_ <= 0.0f) {
        shakeComboWindow_ = 0.0f;
        shakeCombo_ = 0;
      }
    }
    if (bannerHold_ > 0.0f) bannerHold_ = sanitizeFinite(bannerHold_ - dt);
    drainPending(out);
    sfxPitchHint_ = 1.0f;

    const bool newGesture =
        safe.gesture != GESTURE_NONE && safe.gesture_seq != lastGestureSeq_;
    if (newGesture) {
      lastGestureSeq_ = safe.gesture_seq;
      idleTime_ = 0.0f;
      autoSceneTimer_ = 0.0f;
      handleGesture(safe.gesture, safe.gesture_intensity, out);
    } else if (safe.gesture == GESTURE_NONE) {
      lastGestureSeq_ = safe.gesture_seq;
    }

    applyContinuousMotion(safe);
    updateTapWave(dt, out);
    updateSceneBrain(dt, safe, out);

    PhysicsEvents events{};
    world_.step(dt, safe, events);
    handlePhysicsEvents(events, out);

    for (int i = 0; i < CHAR_COUNT; ++i) {
      actors_[i].update(dt);
    }
    recoverFinishedAnims();
    rebuildRender(world_.timeSec());
    fillPersistentOutputs(safe, out);
  }

  void triggerScene(TrioScene s) {
    if (static_cast<uint8_t>(s) >= SCENE_COUNT) return;
    enterScene(s, true);
  }

  void triggerGesture(MotionGesture g, float intensity) {
    DirectorOutputs scratch{};
    clearOutputs(scratch);
    handleGesture(g, sanitizeFinite(intensity, 0.75f), scratch);
    stashPending(scratch);
  }

  void forceCharAnim(CharId id, AnimSlot anim) {
    if (static_cast<uint8_t>(id) >= CHAR_COUNT) return;
    actors_[id].setState(anim, true);
    forceLock_[id] = true;
  }

  PhysicsWorld &world() { return world_; }
  const PhysicsWorld &world() const { return world_; }
  CharacterActor &actor(CharId id) {
    if (static_cast<uint8_t>(id) >= CHAR_COUNT) return actors_[CHAR_BIG];
    return actors_[id];
  }
  const CharacterActor &actor(CharId id) const {
    if (static_cast<uint8_t>(id) >= CHAR_COUNT) return actors_[CHAR_BIG];
    return actors_[id];
  }
  const ActorRenderState &renderState(CharId id) const {
    if (static_cast<uint8_t>(id) >= CHAR_COUNT) return render_[CHAR_BIG];
    return render_[id];
  }
  TrioScene activeScene() const { return scene_; }
  WeatherMood weather() const { return weather_; }
  const FriendshipSystem &friendship() const { return friendship_; }
  SurfaceMaterial surfaceMaterial() const { return materialForWeather(weather_); }

private:
  static constexpr float kCenterX = 160.0f;

  static void clearOutputs(DirectorOutputs &out) {
    for (int i = 0; i < 4; ++i) {
      out.sfxQueue[i] = SFX_NONE;
      out.sfxPitch[i] = 1.0f;
    }
    out.sfxCount = 0;
    out.leafBurst = false;
    out.rainActive = false;
    out.acornBurst = false;
    out.sparkleBurst = false;
    out.zzzActive = false;
    out.noteBurst = false;
    out.puffChar = -1;
    out.screenShakeMag = 0.0f;
    out.weather = WEATHER_SUNNY;
    out.activeScene = SCENE_FREE_ROAM;
    out.bannerText = "";
    for (int i = 0; i < CHAR_COUNT; ++i) out.emoteCue[i] = EMOTE_NONE;
    out.melodyCue = MELODY_NONE;
    out.flashFx = false;
    out.windFx = 0.0f;
  }

  static float clampf(float v, float lo, float hi) {
    v = sanitizeFinite(v, lo);
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
  }

  float pitchFromIntensity(float mag, float waveBias) const {
    const float comboLift = 0.08f * static_cast<float>(shakeCombo_);
    return clampf(0.92f + 0.16f * sanitizeFinite(mag, 0.75f) + comboLift +
                      sanitizeFinite(waveBias),
                  0.82f, 1.48f);
  }

  void pushSfx(DirectorOutputs &out, SfxId id, float pitch = -1.0f) {
    if (id == SFX_NONE) return;
    if (out.sfxCount >= 4) return;
    for (uint8_t i = 0; i < out.sfxCount; ++i) {
      if (out.sfxQueue[i] == id) return;
    }
    const float p = (pitch > 0.0f) ? sanitizeFinite(pitch, sfxPitchHint_) : sfxPitchHint_;
    out.sfxQueue[out.sfxCount] = id;
    out.sfxPitch[out.sfxCount] = clampf(p, 0.82f, 1.48f);
    ++out.sfxCount;
  }

  void setBanner(const char *text, float holdSec) {
    bannerText_ = (text != nullptr) ? text : "";
    bannerHold_ = holdSec;
  }

  static void cueEmote(DirectorOutputs &out, CharId id, EmotionKind kind) {
    if (static_cast<uint8_t>(id) >= CHAR_COUNT) return;
    if (kind == EMOTE_NONE || kind >= EMOTE_COUNT) return;
    out.emoteCue[id] = kind;
  }

  static void cueEmoteAll(DirectorOutputs &out, EmotionKind kind) {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      cueEmote(out, static_cast<CharId>(i), kind);
    }
  }

  static void cueMelody(DirectorOutputs &out, MelodyId id) {
    if (id == MELODY_NONE || id >= MELODY_COUNT) return;
    out.melodyCue = id;
  }

  static void cueWind(DirectorOutputs &out, float amount) {
    amount = sanitizeFinite(amount);
    if (amount < 0.0f) amount = 0.0f;
    if (amount > 1.0f) amount = 1.0f;
    if (amount > out.windFx) out.windFx = amount;
  }

  void setAnim(CharId id, AnimSlot slot, bool forceRestart = false) {
    if (forceLock_[id]) return;
    actors_[id].setState(slot, forceRestart);
  }

  void faceToward(CharId id, float targetX) {
    const float x = world_.body(id).x;
    actors_[id].setFacingLeft(targetX < x);
  }

  void faceDownhill(float tiltX) {
    const bool left = tiltX < 0.0f;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      actors_[i].setFacingLeft(left);
    }
  }

  void enterScene(TrioScene s, bool announce) {
    scene_ = s;
    sceneTime_ = 0.0f;
    spinThenDance_ = (s == SCENE_SPIN_VORTEX);
    sceneCued_ = false;
    huddleCued_ = false;
    napCued_ = false;
    for (int i = 0; i < CHAR_COUNT; ++i) forceLock_[i] = false;

    switch (s) {
      case SCENE_EARTHQUAKE:
        weather_ = WEATHER_BREEZY;
        setAnim(CHAR_BIG, ANIM_WIND_FLOAT, true);
        setAnim(CHAR_CHU, ANIM_SPIN_DIZZY, true);
        setAnim(CHAR_CHIBI, ANIM_WIND_FLOAT, true);
        if (announce) setBanner("QUAKE!", 1.6f);
        break;
      case SCENE_BELLY_BOUNCE:
        setAnim(CHAR_BIG, ANIM_SPECIAL_A, true);
        if (announce) setBanner("BELLY BOUNCE", 1.4f);
        break;
      case SCENE_UMBRELLA_RAIN:
        weather_ = WEATHER_RAINY;
        setAnim(CHAR_BIG, ANIM_PLAY_A, true);
        setAnim(CHAR_CHU, ANIM_CURIOUS_INSPECT, true);
        setAnim(CHAR_CHIBI, ANIM_PEEKABOO, true);
        if (announce) setBanner("UMBRELLA", 1.8f);
        break;
      case SCENE_SEED_DANCE:
        weather_ = WEATHER_SUNNY;
        setAnim(CHAR_BIG, ANIM_SEED_DANCE, true);
        setAnim(CHAR_CHU, ANIM_SPECIAL_A, true);
        setAnim(CHAR_CHIBI, ANIM_SEED_DANCE, true);
        if (announce) setBanner("SEED DANCE", 1.8f);
        break;
      case SCENE_PEEKABOO_CHAIN:
        setAnim(CHAR_CHIBI, ANIM_SPIN_DIZZY, true);
        setAnim(CHAR_BIG, ANIM_PEEKABOO, true);
        setAnim(CHAR_CHU, ANIM_PEEKABOO, true);
        if (announce) setBanner("PEEK-A-BOO!", 1.6f);
        break;
      case SCENE_BALL_PASS:
        weather_ = WEATHER_SUNNY;
        setAnim(CHAR_CHU, ANIM_PLAY_D, true);
        setAnim(CHAR_CHIBI, ANIM_PLAY_C, true);
        setAnim(CHAR_BIG, ANIM_CURIOUS_INSPECT, true);
        if (announce) setBanner("BALL PASS", 1.5f);
        break;
      case SCENE_UPSIDE_DOWN_FLOAT:
        weather_ = WEATHER_BREEZY;
        setAnim(CHAR_BIG, ANIM_PLAY_C, true);
        setAnim(CHAR_CHU, ANIM_WIND_FLOAT, true);
        setAnim(CHAR_CHIBI, ANIM_WIND_FLOAT, true);
        if (announce) setBanner("FLOAT!", 1.6f);
        break;
      case SCENE_SPIN_VORTEX:
        weather_ = WEATHER_BREEZY;
        setAnim(CHAR_BIG, ANIM_SPIN_DIZZY, true);
        setAnim(CHAR_CHU, ANIM_SPIN_DIZZY, true);
        setAnim(CHAR_CHIBI, ANIM_WIND_FLOAT, true);
        if (announce) setBanner("SPIN!", 1.2f);
        break;
      case SCENE_FREEFALL_ZERO_G:
        weather_ = WEATHER_BREEZY;
        setAnim(CHAR_BIG, ANIM_FALL, true);
        setAnim(CHAR_CHU, ANIM_WIND_FLOAT, true);
        setAnim(CHAR_CHIBI, ANIM_WIND_FLOAT, true);
        if (announce) setBanner("ZERO-G", 1.4f);
        break;
      case SCENE_COZY_NAP:
        weather_ = WEATHER_TWILIGHT;
        if (announce) setBanner("NAP", 1.6f);
        break;
      case SCENE_PARADE:
        weather_ = WEATHER_SUNNY;
        setAnim(CHAR_BIG, ANIM_WALK, true);
        setAnim(CHAR_CHU, ANIM_WALK, true);
        setAnim(CHAR_CHIBI, ANIM_WALK, true);
        if (announce) setBanner("PARADE", 1.6f);
        break;
      case SCENE_FREE_ROAM:
      default:
        weather_ = WEATHER_SUNNY;
        setAnim(CHAR_BIG, ANIM_IDLE, true);
        setAnim(CHAR_CHU, ANIM_IDLE, true);
        setAnim(CHAR_CHIBI, ANIM_IDLE, true);
        break;
    }
  }

  void handleGesture(MotionGesture g, float intensity, DirectorOutputs &out) {
    float mag = sanitizeFinite(intensity, 0.75f);
    if (mag < 0.2f) mag = 0.2f;
    if (mag > 1.0f) mag = 1.0f;

    sfxPitchHint_ = pitchFromIntensity(mag, 0.0f);
    friendship_.onGesture(g, mag);
    if (friendship_.comboStreak() >= 5) cueMelody(out, MELODY_CELEBRATION);

    switch (g) {
      case GESTURE_SHAKE_HARD:
        shakeCombo_ = 0;
        shakeComboWindow_ = 0.0f;
        enterScene(SCENE_EARTHQUAKE, true);
        world_.applyQuakeLaunch(mag, rng_);
        pushSfx(out, SFX_SHAKE_EARTHQUAKE);
        pushSfx(out, SFX_BIG_ROAR_LAUGH);
        out.leafBurst = true;
        out.acornBurst = true;
        out.screenShakeMag = 7.5f * mag;
        out.sparkleBurst = true;
        cueEmoteAll(out, EMOTE_DIZZY);
        cueWind(out, mag);
        break;

      case GESTURE_SHAKE_MILD:
        if (shakeComboWindow_ > 0.0f) {
          ++shakeCombo_;
        } else {
          shakeCombo_ = 1;
        }
        shakeComboWindow_ = 2.5f;
        sfxPitchHint_ = pitchFromIntensity(mag, 0.04f * static_cast<float>(shakeCombo_));
        if (shakeCombo_ >= 3) {
          const bool vortex = rng_.chance(0.5f);
          if (vortex) {
            enterScene(SCENE_SPIN_VORTEX, true);
            world_.applyImpulse(CHAR_BIG, rng_.rangeFloat(-90.0f, 90.0f), -70.0f * mag);
            world_.applyImpulse(CHAR_CHU, rng_.rangeFloat(-140.0f, 140.0f), -110.0f * mag);
            world_.applyImpulse(CHAR_CHIBI, rng_.rangeFloat(-170.0f, 170.0f), -130.0f * mag);
            pushSfx(out, SFX_SPIN_TWIRL, sfxPitchHint_ + 0.08f);
          } else {
            enterScene(SCENE_EARTHQUAKE, true);
            world_.applyQuakeLaunch(mag, rng_);
            pushSfx(out, SFX_SHAKE_EARTHQUAKE, sfxPitchHint_ + 0.10f);
            pushSfx(out, SFX_BIG_ROAR_LAUGH, sfxPitchHint_);
          }
          pushSfx(out, SFX_SHAKE_MILD, sfxPitchHint_ + 0.12f);
          out.leafBurst = true;
          out.acornBurst = true;
          out.sparkleBurst = true;
          out.screenShakeMag = 6.2f * mag;
          cueEmoteAll(out, vortex ? EMOTE_DIZZY : EMOTE_EXCLAMATION);
          cueMelody(out, MELODY_CELEBRATION);
          cueWind(out, mag);
          shakeCombo_ = 0;
          shakeComboWindow_ = 0.0f;
          idleTime_ = 0.0f;
          break;
        }
        setAnim(CHAR_BIG, ANIM_REACT, true);
        setAnim(CHAR_CHU, ANIM_JUMP_PRIMARY, true);
        setAnim(CHAR_CHIBI, ANIM_JUMP_LEAF_DELAY, true);
        world_.applyImpulse(CHAR_BIG, rng_.rangeFloat(-40.0f, 40.0f), -90.0f * mag);
        world_.applyImpulse(CHAR_CHU, rng_.rangeFloat(-70.0f, 70.0f), -150.0f * mag);
        world_.applyImpulse(CHAR_CHIBI, rng_.rangeFloat(-90.0f, 90.0f), -170.0f * mag);
        pushSfx(out, SFX_SHAKE_MILD);
        pushSfx(out, SFX_CHU_CHIRP, sfxPitchHint_ + 0.05f);
        out.leafBurst = true;
        if (shakeCombo_ >= 2) out.sparkleBurst = true;
        cueEmoteAll(out, EMOTE_EXCLAMATION);
        idleTime_ = 0.0f;
        break;

      case GESTURE_TAP: {
        const bool groundedWave = allGrounded();
        setAnim(CHAR_BIG, ANIM_JUMP_PRIMARY, true);
        setAnim(CHAR_CHU, ANIM_PLAY_B, true);
        setAnim(CHAR_CHIBI, ANIM_JUMP_PRIMARY, true);
        world_.applyImpulse(CHAR_BIG, 0.0f, -120.0f);
        if (groundedWave) {
          tapWaveTime_ = 0.0f;
          tapChuPending_ = true;
          tapChibiPending_ = true;
          tapWaveMag_ = mag;
        } else {
          world_.applyImpulse(CHAR_CHU, rng_.rangeFloat(-30.0f, 30.0f), -150.0f);
          world_.applyImpulse(CHAR_CHIBI, rng_.rangeFloat(-40.0f, 40.0f), -175.0f);
          tapWaveTime_ = -1.0f;
          tapChuPending_ = false;
          tapChibiPending_ = false;
        }
        pushSfx(out, SFX_TAP_BOING, pitchFromIntensity(mag, -0.04f));
        out.puffChar = CHAR_CHIBI;
        cueEmoteAll(out, EMOTE_EXCLAMATION);
        idleTime_ = 0.0f;
        break;
      }

      case GESTURE_DOUBLE_TAP:
        enterScene(SCENE_PEEKABOO_CHAIN, true);
        pushSfx(out, SFX_DOUBLE_TAP_POP);
        pushSfx(out, SFX_CHIBI_SQUEAK);
        out.sparkleBurst = true;
        out.flashFx = true;
        cueEmote(out, CHAR_BIG, EMOTE_QUESTION);
        cueEmote(out, CHAR_CHU, EMOTE_QUESTION);
        cueEmote(out, CHAR_CHIBI, EMOTE_DIZZY);
        break;

      case GESTURE_TILT_LEFT:
        faceDownhill(-1.0f);
        setAnim(CHAR_BIG, ANIM_WALK, true);
        setAnim(CHAR_CHU, ANIM_WALK, true);
        setAnim(CHAR_CHIBI, ANIM_WALK, true);
        world_.applyImpulse(CHAR_BIG, -70.0f, -20.0f);
        world_.applyImpulse(CHAR_CHU, -110.0f, -30.0f);
        world_.applyImpulse(CHAR_CHIBI, -140.0f, -36.0f);
        pushSfx(out, SFX_TILT_WHOOSH_L);
        cueWind(out, mag);
        idleTime_ = 0.0f;
        break;

      case GESTURE_TILT_RIGHT:
        faceDownhill(1.0f);
        setAnim(CHAR_BIG, ANIM_WALK, true);
        setAnim(CHAR_CHU, ANIM_WALK, true);
        setAnim(CHAR_CHIBI, ANIM_WALK, true);
        world_.applyImpulse(CHAR_BIG, 70.0f, -20.0f);
        world_.applyImpulse(CHAR_CHU, 110.0f, -30.0f);
        world_.applyImpulse(CHAR_CHIBI, 140.0f, -36.0f);
        pushSfx(out, SFX_TILT_WHOOSH_R);
        cueWind(out, mag);
        idleTime_ = 0.0f;
        break;

      case GESTURE_TILT_FORWARD:
        enterScene(SCENE_UMBRELLA_RAIN, true);
        pushSfx(out, SFX_RAIN_DROP);
        out.rainActive = true;
        cueMelody(out, MELODY_RAIN_LULLABY);
        cueEmoteAll(out, EMOTE_QUESTION);
        break;

      case GESTURE_TILT_BACK:
        enterScene(SCENE_BALL_PASS, true);
        pushSfx(out, SFX_CHU_CHIRP);
        out.sparkleBurst = true;
        cueEmote(out, CHAR_CHU, EMOTE_QUESTION);
        cueEmote(out, CHAR_CHIBI, EMOTE_QUESTION);
        break;

      case GESTURE_FLIP_UPSIDE_DOWN:
        enterScene(SCENE_UPSIDE_DOWN_FLOAT, true);
        pushSfx(out, SFX_FLIP_FLOAT);
        out.leafBurst = true;
        break;

      case GESTURE_SPIN_CW:
      case GESTURE_SPIN_CCW:
        enterScene(SCENE_SPIN_VORTEX, true);
        world_.applyImpulse(CHAR_BIG, (g == GESTURE_SPIN_CW) ? 80.0f : -80.0f, -60.0f);
        world_.applyImpulse(CHAR_CHU, (g == GESTURE_SPIN_CW) ? 130.0f : -130.0f, -90.0f);
        world_.applyImpulse(CHAR_CHIBI, (g == GESTURE_SPIN_CW) ? 160.0f : -160.0f, -110.0f);
        pushSfx(out, SFX_SPIN_TWIRL);
        out.sparkleBurst = true;
        cueEmoteAll(out, EMOTE_DIZZY);
        cueWind(out, mag);
        break;

      case GESTURE_FREEFALL:
        enterScene(SCENE_FREEFALL_ZERO_G, true);
        pushSfx(out, SFX_FREEFALL_WHEE);
        out.sparkleBurst = true;
        cueEmoteAll(out, EMOTE_EXCLAMATION);
        cueWind(out, 0.55f);
        break;

      case GESTURE_GENTLE_ROCK:
        setAnim(CHAR_BIG, ANIM_SPECIAL_B, true);
        setAnim(CHAR_CHU, ANIM_SPECIAL_A, true);
        setAnim(CHAR_CHIBI, ANIM_SIT, true);
        weather_ = WEATHER_TWILIGHT;
        pushSfx(out, SFX_COZY_PURR);
        cueEmoteAll(out, EMOTE_HEART);
        idleTime_ = 0.0f;
        break;

      case GESTURE_STILL_SLEEP:
        enterScene(SCENE_COZY_NAP, true);
        pushSfx(out, SFX_COZY_PURR);
        cueEmoteAll(out, EMOTE_SLEEP);
        break;

      default:
        break;
    }
  }

  void applyContinuousMotion(const MotionState &motion) {
    if (motion.tilt_x_norm > 0.18f || motion.tilt_x_norm < -0.18f) {
      faceDownhill(motion.tilt_x_norm);
      if (scene_ == SCENE_FREE_ROAM || scene_ == SCENE_PARADE) {
        for (int i = 0; i < CHAR_COUNT; ++i) {
          if (world_.body(static_cast<CharId>(i)).grounded) {
            setAnim(static_cast<CharId>(i), ANIM_WALK);
          }
        }
      }
    }

    if (motion.upside_down && scene_ != SCENE_UPSIDE_DOWN_FLOAT &&
        scene_ != SCENE_EARTHQUAKE) {
      enterScene(SCENE_UPSIDE_DOWN_FLOAT, true);
    }
    if (!motion.upside_down && scene_ == SCENE_UPSIDE_DOWN_FLOAT && sceneTime_ > 0.8f) {
      enterScene(SCENE_FREE_ROAM, false);
    }
    if (motion.total_accel_g < PhysicsWorld::kFreefallG &&
        scene_ != SCENE_FREEFALL_ZERO_G && scene_ != SCENE_EARTHQUAKE) {
      enterScene(SCENE_FREEFALL_ZERO_G, true);
    }
    if (motion.total_accel_g >= PhysicsWorld::kFreefallG &&
        scene_ == SCENE_FREEFALL_ZERO_G && sceneTime_ > 0.45f) {
      enterScene(SCENE_FREE_ROAM, false);
    }
  }

  void updateSceneBrain(float dt, const MotionState &motion, DirectorOutputs &out) {
    (void)dt;
    switch (scene_) {
      case SCENE_EARTHQUAKE:
        driveAirborne();
        out.screenShakeMag = 5.5f * (sceneTime_ < 1.2f ? 1.0f : 0.45f);
        out.leafBurst = sceneTime_ < 0.25f;
        out.acornBurst = sceneTime_ < 0.18f;
        if (sceneTime_ > 0.55f && actors_[CHAR_BIG].currentState() == ANIM_WIND_FLOAT) {
          setAnim(CHAR_BIG, ANIM_SPECIAL_A, true);
        }
        if (allGrounded() && sceneTime_ > 1.4f) enterScene(SCENE_FREE_ROAM, false);
        if (sceneTime_ > 3.6f) enterScene(SCENE_FREE_ROAM, false);
        break;

      case SCENE_BELLY_BOUNCE:
        world_.setWalkDrive(CHAR_BIG, 0.0f);
        if (sceneTime_ > 2.1f) enterScene(SCENE_FREE_ROAM, false);
        maybeStartAutonomous();
        break;

      case SCENE_UMBRELLA_RAIN: {
        weather_ = WEATHER_RAINY;
        out.rainActive = true;
        const float bigX = world_.body(CHAR_BIG).x;
        const FormationTargets shelter = planUmbrellaShelter(bigX);
        const float chuSlot = shelter.targetX[CHAR_CHU];
        const float chibiSlot = shelter.targetX[CHAR_CHIBI];
        world_.setWalkDrive(CHAR_BIG, (kCenterX - bigX) * 1.4f);
        world_.setWalkDrive(CHAR_CHU, (chuSlot - world_.body(CHAR_CHU).x) * 2.8f);
        world_.setWalkDrive(CHAR_CHIBI, (chibiSlot - world_.body(CHAR_CHIBI).x) * 3.0f);
        faceToward(CHAR_CHU, bigX);
        faceToward(CHAR_CHIBI, bigX);
        const bool chuHuddled = std::fabs(world_.body(CHAR_CHU).x - chuSlot) < 10.0f;
        const bool chibiHuddled = std::fabs(world_.body(CHAR_CHIBI).x - chibiSlot) < 10.0f;
        setAnim(CHAR_CHU, chuHuddled ? ANIM_CURIOUS_INSPECT : ANIM_WALK);
        setAnim(CHAR_CHIBI, chibiHuddled ? ANIM_PEEKABOO : ANIM_WALK);
        if (chuHuddled && chibiHuddled && !huddleCued_) {
          cueEmoteAll(out, EMOTE_HEART);
          huddleCued_ = true;
        }
        if (actors_[CHAR_BIG].currentState() == ANIM_PLAY_A &&
            actors_[CHAR_BIG].stateElapsedSec() > 1.1f) {
          setAnim(CHAR_BIG, ANIM_PLAY_B, true);
        }
        if (sceneTime_ > 6.2f) {
          weather_ = WEATHER_SUNNY;
          enterScene(SCENE_FREE_ROAM, false);
        }
        break;
      }

      case SCENE_SEED_DANCE:
        lineUpForDance();
        out.noteBurst = true;
        out.sparkleBurst = sceneTime_ < 0.2f;
        if (sceneTime_ > 4.8f) enterScene(SCENE_FREE_ROAM, false);
        break;

      case SCENE_PEEKABOO_CHAIN:
        out.sparkleBurst = sceneTime_ < 0.22f;
        if (sceneTime_ < 0.22f) {
          cueEmote(out, CHAR_BIG, EMOTE_QUESTION);
          cueEmote(out, CHAR_CHU, EMOTE_QUESTION);
        }
        if (sceneTime_ > 2.8f) enterScene(SCENE_FREE_ROAM, false);
        break;

      case SCENE_BALL_PASS:
        world_.setWalkDrive(CHAR_CHU, 18.0f);
        world_.setWalkDrive(CHAR_CHIBI, -16.0f);
        faceToward(CHAR_CHU, world_.body(CHAR_CHIBI).x);
        faceToward(CHAR_CHIBI, world_.body(CHAR_CHU).x);
        faceToward(CHAR_BIG, kCenterX);
        if (actors_[CHAR_CHIBI].currentState() == ANIM_PLAY_C &&
            actors_[CHAR_CHIBI].stateElapsedSec() > 0.9f) {
          setAnim(CHAR_CHIBI, ANIM_SPECIAL_A, true);
        }
        if (sceneTime_ > 4.4f) enterScene(SCENE_FREE_ROAM, false);
        break;

      case SCENE_UPSIDE_DOWN_FLOAT:
        driveAirborne();
        out.leafBurst = sceneTime_ < 0.2f;
        break;

      case SCENE_SPIN_VORTEX:
        driveAirborne();
        out.sparkleBurst = sceneTime_ < 0.25f;
        if (sceneTime_ > 2.0f && spinThenDance_) {
          enterScene(SCENE_SEED_DANCE, true);
          pushSfx(out, SFX_TRIO_OCARINA);
          pushSfx(out, SFX_SEED_DANCE);
          out.noteBurst = true;
          out.sparkleBurst = true;
          cueEmoteAll(out, EMOTE_NOTE);
          cueMelody(out, MELODY_SEED_RITUAL);
        }
        break;

      case SCENE_FREEFALL_ZERO_G:
        driveAirborne();
        out.sparkleBurst = sceneTime_ < 0.3f;
        break;

      case SCENE_COZY_NAP: {
        weather_ = (sceneTime_ > 2.4f) ? WEATHER_STARRY_NIGHT : WEATHER_TWILIGHT;
        const FormationTargets nap = planNapPile(kCenterX);
        // Sleep once the pile is close enough that the trio can rest together
        // while remaining outside Big's belly-bounce reach.
        const bool gathered =
            std::fabs(world_.body(CHAR_BIG).x - nap.targetX[CHAR_BIG]) < 18.0f &&
            std::fabs(world_.body(CHAR_CHU).x - nap.targetX[CHAR_CHU]) < 30.0f &&
            std::fabs(world_.body(CHAR_CHIBI).x - nap.targetX[CHAR_CHIBI]) < 30.0f;
        if (!gathered) {
          world_.setWalkDrive(CHAR_BIG,
                              (nap.targetX[CHAR_BIG] - world_.body(CHAR_BIG).x) * 1.6f);
          world_.setWalkDrive(CHAR_CHU,
                              (nap.targetX[CHAR_CHU] - world_.body(CHAR_CHU).x) * 1.8f);
          world_.setWalkDrive(CHAR_CHIBI,
                              (nap.targetX[CHAR_CHIBI] - world_.body(CHAR_CHIBI).x) * 1.8f);
          setAnim(CHAR_BIG, ANIM_WALK);
          setAnim(CHAR_CHU, ANIM_WALK);
          setAnim(CHAR_CHIBI, ANIM_WALK);
        } else {
          world_.setWalkDrive(CHAR_BIG, 0.0f);
          world_.setWalkDrive(CHAR_CHU, 0.0f);
          world_.setWalkDrive(CHAR_CHIBI, 0.0f);
          setAnim(CHAR_BIG, ANIM_SLEEP);
          setAnim(CHAR_CHU, ANIM_SLEEP);
          setAnim(CHAR_CHIBI, ANIM_SLEEP);
          out.zzzActive = true;
          if (!napCued_) {
            cueEmoteAll(out, EMOTE_SLEEP);
            napCued_ = true;
          }
        }
        if (motion.shake_energy > 0.35f || motion.gesture == GESTURE_TAP) {
          enterScene(SCENE_FREE_ROAM, false);
        }
        break;
      }

      case SCENE_PARADE: {
        const float dir = (std::sin(sceneTime_ * 0.35f) >= 0.0f) ? 1.0f : -1.0f;
        const float lead = 52.0f * dir;
        world_.setWalkDrive(CHAR_BIG, lead);
        world_.setWalkDrive(CHAR_CHU, (world_.body(CHAR_BIG).x - 42.0f * dir -
                                       world_.body(CHAR_CHU).x) * 2.0f);
        world_.setWalkDrive(CHAR_CHIBI, (world_.body(CHAR_CHU).x - 36.0f * dir -
                                         world_.body(CHAR_CHIBI).x) * 2.2f);
        actors_[CHAR_BIG].setFacingLeft(dir < 0.0f);
        actors_[CHAR_CHU].setFacingLeft(dir < 0.0f);
        actors_[CHAR_CHIBI].setFacingLeft(dir < 0.0f);
        setAnim(CHAR_BIG, ANIM_WALK);
        setAnim(CHAR_CHU, ANIM_WALK);
        setAnim(CHAR_CHIBI, ANIM_WALK);
        if (sceneTime_ > 8.0f) enterScene(SCENE_FREE_ROAM, false);
        break;
      }

      case SCENE_FREE_ROAM:
      default:
        updateFreeRoam(motion, out);
        maybeStartAutonomous();
        break;
    }
  }

  void updateFreeRoam(const MotionState &motion, DirectorOutputs &out) {
    (void)out;
    if (motion.tilt_x_norm > 0.18f || motion.tilt_x_norm < -0.18f) {
      const float slide = motion.tilt_x_norm * 70.0f;
      world_.setWalkDrive(CHAR_BIG, slide * 0.55f);
      world_.setWalkDrive(CHAR_CHU, slide * 0.9f);
      world_.setWalkDrive(CHAR_CHIBI, slide * 1.15f);
      return;
    }

    for (int i = 0; i < CHAR_COUNT; ++i) {
      const CharId id = static_cast<CharId>(i);
      CharacterActor &a = actors_[id];
      if (forceLock_[id]) continue;
      if (a.currentState() == ANIM_WALK) {
        const float dir = a.facingLeft() ? -1.0f : 1.0f;
        world_.setWalkDrive(id, dir * (28.0f + 10.0f * static_cast<float>(i)));
        if (a.stateElapsedSec() > 1.6f + 0.4f * static_cast<float>(i)) {
          a.setState(ANIM_IDLE, true);
          world_.setWalkDrive(id, 0.0f);
        }
      } else {
        world_.setWalkDrive(id, 0.0f);
        if (a.currentState() == ANIM_IDLE && a.stateElapsedSec() > 1.8f) {
          pickCuriousAnim(id);
        }
      }
    }
  }

  void pickCuriousAnim(CharId id) {
    static const AnimSlot kPool[] = {
        ANIM_WALK,          ANIM_CURIOUS_INSPECT, ANIM_CURIOUS_SCAN, ANIM_PLAY_A,
        ANIM_PLAY_B,        ANIM_PEEK,            ANIM_SIT,          ANIM_LEAF_CHASE,
        ANIM_JUMP_PRIMARY,  ANIM_REACT};
    const int n = static_cast<int>(sizeof(kPool) / sizeof(kPool[0]));
    AnimSlot slot = kPool[rng_.rangeInt(0, n - 1)];
    if (slot == ANIM_WALK) {
      actors_[id].setFacingLeft(rng_.chance(0.5f));
    }
    actors_[id].setState(slot, true);
    if (slot == ANIM_JUMP_PRIMARY) {
      world_.applyImpulse(id, rng_.rangeFloat(-24.0f, 24.0f), -130.0f);
    }
    if (slot == ANIM_CURIOUS_INSPECT || slot == ANIM_CURIOUS_SCAN || slot == ANIM_PEEK ||
        slot == ANIM_PEEKABOO) {
      pendingCurious_ = static_cast<int8_t>(id);
    }
  }

  void maybeStartAutonomous() {
    if (autoSceneTimer_ < 5.5f) return;
    autoSceneTimer_ = 0.0f;
    idleTime_ = 0.0f;
    static const TrioScene kAuto[] = {SCENE_PARADE, SCENE_BALL_PASS, SCENE_UMBRELLA_RAIN,
                                      SCENE_SEED_DANCE, SCENE_PEEKABOO_CHAIN};
    const int n = static_cast<int>(sizeof(kAuto) / sizeof(kAuto[0]));
    const TrioScene next = kAuto[autoIndex_ % n];
    autoIndex_ = (autoIndex_ + 1) % n;
    enterScene(next, true);
  }

  void handlePhysicsEvents(const PhysicsEvents &events, DirectorOutputs &out) {
    if (events.bellyBounceEvent) {
      const bool alreadyBouncing = (scene_ == SCENE_BELLY_BOUNCE);
      if (!alreadyBouncing) enterScene(SCENE_BELLY_BOUNCE, true);
      const CharId small = events.bellyBounceSmall;
      setAnim(CHAR_BIG, ANIM_SPECIAL_A, true);
      setAnim(small, ANIM_JUMP_PRIMARY, true);
      pushSfx(out, SFX_BELLY_BOUNCE);
      pushSfx(out, small == CHAR_CHIBI ? SFX_CHIBI_SQUEAK : SFX_CHU_CHIRP);
      out.sparkleBurst = true;
      out.puffChar = static_cast<int8_t>(small);
      out.flashFx = true;
      cueEmote(out, CHAR_BIG, EMOTE_HEART);
      cueEmote(out, small, EMOTE_HEART);
      cueMelody(out, MELODY_CELEBRATION);
      friendship_.onBellyBounce();
      idleTime_ = 0.0f;
    }
    if (events.buddyBumpEvent && scene_ != SCENE_BELLY_BOUNCE) {
      faceToward(CHAR_CHU, world_.body(CHAR_CHIBI).x);
      faceToward(CHAR_CHIBI, world_.body(CHAR_CHU).x);
      setAnim(CHAR_CHU, ANIM_PLAY_A, true);
      setAnim(CHAR_CHIBI, ANIM_SPECIAL_A, true);
      pushSfx(out, SFX_CHU_CHIRP);
      out.puffChar = CHAR_CHIBI;
      cueEmote(out, CHAR_CHU, EMOTE_HAPPY_SPARK);
      cueEmote(out, CHAR_CHIBI, EMOTE_HAPPY_SPARK);
      friendship_.onBuddyBump();
      idleTime_ = 0.0f;
    }
    for (int i = 0; i < CHAR_COUNT; ++i) {
      if (events.landed[i] || events.floorHit[i]) {
        if (events.landed[i]) pushSfx(out, SFX_LAND_THUD);
        const bool waitingTapHop =
            (i == CHAR_CHU && tapChuPending_) || (i == CHAR_CHIBI && tapChibiPending_);
        if (!waitingTapHop &&
            (actors_[i].currentState() == ANIM_FALL ||
             actors_[i].currentState() == ANIM_JUMP_PRIMARY ||
             actors_[i].currentState() == ANIM_WIND_FLOAT)) {
          setAnim(static_cast<CharId>(i), ANIM_LAND, true);
        }
      }
      if (!world_.body(static_cast<CharId>(i)).grounded &&
          world_.body(static_cast<CharId>(i)).vy > 40.0f &&
          actors_[i].currentState() != ANIM_WIND_FLOAT &&
          actors_[i].currentState() != ANIM_SPIN_DIZZY &&
          scene_ != SCENE_FREEFALL_ZERO_G && scene_ != SCENE_UPSIDE_DOWN_FLOAT) {
        setAnim(static_cast<CharId>(i), ANIM_FALL);
      }
    }
  }

  void recoverFinishedAnims() {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      if (forceLock_[i]) continue;
      CharacterActor &a = actors_[i];
      if (!a.animFinished()) continue;
      if (scene_ == SCENE_COZY_NAP) {
        a.setState(ANIM_SLEEP, true);
      } else if (scene_ == SCENE_SEED_DANCE) {
        a.setState(ANIM_SEED_DANCE, true);
      } else if (scene_ == SCENE_PARADE) {
        a.setState(ANIM_WALK, true);
      } else {
        a.setState(ANIM_IDLE, true);
      }
    }
  }

  void updateTapWave(float dt, DirectorOutputs &out) {
    if (tapWaveTime_ < 0.0f) return;
    tapWaveTime_ += dt;
    if (tapChuPending_ && tapWaveTime_ >= 0.140f) {
      setAnim(CHAR_CHU, ANIM_JUMP_PRIMARY, true);
      world_.applyImpulse(CHAR_CHU, rng_.rangeFloat(-30.0f, 30.0f), -150.0f);
      pushSfx(out, SFX_CHU_CHIRP, pitchFromIntensity(tapWaveMag_, 0.06f));
      tapChuPending_ = false;
    }
    if (tapChibiPending_ && tapWaveTime_ >= 0.280f) {
      setAnim(CHAR_CHIBI, ANIM_JUMP_PRIMARY, true);
      world_.applyImpulse(CHAR_CHIBI, rng_.rangeFloat(-40.0f, 40.0f), -175.0f);
      pushSfx(out, SFX_CHIBI_SQUEAK, pitchFromIntensity(tapWaveMag_, 0.12f));
      tapChibiPending_ = false;
      tapWaveTime_ = -1.0f;
    }
  }

  void driveAirborne() {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      world_.setWalkDrive(static_cast<CharId>(i), 0.0f);
    }
  }

  void lineUpForDance() {
    const FormationTargets dance = planSeedDanceCircle(kCenterX);
    world_.setWalkDrive(CHAR_BIG, (dance.targetX[CHAR_BIG] - world_.body(CHAR_BIG).x) * 2.0f);
    world_.setWalkDrive(CHAR_CHU, (dance.targetX[CHAR_CHU] - world_.body(CHAR_CHU).x) * 2.2f);
    world_.setWalkDrive(CHAR_CHIBI,
                        (dance.targetX[CHAR_CHIBI] - world_.body(CHAR_CHIBI).x) * 2.2f);
    setAnim(CHAR_BIG, ANIM_SEED_DANCE);
    setAnim(CHAR_CHU, ANIM_SPECIAL_A);
    setAnim(CHAR_CHIBI, ANIM_SEED_DANCE);
  }

  bool allGrounded() const {
    return world_.body(CHAR_BIG).grounded && world_.body(CHAR_CHU).grounded &&
           world_.body(CHAR_CHIBI).grounded;
  }

  void rebuildRender(float t) {
    for (int i = 0; i < CHAR_COUNT; ++i) {
      actors_[i].fillRenderState(world_.body(static_cast<CharId>(i)), t, render_[i]);
    }
  }

  void stashPending(const DirectorOutputs &src) {
    for (uint8_t i = 0; i < src.sfxCount; ++i) {
      if (pendingSfxCount_ >= 4) break;
      pendingSfx_[pendingSfxCount_] = src.sfxQueue[i];
      pendingSfxPitch_[pendingSfxCount_] = src.sfxPitch[i];
      ++pendingSfxCount_;
    }
    pendingLeaf_ = pendingLeaf_ || src.leafBurst;
    pendingAcorn_ = pendingAcorn_ || src.acornBurst;
    pendingSparkle_ = pendingSparkle_ || src.sparkleBurst;
    pendingNote_ = pendingNote_ || src.noteBurst;
    if (src.puffChar >= 0) pendingPuff_ = src.puffChar;
    if (src.screenShakeMag > pendingShake_) pendingShake_ = src.screenShakeMag;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      if (src.emoteCue[i] != EMOTE_NONE) pendingEmote_[i] = src.emoteCue[i];
    }
    if (src.melodyCue != MELODY_NONE) pendingMelody_ = src.melodyCue;
    pendingFlash_ = pendingFlash_ || src.flashFx;
    if (src.windFx > pendingWind_) pendingWind_ = src.windFx;
  }

  void drainPending(DirectorOutputs &out) {
    for (uint8_t i = 0; i < pendingSfxCount_; ++i) {
      pushSfx(out, pendingSfx_[i], pendingSfxPitch_[i]);
    }
    pendingSfxCount_ = 0;
    if (pendingLeaf_) out.leafBurst = true;
    if (pendingAcorn_) out.acornBurst = true;
    if (pendingSparkle_) out.sparkleBurst = true;
    if (pendingNote_) out.noteBurst = true;
    if (pendingPuff_ >= 0) out.puffChar = pendingPuff_;
    if (pendingShake_ > out.screenShakeMag) out.screenShakeMag = pendingShake_;
    for (int i = 0; i < CHAR_COUNT; ++i) {
      if (pendingEmote_[i] != EMOTE_NONE) out.emoteCue[i] = pendingEmote_[i];
      pendingEmote_[i] = EMOTE_NONE;
    }
    if (pendingMelody_ != MELODY_NONE) out.melodyCue = pendingMelody_;
    if (pendingFlash_) out.flashFx = true;
    if (pendingWind_ > out.windFx) out.windFx = pendingWind_;
    pendingLeaf_ = false;
    pendingAcorn_ = false;
    pendingSparkle_ = false;
    pendingNote_ = false;
    pendingPuff_ = -1;
    pendingShake_ = 0.0f;
    pendingMelody_ = MELODY_NONE;
    pendingFlash_ = false;
    pendingWind_ = 0.0f;
  }

  void fillPersistentOutputs(const MotionState &motion, DirectorOutputs &out) {
    out.weather = weather_;
    out.activeScene = scene_;
    out.bannerText = (bannerHold_ > 0.0f) ? bannerText_ : "";
    if (scene_ == SCENE_UMBRELLA_RAIN) out.rainActive = true;
    if (scene_ == SCENE_COZY_NAP && actors_[CHAR_BIG].currentState() == ANIM_SLEEP) {
      out.zzzActive = true;
    }
    if (scene_ == SCENE_SEED_DANCE) out.noteBurst = true;
    if (scene_ == SCENE_EARTHQUAKE && out.screenShakeMag < 1.0f) {
      out.screenShakeMag = 2.4f;
    }

    if (!sceneCued_) {
      switch (scene_) {
        case SCENE_SEED_DANCE:
          cueMelody(out, MELODY_SEED_RITUAL);
          cueEmoteAll(out, EMOTE_NOTE);
          break;
        case SCENE_UMBRELLA_RAIN:
          cueMelody(out, MELODY_RAIN_LULLABY);
          break;
        case SCENE_PARADE:
          cueMelody(out, MELODY_TRIO_PARADE);
          cueEmoteAll(out, EMOTE_HAPPY_SPARK);
          break;
        case SCENE_PEEKABOO_CHAIN:
          if (out.emoteCue[CHAR_BIG] == EMOTE_NONE) cueEmote(out, CHAR_BIG, EMOTE_QUESTION);
          if (out.emoteCue[CHAR_CHU] == EMOTE_NONE) cueEmote(out, CHAR_CHU, EMOTE_QUESTION);
          if (out.emoteCue[CHAR_CHIBI] == EMOTE_NONE) {
            cueEmote(out, CHAR_CHIBI, EMOTE_QUESTION);
          }
          break;
        case SCENE_EARTHQUAKE:
        case SCENE_SPIN_VORTEX:
          cueEmoteAll(out, EMOTE_DIZZY);
          break;
        case SCENE_BELLY_BOUNCE:
          cueEmoteAll(out, EMOTE_HEART);
          cueMelody(out, MELODY_CELEBRATION);
          out.flashFx = true;
          break;
        case SCENE_COZY_NAP:
          cueEmoteAll(out, EMOTE_SLEEP);
          break;
        default:
          break;
      }
      sceneCued_ = true;
    }

    if (pendingCurious_ >= 0 && pendingCurious_ < CHAR_COUNT) {
      cueEmote(out, static_cast<CharId>(pendingCurious_), EMOTE_QUESTION);
      pendingCurious_ = -1;
    }

    float wind = std::fabs(sanitizeFinite(motion.tilt_x_norm));
    if (wind < 0.12f) wind = 0.0f;
    if (scene_ == SCENE_EARTHQUAKE && wind < 1.0f) wind = 1.0f;
    if (scene_ == SCENE_SPIN_VORTEX && wind < 0.90f) wind = 0.90f;
    if ((scene_ == SCENE_UPSIDE_DOWN_FLOAT || scene_ == SCENE_FREEFALL_ZERO_G) &&
        wind < 0.55f) {
      wind = 0.55f;
    }
    const SurfaceMaterial mat = materialForWeather(weather_);
    if (weather_ == WEATHER_BREEZY && wind < 0.28f * mat.tiltAccelScale) {
      wind = 0.28f * mat.tiltAccelScale;
    }
    cueWind(out, wind);

    if (scene_ == SCENE_PEEKABOO_CHAIN &&
        actors_[CHAR_CHIBI].currentState() == ANIM_SPIN_DIZZY && sceneTime_ < 0.18f) {
      out.flashFx = true;
    }
  }

  PhysicsWorld world_{};
  FriendshipSystem friendship_{};
  CharacterActor actors_[CHAR_COUNT]{};
  ActorRenderState render_[CHAR_COUNT]{};
  const PackedCharDesc *chars_ = nullptr;
  const PackedAnimDesc (*anims_)[ANIM_SLOT_COUNT] = nullptr;
  Rng rng_{};
  TrioScene scene_ = SCENE_FREE_ROAM;
  WeatherMood weather_ = WEATHER_SUNNY;
  float sceneTime_ = 0.0f;
  float idleTime_ = 0.0f;
  float autoSceneTimer_ = 0.0f;
  float bannerHold_ = 0.0f;
  const char *bannerText_ = "";
  SfxId pendingSfx_[4]{};
  float pendingSfxPitch_[4]{1.0f, 1.0f, 1.0f, 1.0f};
  uint8_t pendingSfxCount_ = 0;
  bool pendingLeaf_ = false;
  bool pendingAcorn_ = false;
  bool pendingSparkle_ = false;
  bool pendingNote_ = false;
  int8_t pendingPuff_ = -1;
  float pendingShake_ = 0.0f;
  EmotionKind pendingEmote_[CHAR_COUNT]{};
  MelodyId pendingMelody_ = MELODY_NONE;
  bool pendingFlash_ = false;
  float pendingWind_ = 0.0f;
  int8_t pendingCurious_ = -1;
  bool sceneCued_ = false;
  bool huddleCued_ = false;
  bool napCued_ = false;
  uint32_t lastGestureSeq_ = 0;
  int autoIndex_ = 0;
  bool spinThenDance_ = false;
  bool forceLock_[CHAR_COUNT]{};
  int shakeCombo_ = 0;
  float shakeComboWindow_ = 0.0f;
  float tapWaveTime_ = -1.0f;
  float tapWaveMag_ = 0.8f;
  bool tapChuPending_ = false;
  bool tapChibiPending_ = false;
  float sfxPitchHint_ = 1.0f;
};

}  // namespace totoro
