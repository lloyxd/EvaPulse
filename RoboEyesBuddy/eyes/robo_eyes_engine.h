/*
  EvaPulse RoboEyesBuddy — FluxGarage RoboEyes-inspired animation engine.
  Scaled for 320x240: default eyes ~88x96, radius 22, gap 28.
  Dt-independent exponential tweening, moods, gaze, cyclops, sweat, flicker.
  Zero heap. Portable C++17.
*/
#pragma once

#include "../eyes_types.h"
#include "../board_pins.h"

#include <stdint.h>
#include <math.h>

namespace roboeyes {

static constexpr float kDefaultEyeW = 88.0f;
static constexpr float kDefaultEyeH = 96.0f;
static constexpr float kDefaultEyeR = 22.0f;
static constexpr float kDefaultSpace = 28.0f;
static constexpr float kGazeTravelX = 26.0f;
static constexpr float kGazeTravelY = 20.0f;

struct SweatDrop {
  float x;
  float y;
  float w;
  float h;
  float yMax;
  float speed;
};

struct EyeGeom {
  float cx;
  float cy;
  float w;
  float h;
  float r;
  float tiredLid;
  float angryLid;
  float happyLid;
  float open;  // 0 closed .. 1 open
};

struct EyeFrameState {
  EyeMood mood;
  EyeTheme theme;
  GazePos gaze;
  EyeGeom left;
  EyeGeom right;
  float cyclops;
  float space;
  bool sweatOn;
  SweatDrop sweat[3];
  bool dizzy;
  float dizzyAngle;
  float dizzyOrbitX;
  float dizzyOrbitY;
  bool loveFx;
  bool blush;
  bool sleepyZzz;
  float zzzPhase;
  float laughAmt;
  float confusedAmt;
  float startledAmt;
  float glow;
  float timeSec;
  float gazeNx;
  float gazeNy;
  float inertiaX;
  float inertiaY;
};

class RoboEyesEngine {
 public:
  RoboEyesEngine() { reset_(); }

  void begin() { reset_(); }

  void setWidth(float leftEye, float rightEye) {
    baseWL_ = clampf_(leftEye, 8.0f, 180.0f);
    baseWR_ = clampf_(rightEye, 8.0f, 180.0f);
  }

  void setHeight(float leftEye, float rightEye) {
    baseHL_ = clampf_(leftEye, 8.0f, 200.0f);
    baseHR_ = clampf_(rightEye, 8.0f, 200.0f);
  }

  void setBorderradius(float leftEye, float rightEye) {
    baseRL_ = clampf_(leftEye, 0.0f, 80.0f);
    baseRR_ = clampf_(rightEye, 0.0f, 80.0f);
  }

  void setSpacebetween(float space) { baseSpace_ = clampf_(space, -20.0f, 80.0f); }

  void setMood(EyeMood m) {
    if (m >= MOOD_COUNT) {
      m = MOOD_DEFAULT;
    }
    mood_ = m;
  }

  void setPosition(GazePos p) {
    if (p >= POS_COUNT) {
      p = POS_CENTER;
    }
    gazePos_ = p;
    analogGaze_ = false;
    gazeNxT_ = 0.0f;
    gazeNyT_ = 0.0f;
    applyDiscreteGaze_(p);
  }

  void setAnalogGaze(float nx, float ny) {
    analogGaze_ = true;
    gazeNxT_ = clampf_(nx, -1.0f, 1.0f);
    gazeNyT_ = clampf_(ny, -1.0f, 1.0f);
    gazeXT_ = gazeNxT_ * kGazeTravelX;
    gazeYT_ = gazeNyT_ * kGazeTravelY;
  }

  void setInertiaOffset(float dx, float dy) {
    inertiaXT_ = clampf_(dx, -28.0f, 28.0f);
    inertiaYT_ = clampf_(dy, -28.0f, 28.0f);
  }

  void setCuriosity(bool on) { curiosity_ = on; }

  void setCyclops(bool on) { cyclopsT_ = on ? 1.0f : 0.0f; }

  void setSweat(bool on) { sweatOn_ = on; }

  void setHFlicker(bool on, float amp = 6.0f) {
    hFlicker_ = on;
    hFlickerAmp_ = clampf_(amp, 0.0f, 24.0f);
  }

  void setVFlicker(bool on, float amp = 5.0f) {
    vFlicker_ = on;
    vFlickerAmp_ = clampf_(amp, 0.0f, 24.0f);
  }

