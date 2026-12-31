/*
  EvaPulse RoboEyesBuddy — personality brain.
  Maps live IMU motion + discrete events into declarative BehaviorCommands
  consumed by the sketch, renderer glue, and host tests. Pure C++17, zero heap.
*/
#pragma once

#include "../eyes_types.h"

#include <cmath>
#include <cstdint>

namespace roboeyes {

struct BehaviorCommands {
  EyeMood targetMood = MOOD_DEFAULT;
  bool moodChanged = false;

  enum OneShotAnim : uint8_t {
    ANIM_NONE = 0,
    ANIM_BLINK,
    ANIM_WINK_L,
    ANIM_WINK_R,
    ANIM_LAUGH,
    ANIM_CONFUSED,
    ANIM_DIZZY,
    ANIM_STARTLED
  };
  OneShotAnim anim = ANIM_NONE;

  bool useAnalogGaze = false;
  float gazeX = 0.0f;
  float gazeY = 0.0f;
  float inertiaX = 0.0f;
  float inertiaY = 0.0f;

  bool sweat = false;
  bool hFlicker = false;
  float hFlickerAmp = 0.0f;
  bool vFlicker = false;
  float vFlickerAmp = 0.0f;

  bool curiosity = false;
  bool idleAuto = true;

  RoboSfx sfx = SFX_NONE;
  float sfxPitch = 1.0f;

  const char *statusBanner = "";
};

class EyesBehaviorBrain {
 public:
  EyesBehaviorBrain() { reset(); }

  void reset() {
    mood_ = MOOD_DEFAULT;
    prevMood_ = MOOD_DEFAULT;
    phase_ = PHASE_IDLE;
    phaseT_ = 0.0f;
    holdT_ = 0.0f;
    flickerT_ = 0.0f;
    sweatT_ = 0.0f;
    bannerT_ = 0.0f;
    shakeIrritation_ = 0;
    irritationDecayT_ = 0.0f;
    lastEventSeq_ = 0;
    pendingEvent_ = EVT_NONE;
    pendingIntensity_ = 1.0f;
    pendingAnim_ = BehaviorCommands::ANIM_NONE;
    manualLock_ = false;
    manualMood_ = MOOD_DEFAULT;
    manualHold_ = 0.0f;
    inertiaX_ = 0.0f;
    inertiaY_ = 0.0f;
    inertiaVx_ = 0.0f;
    inertiaVy_ = 0.0f;
    banner_ = "";
    hFlicker_ = false;
    vFlicker_ = false;
    hFlickerAmp_ = 6.0f;
    vFlickerAmp_ = 5.0f;
    sweat_ = false;
    lastAnim_ = BehaviorCommands::ANIM_NONE;
    lastSfx_ = SFX_NONE;
    lastPitch_ = 1.0f;
    cmds_ = BehaviorCommands{};
  }

  void injectEvent(MotionEvent e, float intensity = 1.0f) {
    if (e == EVT_NONE || e >= EVT_COUNT) {
      return;
    }
    pendingEvent_ = e;
    pendingIntensity_ = sanitizeIntensity(intensity);
  }

  void requestAnim(BehaviorCommands::OneShotAnim anim) {
    if (anim == BehaviorCommands::ANIM_NONE) {
      return;
    }
    pendingAnim_ = anim;
  }

  void setManualMood(EyeMood mood, float holdSec) {
    if (mood >= MOOD_COUNT) {
      mood = MOOD_DEFAULT;
    }
    manualLock_ = true;
    manualMood_ = mood;
    if (!std::isfinite(holdSec) || holdSec <= 0.0f) {
      manualHold_ = 0.0f;  // indefinite until the next motion event or clear
    } else {
      manualHold_ = holdSec;
    }
    setMood(mood);
    banner_ = bannerForMood(mood);
    bannerT_ = (manualHold_ > 0.0f) ? manualHold_ : 8.0f;
    phase_ = PHASE_MANUAL;
    phaseT_ = 0.0f;
    idleAutoEnabled_ = (mood == MOOD_DEFAULT);
  }

  void clearManualMood() {
    manualLock_ = false;
    manualHold_ = 0.0f;
    if (phase_ == PHASE_MANUAL) {
      phase_ = PHASE_IDLE;
      setMood(MOOD_DEFAULT);
      banner_ = "";
      idleAutoEnabled_ = true;
    }
  }

