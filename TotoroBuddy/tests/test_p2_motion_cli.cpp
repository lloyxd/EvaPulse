/*
  P2 host regression: GestureDetector::reset timer carry-over, MotionEngine
  host IMU offline, and LineCollector overflow rejection.
*/
#include "app_types.h"
#include "cli/serial_console.h"
#include "motion/gesture_detector.h"
#include "motion/motion_task.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
    std::printf("  PASS  %s\n", name);
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

MotionState restState() {
  MotionState m{};
  m.total_accel_g = 1.0f;
  m.grav_z = 1.0f;
  m.lin_mag = 0.0f;
  m.jerk_g_per_s = 0.0f;
  return m;
}

MotionState freefallState() {
  MotionState m = restState();
  m.total_accel_g = 0.10f;
  m.grav_z = 0.10f;
  return m;
}

MotionState spinState() {
  MotionState m = restState();
  m.gz_dps = 240.0f;
  return m;
}

struct CliHits {
  int help = 0;
  int total = 0;
};

void cbHelp(void *ctx) {
  CliHits *h = static_cast<CliHits *>(ctx);
  ++h->help;
  ++h->total;
}

ConsoleCallbacks makeHelpCb(CliHits *hits) {
  ConsoleCallbacks cb{};
  cb.ctx = hits;
  cb.onHelp = &cbHelp;
  return cb;
}

// Mirror SerialConsole: only dispatch a completed line when it did not overflow.
bool feedLine(LineCollector &col, const char *text, const ConsoleCallbacks &cb,
              bool *overflowedOut) {
  bool completed = false;
  bool overflowed = false;
  for (const char *p = text; *p; ++p) {
    if (col.feed(*p)) {
      completed = true;
      overflowed = col.overflowed();
      if (!overflowed && col.length() > 0) {
        dispatchLine(col.line(), cb);
      }
      col.reset();
    }
  }
  if (col.feed('\n')) {
    completed = true;
    overflowed = col.overflowed();
    if (!overflowed && col.length() > 0) {
      dispatchLine(col.line(), cb);
    }
    col.reset();
  }
  if (overflowedOut) *overflowedOut = overflowed;
  return completed;
}

}  // namespace