  void setAutoblinker(bool on, float intervalSec = 3.2f, float varSec = 2.0f) {
    autoBlink_ = on;
    blinkInterval_ = clampf_(intervalSec, 0.4f, 12.0f);
    blinkVar_ = clampf_(varSec, 0.0f, 8.0f);
    if (on && blinkWait_ <= 0.0f) {
      blinkWait_ = nextBlinkWait_();
    }
  }

  void setIdleMode(bool on, float intervalSec = 2.6f, float varSec = 2.2f) {
    idle_ = on;
    idleInterval_ = clampf_(intervalSec, 0.4f, 12.0f);
    idleVar_ = clampf_(varSec, 0.0f, 8.0f);
    if (on && idleWait_ <= 0.0f) {
      idleWait_ = nextIdleWait_();
    }
  }

  void blink() {
    blinkL_ = 1.0f;
    blinkR_ = 1.0f;
    blinkPhase_ = 1;
    blinkT_ = 0.0f;
  }

  void wink(bool leftEye) {
    if (leftEye) {
      blinkL_ = 1.0f;
    } else {
      blinkR_ = 1.0f;
    }
    blinkPhase_ = 1;
    blinkT_ = 0.0f;
  }

  void animLaugh() {
    laughT_ = 0.85f;
    setMood(MOOD_HAPPY);
  }

  void animConfused() {
    confusedT_ = 0.90f;
    confusedAsym_ = 1.0f;
  }

  void animDizzy() {
    dizzyT_ = 1.40f;
    setMood(MOOD_DIZZY);
  }

  void animStartled() {
    startledT_ = 0.70f;
    setMood(MOOD_SURPRISED);
  }

  void setTheme(EyeTheme t) {
    if (t >= THEME_COUNT) {
      t = THEME_CYAN_NEON;
    }
    theme_ = t;
  }

  void open() {
    blinkL_ = 0.0f;
    blinkR_ = 0.0f;
    blinkPhase_ = 0;
  }

  void close() {
    blinkL_ = 1.0f;
    blinkR_ = 1.0f;
    blinkPhase_ = 2;
  }