  BehaviorCommands tick(const ImuMotionState &imu, float dtSec) {
    float dt = dtSec;
    if (!std::isfinite(dt) || dt < 0.0f) {
      dt = 0.0f;
    }
    if (dt > 0.10f) {
      dt = 0.10f;
    }

    lastAnim_ = pendingAnim_;
    pendingAnim_ = BehaviorCommands::ANIM_NONE;
    lastSfx_ = SFX_NONE;
    lastPitch_ = 1.0f;

    consumeImuEvent(imu);
    if (pendingEvent_ != EVT_NONE) {
      applyEvent(pendingEvent_, pendingIntensity_, imu);
      pendingEvent_ = EVT_NONE;
    }

    advanceTimers(dt, imu);
    updateLiveMotion(imu, dt);
    fillCommands(imu);
    return cmds_;
  }

  const BehaviorCommands &commands() const { return cmds_; }
  EyeMood currentMood() const { return mood_; }
  uint8_t shakeIrritation() const { return shakeIrritation_; }
  bool manualLocked() const { return manualLock_; }

 private:
  enum Phase : uint8_t {
    PHASE_IDLE = 0,
    PHASE_PICKUP_STARTLE,
    PHASE_HELD_CURIOUS,
    PHASE_PUTDOWN_HAPPY,
    PHASE_SHAKE_MILD,
    PHASE_DIZZY,
    PHASE_ANGRY,
    PHASE_TAP,
    PHASE_LAUGH,
    PHASE_SCARED,
    PHASE_FREEFALL,
    PHASE_LOVE,
    PHASE_TIRED,
    PHASE_SLEEPY,
    PHASE_TILT,
    PHASE_MANUAL
  };

  static float clampf(float v, float lo, float hi) {
    if (!std::isfinite(v)) {
      return 0.0f;
    }
    if (v < lo) {
      return lo;
    }
    if (v > hi) {
      return hi;
    }
    return v;
  }

  static float sanitizeIntensity(float intensity) {
    if (!std::isfinite(intensity) || intensity <= 0.0f) {
      return 1.0f;
    }
    if (intensity > 2.0f) {
      return 2.0f;
    }
    return intensity;
  }

  static const char *bannerForMood(EyeMood m) {
    switch (m) {
      case MOOD_HAPPY:     return "HAPPY!";
      case MOOD_ANGRY:     return "ANGRY!";
      case MOOD_TIRED:     return "SLEEPY";
      case MOOD_SURPRISED: return "PICKED UP!";
      case MOOD_LOVE:      return "LOVE";
      case MOOD_DIZZY:     return "DIZZY!";
      case MOOD_SCARED:    return "SCARED!";
      case MOOD_CURIOUS:   return "CURIOUS";
      case MOOD_SLEEPY:    return "SLEEPY";
      default:             return "";
    }
  }

  void setMood(EyeMood m) { mood_ = m; }

  void bumpIrritation(uint8_t amount) {
    const uint16_t next = static_cast<uint16_t>(shakeIrritation_) + amount;
    shakeIrritation_ = (next > 8u) ? 8u : static_cast<uint8_t>(next);
    irritationDecayT_ = 0.0f;
  }

  void fire(BehaviorCommands::OneShotAnim anim, RoboSfx sfx, float pitch,
            const char *banner, float bannerSec) {
    lastAnim_ = anim;
    lastSfx_ = sfx;
    lastPitch_ = pitch;
    if (banner != nullptr) {
      banner_ = banner;
      bannerT_ = bannerSec;
    }
  }

  void armFlicker(bool horizontal, bool vertical, float hAmp, float vAmp,
                  float seconds) {
    hFlicker_ = horizontal;
    vFlicker_ = vertical;
    hFlickerAmp_ = hAmp;
    vFlickerAmp_ = vAmp;
    flickerT_ = seconds;
  }

  void armSweat(float seconds) {
    sweat_ = true;
    sweatT_ = seconds;
  }

  void consumeImuEvent(const ImuMotionState &imu) {
    if (imu.event == EVT_NONE || imu.event >= EVT_COUNT) {
      return;
    }
    if (imu.event_seq == lastEventSeq_) {
      return;
    }
    lastEventSeq_ = imu.event_seq;
    applyEvent(imu.event, sanitizeIntensity(imu.event_intensity), imu);
  }