int main() {
  std::printf("P2 motion + CLI hardening\n");

  {
    GestureDetector det;
    uint32_t now = 10000;
    const float dt = 0.005f;

    for (int i = 0; i < 8; ++i) {
      now += 5;
      det.update(freefallState(), dt, now);
    }
    check(det.lastGesture() != GESTURE_FREEFALL,
          "pre-reset freefall hold stays below 65 ms");

    for (int i = 0; i < 8; ++i) {
      now += 5;
      det.update(spinState(), dt, now);
    }
    check(det.lastGesture() != GESTURE_SPIN_CW &&
              det.lastGesture() != GESTURE_SPIN_CCW,
          "pre-reset spin hold stays below 70 ms");

    det.reset();
    check(det.lastGesture() == GESTURE_NONE, "reset clears last gesture");
    check(det.gestureSeq() == 0, "reset clears gesture sequence");
    check(det.gestureCount(GESTURE_FREEFALL) == 0, "reset clears freefall count");
    check(det.gestureCount(GESTURE_SPIN_CW) == 0, "reset clears spin count");

    // Jump the clock so a stale sample timestamp would inject a large dt.
    now += 30;
    for (int i = 0; i < 8; ++i) {
      now += 5;
      det.update(freefallState(), dt, now);
    }
    check(det.lastGesture() != GESTURE_FREEFALL,
          "reset + 40 ms freefall has no stale timer carry-over");
    check(det.gestureCount(GESTURE_FREEFALL) == 0,
          "reset freefall count stays zero before a fresh hold");

    for (int i = 0; i < 10; ++i) {
      now += 5;
      det.update(freefallState(), dt, now);
    }
    check(det.gestureCount(GESTURE_FREEFALL) == 1,
          "fresh freefall hold after reset still fires");

    det.reset();
    now += 30;
    for (int i = 0; i < 8; ++i) {
      now += 5;
      det.update(spinState(), dt, now);
    }
    check(det.lastGesture() != GESTURE_SPIN_CW &&
              det.lastGesture() != GESTURE_SPIN_CCW,
          "reset + 40 ms spin has no stale timer carry-over");
    check(det.gestureCount(GESTURE_SPIN_CW) == 0,
          "reset spin count stays zero before a fresh hold");

    for (int i = 0; i < 10; ++i) {
      now += 5;
      det.update(spinState(), dt, now);
    }
    check(det.gestureCount(GESTURE_SPIN_CW) == 1,
          "fresh spin hold after reset still fires");
  }

  {
    MotionEngine engine;
    check(engine.imuOnline() == false, "MotionEngine::imuOnline is false on host");
    engine.begin();
    check(engine.imuOnline() == false,
          "MotionEngine::imuOnline stays false after host begin");
  }

  {
    LineCollector col;
    CliHits hits;
    const ConsoleCallbacks cb = makeHelpCb(&hits);

    bool overflowed = true;
    feedLine(col, "help", cb, &overflowed);
    check(!overflowed, "LineCollector accepts a short valid line");
    check(hits.help == 1, "valid help line is dispatched");

    std::string atLimit = "help";
    atLimit.append(static_cast<size_t>(kConsoleLineCap - 1 - 4), ' ');
    check(atLimit.size() == static_cast<size_t>(kConsoleLineCap - 1),
          "constructed a line of length kConsoleLineCap - 1");
    overflowed = true;
    feedLine(col, atLimit.c_str(), cb, &overflowed);
    check(!overflowed, "LineCollector accepts a valid line of kConsoleLineCap - 1");
    check(hits.help == 2, "max-length valid help line is dispatched");

    std::string tooLong = "help";
    tooLong.append(static_cast<size_t>(kConsoleLineCap - 4), 'x');
    check(tooLong.size() > static_cast<size_t>(kConsoleLineCap - 1),
          "constructed a line longer than kConsoleLineCap - 1");
    const int helpBefore = hits.help;
    overflowed = false;
    feedLine(col, tooLong.c_str(), cb, &overflowed);
    check(overflowed, "LineCollector marks lines exceeding kConsoleLineCap - 1");
    check(hits.help == helpBefore,
          "overlong line is not dispatched as a truncated command");

    overflowed = true;
    feedLine(col, "help", cb, &overflowed);
    check(!overflowed, "LineCollector recovers after an overflowed line");
    check(hits.help == helpBefore + 1, "valid help still dispatches after overflow");

    // Direct collector inspection: 95 payload chars complete without overflow.
    col.reset();
    bool payloadOpen = true;
    for (uint8_t i = 0; i < static_cast<uint8_t>(kConsoleLineCap - 1); ++i) {
      if (col.feed('a')) payloadOpen = false;
    }
    check(payloadOpen, "payload chars do not complete the line");
    check(col.length() == static_cast<uint8_t>(kConsoleLineCap - 1),
          "collector stores kConsoleLineCap - 1 chars");
    check(!col.overflowed(), "exact-limit payload is not overflowed");
    check(col.feed('\n'), "newline completes an exact-limit line");
    check(!col.overflowed(), "exact-limit completed line is not overflowed");
    col.reset();

    for (uint8_t i = 0; i < static_cast<uint8_t>(kConsoleLineCap); ++i) {
      col.feed('b');
    }
    check(col.overflowed(), "kConsoleLineCap payload chars overflow");
    check(col.feed('\n'), "newline completes an overflowed line");
    check(col.overflowed(), "completed overflowed line stays overflowed until reset");
    col.reset();
    check(!col.overflowed() && col.length() == 0, "reset clears overflow state");
  }

  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  std::printf("test_p2_motion_cli: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