  void update(float dtSec) {
    if (!(dtSec > 0.0f) || dtSec > 0.25f) {
      dtSec = 1.0f / 60.0f;
    }
    timeSec_ += dtSec;

    tickBlink_(dtSec);
    tickIdle_(dtSec);
    tickSweat_(dtSec);
    tickAnims_(dtSec);

    applyMoodTargets_();
    applyCuriosityTargets_();
    applyCyclopsTargets_();

    const float flickX = flickerOffset_(hFlicker_ || laughHoldH_, hFlickerAmp_, timeSec_ * 37.0f);
    const float flickY = flickerOffset_(vFlicker_ || laughHoldV_ || startledHold_,
                                        vFlicker_ ? vFlickerAmp_ : 5.0f, timeSec_ * 41.0f);

    tween_(gazeX_, gazeXT_, dtSec, 9.0f);
    tween_(gazeY_, gazeYT_, dtSec, 9.0f);
    tween_(gazeNx_, gazeNxT_, dtSec, 9.0f);
    tween_(gazeNy_, gazeNyT_, dtSec, 9.0f);
    tween_(inertiaX_, inertiaXT_, dtSec, 7.0f);
    tween_(inertiaY_, inertiaYT_, dtSec, 7.0f);
    tween_(cyclops_, cyclopsT_, dtSec, 8.0f);
    tween_(space_, spaceT_, dtSec, 8.0f);

    tween_(wL_, wLT_, dtSec, 11.0f);
    tween_(wR_, wRT_, dtSec, 11.0f);
    tween_(hL_, hLT_, dtSec, 11.0f);
    tween_(hR_, hRT_, dtSec, 11.0f);
    tween_(rL_, rLT_, dtSec, 10.0f);
    tween_(rR_, rRT_, dtSec, 10.0f);
    tween_(tiredL_, tiredLT_, dtSec, 10.0f);
    tween_(tiredR_, tiredRT_, dtSec, 10.0f);
    tween_(angryL_, angryLT_, dtSec, 10.0f);
    tween_(angryR_, angryRT_, dtSec, 10.0f);
    tween_(happyL_, happyLT_, dtSec, 10.0f);
    tween_(happyR_, happyRT_, dtSec, 10.0f);
    tween_(openL_, openLT_, dtSec, 18.0f);
    tween_(openR_, openRT_, dtSec, 18.0f);

    const float pairW = wL_ + wR_ + space_;
    const float originX = 0.5f * (static_cast<float>(SCREEN_W) - pairW);
    float leftCx = originX + 0.5f * wL_;
    float rightCx = originX + wL_ + space_ + 0.5f * wR_;
    const float midY = 0.5f * static_cast<float>(SCREEN_H);

    const float bounceY = laughBounce_(dtSec);
    const float shakeX = confusedShake_();
    const float shiverY = startledShiver_();
    const float orbitX = dizzyOrbitX_();
    const float orbitY = dizzyOrbitY_();

    const float ox = gazeX_ + inertiaX_ + flickX + shakeX + orbitX;
    const float oy = gazeY_ + inertiaY_ + flickY + bounceY + shiverY + orbitY;

    leftCx += ox;
    rightCx += ox;
    float leftCy = midY + oy - 0.5f * (hL_ - baseHL_);
    float rightCy = midY + oy - 0.5f * (hR_ - baseHR_);

    if (cyclops_ > 0.001f) {
      const float cx = 0.5f * static_cast<float>(SCREEN_W) + ox;
      leftCx = leftCx + (cx - leftCx) * cyclops_;
      rightCx = rightCx + (cx - rightCx) * cyclops_;
    }

    fillGeom_(state_.left, leftCx, leftCy, wL_, hL_ * openL_, rL_, tiredL_, angryL_, happyL_, openL_);
    fillGeom_(state_.right, rightCx, rightCy, wR_, hR_ * openR_, rR_, tiredR_, angryR_, happyR_, openR_);

    state_.mood = mood_;
    state_.theme = theme_;
    state_.gaze = gazePos_;
    state_.cyclops = cyclops_;
    state_.space = space_;
    state_.sweatOn = sweatOn_;
    for (int i = 0; i < 3; ++i) {
      state_.sweat[i] = sweat_[i];
    }
    state_.dizzy = (mood_ == MOOD_DIZZY) || (dizzyT_ > 0.0f);
    state_.dizzyAngle = dizzyAngle_;
    state_.dizzyOrbitX = orbitX;
    state_.dizzyOrbitY = orbitY;
    state_.loveFx = (mood_ == MOOD_LOVE);
    state_.blush = (mood_ == MOOD_LOVE) || (mood_ == MOOD_HAPPY);
    state_.sleepyZzz = (mood_ == MOOD_SLEEPY);
    state_.zzzPhase = zzzPhase_;
    state_.laughAmt = laughT_ > 0.0f ? 1.0f : 0.0f;
    state_.confusedAmt = confusedT_ > 0.0f ? 1.0f : 0.0f;
    state_.startledAmt = startledT_ > 0.0f ? 1.0f : 0.0f;
    state_.glow = glowForMood_(mood_);
    state_.timeSec = timeSec_;
    state_.gazeNx = gazeNx_;
    state_.gazeNy = gazeNy_;
    state_.inertiaX = inertiaX_;
    state_.inertiaY = inertiaY_;
  }

  const EyeFrameState &state() const { return state_; }
  EyeMood mood() const { return mood_; }
  EyeTheme theme() const { return theme_; }
  GazePos position() const { return gazePos_; }

 private:
  static float clampf_(float v, float lo, float hi) {
    if (v < lo) {
      return lo;
    }
    if (v > hi) {
      return hi;
    }
    return v;
  }

  static void tween_(float &v, float target, float dt, float hz) {
    const float a = 1.0f - expf(-hz * dt);
    v += (target - v) * a;
  }

  static void fillGeom_(EyeGeom &g, float cx, float cy, float w, float h, float r,
                        float tired, float angry, float happy, float open) {
    g.cx = cx;
    g.cy = cy;
    g.w = w;
    g.h = h < 2.0f ? 2.0f : h;
    g.r = r;
    if (g.r > 0.5f * g.w) {
      g.r = 0.5f * g.w;
    }
    if (g.r > 0.5f * g.h) {
      g.r = 0.5f * g.h;
    }
    g.tiredLid = tired;
    g.angryLid = angry;
    g.happyLid = happy;
    g.open = open;
  }

  uint32_t rnd_() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
  }

  float rnd01_() { return static_cast<float>(rnd_() & 0xFFFFu) / 65535.0f; }