  bool irritatedOrDizzy() const {
    return shakeIrritation_ >= 2u || mood_ == MOOD_DIZZY || mood_ == MOOD_ANGRY ||
           phase_ == PHASE_DIZZY || phase_ == PHASE_ANGRY;
  }

  void escalateAngry(float intensity) {
    manualLock_ = false;
    setMood(MOOD_ANGRY);
    phase_ = PHASE_ANGRY;
    phaseT_ = 0.0f;
    holdT_ = 2.5f;
    bumpIrritation(2);
    armFlicker(true, false, 8.0f, 5.0f, 0.70f);
    armSweat(2.5f);
    fire(BehaviorCommands::ANIM_CONFUSED, SFX_ANGRY_GRUMBLE,
         0.92f + 0.08f * intensity, "HEY!", 2.5f);
    idleAutoEnabled_ = false;
  }

  void applyEvent(MotionEvent e, float intensity, const ImuMotionState &imu) {
    (void)imu;
    if (e == EVT_NONE) {
      return;
    }

    // Motion events interrupt a CLI mood lock so `event pickup` stays testable.
    if (manualLock_ && e != EVT_NONE) {
      manualLock_ = false;
      manualHold_ = 0.0f;
    }

    switch (e) {
      case EVT_PICKED_UP:
        setMood(MOOD_SURPRISED);
        phase_ = PHASE_PICKUP_STARTLE;
        phaseT_ = 0.0f;
        holdT_ = 0.90f;
        armFlicker(false, true, 6.0f, 6.5f, 0.35f);
        armSweat(1.10f);
        fire(BehaviorCommands::ANIM_STARTLED, SFX_PICKUP, 1.0f + 0.06f * intensity,
             "PICKED UP!", 0.90f);
        idleAutoEnabled_ = false;
        break;

      case EVT_PUT_DOWN:
        setMood(MOOD_HAPPY);
        phase_ = PHASE_PUTDOWN_HAPPY;
        phaseT_ = 0.0f;
        holdT_ = 1.20f;
        fire(BehaviorCommands::ANIM_BLINK, SFX_PUTDOWN, 1.0f, "COZY!", 1.20f);
        idleAutoEnabled_ = false;
        sweat_ = false;
        sweatT_ = 0.0f;
        break;

      case EVT_SHAKE_MILD:
        if (irritatedOrDizzy()) {
          escalateAngry(intensity);
          break;
        }
        bumpIrritation(1);
        setMood(MOOD_CURIOUS);
        phase_ = PHASE_SHAKE_MILD;
        phaseT_ = 0.0f;
        holdT_ = 1.40f;
        armFlicker(true, false, 7.0f, 5.0f, 0.55f);
        armSweat(1.20f);
        fire(BehaviorCommands::ANIM_CONFUSED, SFX_CONFUSED_WARBLE,
             1.0f + 0.05f * intensity, "WHOA?", 1.40f);
        idleAutoEnabled_ = false;
        break;

      case EVT_SHAKE_HARD:
        if (irritatedOrDizzy()) {
          escalateAngry(intensity);
          break;
        }
        bumpIrritation(2);
        setMood(MOOD_DIZZY);
        phase_ = PHASE_DIZZY;
        phaseT_ = 0.0f;
        holdT_ = 2.00f;
        armFlicker(true, false, 8.5f, 5.0f, 0.80f);
        armSweat(2.00f);
        fire(BehaviorCommands::ANIM_DIZZY, SFX_DIZZY_SWIRL, 1.0f, "DIZZY!", 2.00f);
        idleAutoEnabled_ = false;
        break;

      case EVT_TAP:
        setMood(MOOD_SURPRISED);
        phase_ = PHASE_TAP;
        phaseT_ = 0.0f;
        holdT_ = 0.70f;
        fire(BehaviorCommands::ANIM_STARTLED, SFX_TAP_BOOP, 1.05f, "BOOP!", 0.70f);
        idleAutoEnabled_ = false;
        break;

      case EVT_DOUBLE_TAP:
        setMood(MOOD_HAPPY);
        phase_ = PHASE_LAUGH;
        phaseT_ = 0.0f;
        holdT_ = 1.30f;
        fire(BehaviorCommands::ANIM_LAUGH, SFX_HAPPY_GIGGLE, 1.0f, "HEHE!", 1.30f);
        idleAutoEnabled_ = false;
        break;

      case EVT_UPSIDE_DOWN:
        setMood(MOOD_SCARED);
        phase_ = PHASE_SCARED;
        phaseT_ = 0.0f;
        holdT_ = 1.60f;
        armFlicker(false, true, 6.0f, 9.0f, 1.20f);
        armSweat(1.60f);
        fire(BehaviorCommands::ANIM_STARTLED, SFX_SCARED_TRILL, 1.08f, "UH-OH!",
             1.60f);
        idleAutoEnabled_ = false;
        break;

      case EVT_FREEFALL:
        setMood(MOOD_SURPRISED);
        phase_ = PHASE_FREEFALL;
        phaseT_ = 0.0f;
        holdT_ = 0.85f;
        armFlicker(false, true, 6.0f, 7.5f, 0.45f);
        fire(BehaviorCommands::ANIM_STARTLED, SFX_FREEFALL_WHEE, 1.12f, "WHEEE!",
             0.85f);
        idleAutoEnabled_ = false;
        break;

      case EVT_SPIN:
        if (irritatedOrDizzy() && phase_ == PHASE_ANGRY) {
          escalateAngry(intensity);
          break;
        }
        bumpIrritation(1);
        setMood(MOOD_DIZZY);
        phase_ = PHASE_DIZZY;
        phaseT_ = 0.0f;
        holdT_ = 1.80f;
        armFlicker(true, true, 6.0f, 6.0f, 0.70f);
        fire(BehaviorCommands::ANIM_DIZZY, SFX_DIZZY_SWIRL, 1.04f, "SPIN!", 1.80f);
        idleAutoEnabled_ = false;
        break;

      case EVT_GENTLE_ROCK:
        shakeIrritation_ = 0;
        irritationDecayT_ = 0.0f;
        setMood(MOOD_LOVE);
        phase_ = PHASE_LOVE;
        phaseT_ = 0.0f;
        holdT_ = 2.40f;
        sweat_ = false;
        sweatT_ = 0.0f;
        fire(BehaviorCommands::ANIM_BLINK, SFX_LOVE_PURR, 0.96f, "LOVE", 2.40f);
        idleAutoEnabled_ = false;
        break;

      case EVT_STILL_SLEEP:
        setMood(MOOD_TIRED);
        phase_ = PHASE_TIRED;
        phaseT_ = 0.0f;
        holdT_ = 1.40f;
        fire(BehaviorCommands::ANIM_BLINK, SFX_NONE, 1.0f, "SLEEPY", 1.40f);
        idleAutoEnabled_ = false;
        break;

      case EVT_TILT_LEFT:
      case EVT_TILT_RIGHT:
      case EVT_TILT_FORWARD:
      case EVT_TILT_BACK:
        if (phase_ == PHASE_SLEEPY || phase_ == PHASE_TIRED) {
          setMood(MOOD_CURIOUS);
        } else if (mood_ == MOOD_DEFAULT || mood_ == MOOD_CURIOUS) {
          setMood(MOOD_CURIOUS);
        }
        phase_ = PHASE_TILT;
        phaseT_ = 0.0f;
        holdT_ = 0.80f;
        fire(BehaviorCommands::ANIM_NONE, SFX_NONE, 1.0f, "CURIOUS", 0.80f);
        idleAutoEnabled_ = false;
        break;

      default:
        break;
    }
  }

