/*
  EvaPulse TotoroBuddy — trio formation planners.
  Pure C++17, zero heap: target foot-X slots for parade, umbrella shelter,
  seed-dance circle, ball-pass relay, and cozy nap pile.
*/
#pragma once

#include "../app_types.h"

namespace totoro {

struct FormationTargets {
  float targetX[CHAR_COUNT];
  bool faceTowardCenter;
};

inline constexpr float kFormationScreenW = 320.0f;
inline constexpr float kFormationCenterX = 160.0f;

inline float formationHalfW(CharId id) {
  switch (id) {
    case CHAR_BIG: return 28.0f;
    case CHAR_CHU: return 20.0f;
    case CHAR_CHIBI: return 16.0f;
    default: return 18.0f;
  }
}

inline float clampFormationX(CharId id, float x) {
  const float halfW = formationHalfW(id);
  const float minX = halfW;
  const float maxX = kFormationScreenW - halfW;
  if (x < minX) return minX;
  if (x > maxX) return maxX;
  return x;
}

inline FormationTargets makeFormation(float bigX, float chuX, float chibiX,
                                      bool faceTowardCenter) {
  FormationTargets t{};
  t.targetX[CHAR_BIG] = clampFormationX(CHAR_BIG, bigX);
  t.targetX[CHAR_CHU] = clampFormationX(CHAR_CHU, chuX);
  t.targetX[CHAR_CHIBI] = clampFormationX(CHAR_CHIBI, chibiX);
  t.faceTowardCenter = faceTowardCenter;
  return t;
}

// Big leads; Chu follows 68px behind; Chibi trails 124px behind.
inline FormationTargets planParade(float leaderX, bool goingRight) {
  const float behind = goingRight ? -1.0f : 1.0f;
  return makeFormation(leaderX, leaderX + behind * 68.0f, leaderX + behind * 124.0f,
                       false);
}

// Chu & Chibi tuck closely to Big's left & right under the umbrella.
inline FormationTargets planUmbrellaShelter(float bigX) {
  return makeFormation(bigX, bigX - 24.0f, bigX + 22.0f, true);
}

// Symmetrical triangle centered on screen.
inline FormationTargets planSeedDanceCircle(float centerX) {
  return makeFormation(centerX, centerX - 52.0f, centerX + 52.0f, true);
}

// Chu left, Chibi right, Big watching from behind center.
inline FormationTargets planBallPassRelay() {
  return makeFormation(kFormationCenterX, 78.0f, 242.0f, true);
}

// Cozy close huddle.
inline FormationTargets planNapPile(float centerX) {
  return makeFormation(centerX, centerX - 26.0f, centerX + 24.0f, true);
}

}  // namespace totoro