  float nextBlinkWait_() { return blinkInterval_ + rnd01_() * blinkVar_; }
  float nextIdleWait_() { return idleInterval_ + rnd01_() * idleVar_; }

  void reset_() {
    mood_ = MOOD_DEFAULT;
    theme_ = THEME_CYAN_NEON;
    gazePos_ = POS_CENTER;
    analogGaze_ = false;
    curiosity_ = false;
    sweatOn_ = false;
    hFlicker_ = false;
    vFlicker_ = false;
    autoBlink_ = false;
    idle_ = false;
    hFlickerAmp_ = 6.0f;
    vFlickerAmp_ = 5.0f;
    blinkInterval_ = 3.2f;
    blinkVar_ = 2.0f;
    idleInterval_ = 2.6f;
    idleVar_ = 2.2f;
    blinkWait_ = 3.2f;
    idleWait_ = 2.6f;
    baseWL_ = kDefaultEyeW;
    baseWR_ = kDefaultEyeW;
    baseHL_ = kDefaultEyeH;
    baseHR_ = kDefaultEyeH;
    baseRL_ = kDefaultEyeR;
    baseRR_ = kDefaultEyeR;
    baseSpace_ = kDefaultSpace;
    wL_ = wLT_ = baseWL_;
    wR_ = wRT_ = baseWR_;
    hL_ = hLT_ = baseHL_;
    hR_ = hRT_ = baseHR_;
    rL_ = rLT_ = baseRL_;
    rR_ = rRT_ = baseRR_;
    space_ = spaceT_ = baseSpace_;
    tiredL_ = tiredLT_ = 0.0f;
    tiredR_ = tiredRT_ = 0.0f;
    angryL_ = angryLT_ = 0.0f;
    angryR_ = angryRT_ = 0.0f;
    happyL_ = happyLT_ = 0.0f;
    happyR_ = happyRT_ = 0.0f;
    openL_ = openLT_ = 1.0f;
    openR_ = openRT_ = 1.0f;
    cyclops_ = cyclopsT_ = 0.0f;
    gazeX_ = gazeXT_ = 0.0f;
    gazeY_ = gazeYT_ = 0.0f;
    gazeNx_ = gazeNxT_ = 0.0f;
    gazeNy_ = gazeNyT_ = 0.0f;
    inertiaX_ = inertiaXT_ = 0.0f;
    inertiaY_ = inertiaYT_ = 0.0f;
    blinkL_ = blinkR_ = 0.0f;
    blinkPhase_ = 0;
    blinkT_ = 0.0f;
    laughT_ = 0.0f;
    confusedT_ = 0.0f;
    dizzyT_ = 0.0f;
    startledT_ = 0.0f;
    laughHoldH_ = false;
    laughHoldV_ = false;
    startledHold_ = false;
    confusedAsym_ = 0.0f;
    dizzyAngle_ = 0.0f;
    zzzPhase_ = 0.0f;
    timeSec_ = 0.0f;
    rng_ = 0xA341316Cu;
    sweat_[0] = SweatDrop{48.0f, 8.0f, 7.0f, 12.0f, 46.0f, 38.0f};
    sweat_[1] = SweatDrop{160.0f, 14.0f, 6.0f, 11.0f, 52.0f, 32.0f};
    sweat_[2] = SweatDrop{268.0f, 6.0f, 7.0f, 13.0f, 44.0f, 42.0f};
    applyMoodTargets_();
    update(1.0f / 60.0f);
    // snap first frame so eyes start fully open at rest pose
    wL_ = wLT_;
    wR_ = wRT_;
    hL_ = hLT_;
    hR_ = hRT_;
    rL_ = rLT_;
    rR_ = rRT_;
    space_ = spaceT_;
    openL_ = openLT_ = 1.0f;
    openR_ = openRT_ = 1.0f;
    update(1.0f / 60.0f);
  }

  void applyDiscreteGaze_(GazePos p) {
    float nx = 0.0f;
    float ny = 0.0f;
    switch (p) {
      case POS_N:  ny = -1.0f; break;
      case POS_NE: nx = 1.0f; ny = -1.0f; break;
      case POS_E:  nx = 1.0f; break;
      case POS_SE: nx = 1.0f; ny = 1.0f; break;
      case POS_S:  ny = 1.0f; break;
      case POS_SW: nx = -1.0f; ny = 1.0f; break;
      case POS_W:  nx = -1.0f; break;
      case POS_NW: nx = -1.0f; ny = -1.0f; break;
      default: break;
    }
    gazeNxT_ = nx;
    gazeNyT_ = ny;
    gazeXT_ = nx * kGazeTravelX;
    gazeYT_ = ny * kGazeTravelY;
  }