  void settleToIdle(const ImuMotionState &imu) {
    if (imu.hand_held) {
      setMood(MOOD_CURIOUS);
      phase_ = PHASE_HELD_CURIOUS;
      banner_ = "CURIOUS";
      bannerT_ = 1.0f;
      idleAutoEnabled_ = false;
      return;
    }
    setMood(MOOD_DEFAULT);
    phase_ = PHASE_IDLE;
    banner_ = "";
    bannerT_ = 0.0f;
    idleAutoEnabled_ = true;
    sweat_ = false;
  }

  void advanceTimers(float dt, const ImuMotionState &imu) {
    phaseT_ += dt;

    if (manualLock_) {
      if (manualHold_ > 0.0f) {
        manualHold_ -= dt;
        if (manualHold_ <= 0.0f) {
          clearManualMood();
        }
      }
      if (manualLock_) {
        setMood(manualMood_);
      }
    }

    if (flickerT_ > 0.0f) {
      flickerT_ -= dt;
      if (flickerT_ <= 0.0f) {
        flickerT_ = 0.0f;
        hFlicker_ = false;
        vFlicker_ = false;
      }
    }
    if (sweatT_ > 0.0f) {
      sweatT_ -= dt;
      if (sweatT_ <= 0.0f) {
        sweatT_ = 0.0f;
        sweat_ = false;
      }
    }
    if (bannerT_ > 0.0f) {
      bannerT_ -= dt;
      if (bannerT_ <= 0.0f) {
        bannerT_ = 0.0f;
        if (phase_ == PHASE_IDLE) {
          banner_ = "";
        }
      }
    }

    if (shakeIrritation_ > 0u) {
      irritationDecayT_ += dt;
      if (irritationDecayT_ >= 3.5f) {
        irritationDecayT_ = 0.0f;
        shakeIrritation_ = static_cast<uint8_t>(shakeIrritation_ - 1u);
      }
    }

    if (manualLock_) {
      return;
    }

    // Stay scared while the device is still inverted.
    if (phase_ == PHASE_SCARED && imu.upside_down) {
      holdT_ = 0.40f;
      setMood(MOOD_SCARED);
      vFlicker_ = true;
      vFlickerAmp_ = 9.0f;
      flickerT_ = 0.25f;
      sweat_ = true;
      banner_ = "UH-OH!";
      return;
    }

    if (phase_ == PHASE_SLEEPY) {
      if (imu.hand_held || imu.shake_energy > 0.18f ||
          std::fabs(imu.tilt_x_norm) > 0.12f ||
          std::fabs(imu.tilt_y_norm) > 0.12f) {
        settleToIdle(imu);
        setMood(MOOD_CURIOUS);
        banner_ = "CURIOUS";
        bannerT_ = 0.8f;
      }
      return;
    }

    if (holdT_ > 0.0f) {
      holdT_ -= dt;
    }

    if (phase_ == PHASE_PICKUP_STARTLE && holdT_ <= 0.0f) {
      setMood(MOOD_CURIOUS);
      phase_ = PHASE_HELD_CURIOUS;
      banner_ = "CURIOUS";
      bannerT_ = 1.2f;
      idleAutoEnabled_ = false;
      return;
    }

    if (phase_ == PHASE_HELD_CURIOUS) {
      setMood(MOOD_CURIOUS);
      if (!imu.hand_held && imu.still_ms > 400u) {
        // Put-down event is the authoritative settle; this is a safety net.
        settleToIdle(imu);
      }
      return;
    }

    if (phase_ == PHASE_TIRED && holdT_ <= 0.0f) {
      setMood(MOOD_SLEEPY);
      phase_ = PHASE_SLEEPY;
      fire(BehaviorCommands::ANIM_NONE, SFX_SLEEP_SIGH, 0.92f, "ZZZ", 4.0f);
      idleAutoEnabled_ = false;
      return;
    }

    if (phase_ == PHASE_PUTDOWN_HAPPY && holdT_ <= 0.0f) {
      settleToIdle(imu);
      lastAnim_ = BehaviorCommands::ANIM_BLINK;
      return;
    }

    if (phase_ == PHASE_ANGRY && holdT_ <= 0.0f) {
      if (imu.hand_held) {
        setMood(MOOD_CURIOUS);
        phase_ = PHASE_HELD_CURIOUS;
        banner_ = "CURIOUS";
        bannerT_ = 0.8f;
      } else {
        settleToIdle(imu);
      }
      return;
    }

    if (holdT_ <= 0.0f && phase_ != PHASE_IDLE && phase_ != PHASE_HELD_CURIOUS &&
        phase_ != PHASE_SLEEPY && phase_ != PHASE_MANUAL) {
      settleToIdle(imu);
    }
  }

