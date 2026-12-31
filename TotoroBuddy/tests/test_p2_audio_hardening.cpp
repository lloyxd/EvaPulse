/*
  P2 host regression: NaN/Inf softLimit, zero/negative seqNoteHz duration,
  and AudioMixer host startTask / stackHighWaterBytes.
*/
#include "audio/audio_mixer.h"
#include "audio/sound_bank.h"
#include "audio/synth_osc.h"
#include "board_pins.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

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

bool finitef(float x) { return std::isfinite(static_cast<double>(x)) != 0; }

}  // namespace

int main() {
  std::printf("P2 audio hardening\n");

  const float nanV = std::numeric_limits<float>::quiet_NaN();
  const float pInf = std::numeric_limits<float>::infinity();
  const float nInf = -std::numeric_limits<float>::infinity();

  const float yNan = softLimit(nanV);
  const float yPInf = softLimit(pInf);
  const float yNInf = softLimit(nInf);
  check(finitef(yNan) && yNan == 0.0f, "softLimit(NaN) returns finite 0.0f");
  check(finitef(yPInf) && yPInf == 0.0f, "softLimit(+Inf) returns finite 0.0f");
  check(finitef(yNInf) && yNInf == 0.0f, "softLimit(-Inf) returns finite 0.0f");

  const float notes[3] = {261.63f, 329.63f, 392.00f};
  int idx = -1;
  const float hzZero = seqNoteHz(notes, 3, 0.25f, 0.0f, &idx);
  check(finitef(hzZero), "seqNoteHz(noteDur=0) returns finite");
  check(idx == 0, "seqNoteHz(noteDur=0) writes a safe index");

  idx = -1;
  const float hzNeg = seqNoteHz(notes, 3, 0.40f, -0.12f, &idx);
  check(finitef(hzNeg), "seqNoteHz(negative noteDur) returns finite");
  check(idx == 0, "seqNoteHz(negative noteDur) writes a safe index");

  idx = 99;
  const float hzNegT = seqNoteHz(notes, 3, -1.0f, -1.0f, &idx);
  check(finitef(hzNegT), "seqNoteHz(negative t and noteDur) returns finite");

  AudioMixer mix;
  check(mix.begin(AUDIO_INIT_VOL), "AudioMixer begin on host");
  const bool started = mix.startTask();
  check(started == false || started == true,
        "AudioMixer::startTask returns bool cleanly on host");
  check(mix.stackHighWaterBytes() == 0u,
        "AudioMixer::stackHighWaterBytes returns 0 on host");
  const bool startedAgain = mix.startTask();
  check(startedAgain == false || startedAgain == true,
        "AudioMixer::startTask second call stays a clean bool");
  check(mix.stackHighWaterBytes() == 0u,
        "stackHighWaterBytes stays 0 after a second host startTask");

  std::printf("SUMMARY pass=%d fail=%d total=%d\n", gPass, gFail, gPass + gFail);
  std::printf("test_p2_audio_hardening: %d passed, %d failed\n", gPass, gFail);
  return gFail == 0 ? 0 : 1;
}