  void applyMoodTargets_() {
    wLT_ = baseWL_;
    wRT_ = baseWR_;
    hLT_ = baseHL_;
    hRT_ = baseHR_;
    rLT_ = baseRL_;
    rRT_ = baseRR_;
    tiredLT_ = tiredRT_ = 0.0f;
    angryLT_ = angryRT_ = 0.0f;
    happyLT_ = happyRT_ = 0.0f;
    spaceT_ = baseSpace_;

    switch (mood_) {
      case MOOD_HAPPY:
        happyLT_ = happyRT_ = 0.92f;
        hLT_ = baseHL_ * 0.92f;
        hRT_ = baseHR_ * 0.92f;
        wLT_ = baseWL_ * 1.04f;
        wRT_ = baseWR_ * 1.04f;
        rLT_ = baseRL_ + 2.0f;
        rRT_ = baseRR_ + 2.0f;
        break;
      case MOOD_ANGRY:
        angryLT_ = angryRT_ = 0.95f;
        hLT_ = baseHL_ * 0.86f;
        hRT_ = baseHR_ * 0.86f;
        wLT_ = baseWL_ * 0.96f;
        wRT_ = baseWR_ * 0.96f;
        rLT_ = baseRL_ * 0.72f;
        rRT_ = baseRR_ * 0.72f;
        break;
      case MOOD_TIRED:
        tiredLT_ = tiredRT_ = 0.78f;
        hLT_ = baseHL_ * 0.78f;
        hRT_ = baseHR_ * 0.78f;
        break;
      case MOOD_SURPRISED:
        wLT_ = baseWL_ * 1.10f;
        wRT_ = baseWR_ * 1.10f;
        hLT_ = baseHL_ * 1.16f;
        hRT_ = baseHR_ * 1.16f;
        rLT_ = baseRL_ + 6.0f;
        rRT_ = baseRR_ + 6.0f;
        break;
      case MOOD_LOVE:
        happyLT_ = happyRT_ = 0.88f;
        wLT_ = baseWL_ * 1.06f;
        wRT_ = baseWR_ * 1.06f;
        hLT_ = baseHL_ * 0.96f;
        hRT_ = baseHR_ * 0.96f;
        rLT_ = baseRL_ + 4.0f;
        rRT_ = baseRR_ + 4.0f;
        break;
      case MOOD_DIZZY:
        wLT_ = baseWL_ * 0.98f;
        wRT_ = baseWR_ * 0.98f;
        hLT_ = baseHL_ * 0.98f;
        hRT_ = baseHR_ * 0.98f;
        rLT_ = baseRL_ + 8.0f;
        rRT_ = baseRR_ + 8.0f;
        break;
      case MOOD_SCARED:
        wLT_ = baseWL_ * 0.90f;
        wRT_ = baseWR_ * 0.90f;
        hLT_ = baseHL_ * 1.08f;
        hRT_ = baseHR_ * 1.08f;
        rLT_ = baseRL_ + 3.0f;
        rRT_ = baseRR_ + 3.0f;
        tiredLT_ = tiredRT_ = 0.18f;
        break;
      case MOOD_CURIOUS:
        curiosity_ = true;
        hLT_ = baseHL_ * 1.04f;
        hRT_ = baseHR_ * 1.04f;
        break;
      case MOOD_SLEEPY:
        tiredLT_ = tiredRT_ = 0.94f;
        hLT_ = baseHL_ * 0.62f;
        hRT_ = baseHR_ * 0.62f;
        happyLT_ = happyRT_ = 0.12f;
        break;
      default:
        break;
    }

    if (confusedAsym_ > 0.0f) {
      hLT_ *= 1.12f;
      hRT_ *= 0.84f;
      wLT_ *= 0.94f;
      wRT_ *= 1.06f;
    }
    if (startledT_ > 0.0f) {
      const float pop = 1.0f + 0.18f * (startledT_ / 0.70f);
      wLT_ *= pop;
      wRT_ *= pop;
      hLT_ *= pop;
      hRT_ *= pop;
    }
    if (laughT_ > 0.0f) {
      happyLT_ = happyRT_ = 1.0f;
    }
  }