  void updateLiveMotion(const ImuMotionState &imu, float dt) {
    const float tx = clampf(imu.tilt_x_norm, -1.0f, 1.0f);
    const float ty = clampf(imu.tilt_y_norm, -1.0f, 1.0f);
    const float ax = clampf(imu.lin_ax, -3.0f, 3.0f);
    const float ay = clampf(imu.lin_ay, -3.0f, 3.0f);

    const bool tilted = (std::fabs(tx) > 0.08f) || (std::fabs(ty) > 0.08f);
    liveGaze_ = tilted || imu.hand_held;
    liveCurious_ = liveGaze_;
    gazeX_ = liveGaze_ ? tx : 0.0f;
    gazeY_ = liveGaze_ ? ty : 0.0f;

    // Critically-damped-ish spring so the eyes lag the chassis like a physical mass.
    const float k = 32.0f;
    const float d = 10.5f;
    const float gain = 16.0f;
    const float axTarget = -ax * gain;
    const float ayTarget = -ay * gain;
    inertiaVx_ += ((axTarget - inertiaX_) * k - inertiaVx_ * d) * dt;
    inertiaVy_ += ((ayTarget - inertiaY_) * k - inertiaVy_ * d) * dt;
    inertiaX_ += inertiaVx_ * dt;
    inertiaY_ += inertiaVy_ * dt;
    inertiaX_ = clampf(inertiaX_, -12.0f, 12.0f);
    inertiaY_ = clampf(inertiaY_, -12.0f, 12.0f);

    if (!liveGaze_ && std::fabs(ax) < 0.04f && std::fabs(ay) < 0.04f) {
      inertiaX_ *= (1.0f - clampf(dt * 6.0f, 0.0f, 1.0f));
      inertiaY_ *= (1.0f - clampf(dt * 6.0f, 0.0f, 1.0f));
    }
  }