  void applyCuriosityTargets_() {
    if (!curiosity_ && mood_ != MOOD_CURIOUS) {
      return;
    }
    const float nx = gazeNxT_;
    if (nx <= -0.45f) {
      hLT_ *= 1.22f;
    } else if (nx >= 0.45f) {
      hRT_ *= 1.22f;
    }
  }

  void applyCyclopsTargets_() {
    if (cyclopsT_ > 0.5f) {
      spaceT_ = 0.0f;
      const float mergedW = baseWL_ + baseWR_ + baseSpace_ * 0.35f;
      wLT_ = mergedW * 0.92f;
      wRT_ = mergedW * 0.92f;
      hLT_ *= 1.08f;
      hRT_ *= 1.08f;
    }
  }

  void tickBlink_(float dt) {
    if (autoBlink_ && blinkPhase_ == 0) {
      blinkWait_ -= dt;
      if (blinkWait_ <= 0.0f) {
        blink();
        blinkWait_ = nextBlinkWait_();
      }
    }
    if (blinkPhase_ == 1) {
      blinkT_ += dt;
      const float closeDur = 0.07f;
      const float holdDur = 0.04f;
      const float openDur = 0.09f;
      if (blinkT_ < closeDur) {
        const float u = blinkT_ / closeDur;
        openLT_ = blinkL_ > 0.5f ? (1.0f - u) : 1.0f;
        openRT_ = blinkR_ > 0.5f ? (1.0f - u) : 1.0f;
      } else if (blinkT_ < closeDur + holdDur) {
        openLT_ = blinkL_ > 0.5f ? 0.06f : 1.0f;
        openRT_ = blinkR_ > 0.5f ? 0.06f : 1.0f;
      } else if (blinkT_ < closeDur + holdDur + openDur) {
        const float u = (blinkT_ - closeDur - holdDur) / openDur;
        openLT_ = blinkL_ > 0.5f ? u : 1.0f;
        openRT_ = blinkR_ > 0.5f ? u : 1.0f;
      } else {
        openLT_ = 1.0f;
        openRT_ = 1.0f;
        blinkPhase_ = 0;
        blinkL_ = blinkR_ = 0.0f;
      }
    } else if (blinkPhase_ == 2) {
      openLT_ = 0.06f;
      openRT_ = 0.06f;
    } else {
      openLT_ = 1.0f;
      openRT_ = 1.0f;
    }
  }

  void tickIdle_(float dt) {
    if (!idle_ || analogGaze_) {
      return;
    }
    idleWait_ -= dt;
    if (idleWait_ <= 0.0f) {
      const uint32_t pick = rnd_() % 9u;
      setPosition(static_cast<GazePos>(pick));
      idleWait_ = nextIdleWait_();
    }
  }

  void tickSweat_(float dt) {
    if (!sweatOn_) {
      return;
    }
    for (int i = 0; i < 3; ++i) {
      SweatDrop &d = sweat_[i];
      d.y += d.speed * dt;
      const float mid = 0.5f * d.yMax;
      if (d.y < mid) {
        d.w += 6.0f * dt;
        d.h += 10.0f * dt;
      } else {
        d.w -= 2.0f * dt;
        d.h -= 8.0f * dt;
      }
      if (d.w < 3.0f) {
        d.w = 3.0f;
      }
      if (d.h < 5.0f) {
        d.h = 5.0f;
      }
      if (d.y >= d.yMax) {
        d.y = 4.0f + rnd01_() * 6.0f;
        d.yMax = 36.0f + rnd01_() * 22.0f;
        d.w = 5.0f;
        d.h = 8.0f;
        if (i == 0) {
          d.x = 36.0f + rnd01_() * 28.0f;
        } else if (i == 1) {
          d.x = 140.0f + rnd01_() * 40.0f;
        } else {
          d.x = 248.0f + rnd01_() * 28.0f;
        }
      }
    }
  }