  void fillCommands(const ImuMotionState &imu) {
    cmds_.targetMood = mood_;
    cmds_.moodChanged = (mood_ != prevMood_);
    prevMood_ = mood_;
    cmds_.anim = lastAnim_;
    cmds_.useAnalogGaze = liveGaze_;
    cmds_.gazeX = gazeX_;
    cmds_.gazeY = gazeY_;
    cmds_.inertiaX = inertiaX_;
    cmds_.inertiaY = inertiaY_;
    cmds_.sweat = sweat_;
    cmds_.hFlicker = hFlicker_;
    cmds_.hFlickerAmp = hFlicker_ ? hFlickerAmp_ : 0.0f;
    cmds_.vFlicker = vFlicker_;
    cmds_.vFlickerAmp = vFlicker_ ? vFlickerAmp_ : 0.0f;
    cmds_.curiosity = liveCurious_ || mood_ == MOOD_CURIOUS ||
                      phase_ == PHASE_HELD_CURIOUS;
    cmds_.idleAuto = idleAutoEnabled_ && !imu.hand_held && !liveGaze_ &&
                     phase_ == PHASE_IDLE && mood_ == MOOD_DEFAULT;
    cmds_.sfx = lastSfx_;
    cmds_.sfxPitch = lastPitch_;
    cmds_.statusBanner = (banner_ != nullptr) ? banner_ : "";
  }

  BehaviorCommands cmds_{};
  EyeMood mood_ = MOOD_DEFAULT;
  EyeMood prevMood_ = MOOD_DEFAULT;
  Phase phase_ = PHASE_IDLE;
  float phaseT_ = 0.0f;
  float holdT_ = 0.0f;
  float flickerT_ = 0.0f;
  float sweatT_ = 0.0f;
  float bannerT_ = 0.0f;
  uint8_t shakeIrritation_ = 0;
  float irritationDecayT_ = 0.0f;
  uint32_t lastEventSeq_ = 0;
  MotionEvent pendingEvent_ = EVT_NONE;
  float pendingIntensity_ = 1.0f;
  BehaviorCommands::OneShotAnim pendingAnim_ = BehaviorCommands::ANIM_NONE;
  bool manualLock_ = false;
  EyeMood manualMood_ = MOOD_DEFAULT;
  float manualHold_ = 0.0f;
  float inertiaX_ = 0.0f;
  float inertiaY_ = 0.0f;
  float inertiaVx_ = 0.0f;
  float inertiaVy_ = 0.0f;
  float gazeX_ = 0.0f;
  float gazeY_ = 0.0f;
  bool liveGaze_ = false;
  bool liveCurious_ = false;
  bool idleAutoEnabled_ = true;
  bool sweat_ = false;
  bool hFlicker_ = false;
  bool vFlicker_ = false;
  float hFlickerAmp_ = 6.0f;
  float vFlickerAmp_ = 5.0f;
  const char *banner_ = "";
  BehaviorCommands::OneShotAnim lastAnim_ = BehaviorCommands::ANIM_NONE;
  RoboSfx lastSfx_ = SFX_NONE;
  float lastPitch_ = 1.0f;
};

}  // namespace roboeyes