  void tickAnims_(float dt) {
    if (laughT_ > 0.0f) {
      laughT_ -= dt;
      laughHoldV_ = true;
      if (laughT_ <= 0.0f) {
        laughT_ = 0.0f;
        laughHoldV_ = false;
      }
    }
    if (confusedT_ > 0.0f) {
      confusedT_ -= dt;
      laughHoldH_ = true;
      confusedAsym_ = 1.0f;
      if (confusedT_ <= 0.0f) {
        confusedT_ = 0.0f;
        laughHoldH_ = false;
        confusedAsym_ = 0.0f;
      }
    }
    if (dizzyT_ > 0.0f) {
      dizzyT_ -= dt;
      if (dizzyT_ < 0.0f) {
        dizzyT_ = 0.0f;
      }
    }
    if (startledT_ > 0.0f) {
      startledT_ -= dt;
      startledHold_ = true;
      if (startledT_ <= 0.0f) {
        startledT_ = 0.0f;
        startledHold_ = false;
      }
    }
    if (mood_ == MOOD_DIZZY || dizzyT_ > 0.0f) {
      dizzyAngle_ += dt * 7.4f;
      if (dizzyAngle_ > 6.2831853f) {
        dizzyAngle_ -= 6.2831853f;
      }
    }
    if (mood_ == MOOD_SLEEPY) {
      zzzPhase_ += dt * 0.55f;
      if (zzzPhase_ > 1.0f) {
        zzzPhase_ -= 1.0f;
      }
    }
  }

  float flickerOffset_(bool on, float amp, float t) const {
    if (!on) {
      return 0.0f;
    }
    const int step = static_cast<int>(t) & 1;
    return step ? amp : -amp;
  }

  float laughBounce_(float dt) const {
    (void)dt;
    if (laughT_ <= 0.0f) {
      return 0.0f;
    }
    return 7.0f * sinf(timeSec_ * 28.0f);
  }

  float confusedShake_() const {
    if (confusedT_ <= 0.0f) {
      return 0.0f;
    }
    return 10.0f * sinf(timeSec_ * 34.0f);
  }

  float startledShiver_() const {
    if (startledT_ <= 0.0f) {
      return 0.0f;
    }
    return 4.5f * sinf(timeSec_ * 52.0f);
  }

  float dizzyOrbitX_() const {
    if (mood_ != MOOD_DIZZY && dizzyT_ <= 0.0f) {
      return 0.0f;
    }
    return 8.0f * cosf(dizzyAngle_);
  }

  float dizzyOrbitY_() const {
    if (mood_ != MOOD_DIZZY && dizzyT_ <= 0.0f) {
      return 0.0f;
    }
    return 6.0f * sinf(dizzyAngle_ * 1.15f);
  }

  static float glowForMood_(EyeMood m) {
    switch (m) {
      case MOOD_LOVE: return 1.15f;
      case MOOD_HAPPY: return 1.05f;
      case MOOD_ANGRY: return 0.95f;
      case MOOD_SURPRISED: return 1.20f;
      case MOOD_SLEEPY: return 0.55f;
      case MOOD_TIRED: return 0.70f;
      default: return 0.90f;
    }
  }

  EyeMood mood_;
  EyeTheme theme_;
  GazePos gazePos_;
  bool analogGaze_;
  bool curiosity_;
  bool sweatOn_;
  bool hFlicker_;
  bool vFlicker_;
  bool autoBlink_;
  bool idle_;
  bool laughHoldH_;
  bool laughHoldV_;
  bool startledHold_;
  float hFlickerAmp_;
  float vFlickerAmp_;
  float blinkInterval_;
  float blinkVar_;
  float idleInterval_;
  float idleVar_;
  float blinkWait_;
  float idleWait_;
  float baseWL_, baseWR_, baseHL_, baseHR_, baseRL_, baseRR_, baseSpace_;
  float wL_, wR_, hL_, hR_, rL_, rR_, space_;
  float wLT_, wRT_, hLT_, hRT_, rLT_, rRT_, spaceT_;
  float tiredL_, tiredR_, angryL_, angryR_, happyL_, happyR_;
  float tiredLT_, tiredRT_, angryLT_, angryRT_, happyLT_, happyRT_;
  float openL_, openR_, openLT_, openRT_;
  float cyclops_, cyclopsT_;
  float gazeX_, gazeY_, gazeXT_, gazeYT_;
  float gazeNx_, gazeNy_, gazeNxT_, gazeNyT_;
  float inertiaX_, inertiaY_, inertiaXT_, inertiaYT_;
  float blinkL_, blinkR_, blinkT_;
  int blinkPhase_;
  float laughT_, confusedT_, dizzyT_, startledT_;
  float confusedAsym_;
  float dizzyAngle_;
  float zzzPhase_;
  float timeSec_;
  uint32_t rng_;
  SweatDrop sweat_[3];
  EyeFrameState state_;
};

}  // namespace roboeyes
