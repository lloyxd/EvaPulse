/*
  Host C++17 tests for TotoroBuddy Wave 4 audio FX:
  speaker EQ, character voice pitch, music-box melodies, and diagnostics.
*/
#include "app_types.h"
#include "audio/audio_diagnostics.h"
#include "audio/music_box.h"
#include "audio/speaker_eq.h"
#include "audio/synth_osc.h"
#include "audio/voice_profiles.h"
#include "board_pins.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using namespace totoro;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr uint32_t kSr = AUDIO_SAMPLE_HZ;

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s\n", name);
  }
}

void checkMsg(bool cond, const char *name, const char *detail) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("  FAIL  %s  (%s)\n", name, detail);
  }
}

bool finitef(float x) { return std::isfinite(static_cast<double>(x)) != 0; }

bool nearlyHz(float a, float b) { return std::fabs(a - b) < 1.0e-3f; }

float rmsOf(const std::vector<float> &s, size_t skip) {
  if (s.size() <= skip) return 0.0f;
  double acc = 0.0;
  const size_t n = s.size() - skip;
  for (size_t i = skip; i < s.size(); ++i) {
    acc += static_cast<double>(s[i]) * static_cast<double>(s[i]);
  }
  return static_cast<float>(std::sqrt(acc / static_cast<double>(n)));
}

std::vector<float> sineWave(float hz, float amp, size_t n) {
  std::vector<float> out(n);
  for (size_t i = 0; i < n; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kSr);
    out[i] = amp * std::sin(2.0f * kPi * hz * t);
  }
  return out;
}

std::vector<float> runEq(SmallSpeakerEq &eq, const std::vector<float> &in) {
  std::vector<float> out(in.size());
  for (size_t i = 0; i < in.size(); ++i) out[i] = eq.process(in[i]);
  return out;
}

void testSpeakerEq() {
  std::printf("CASE speaker_eq\n");

  SmallSpeakerEq eq;
  check(eq.enabled(), "EQ enabled after construct");
  check(nearlyHz(SmallSpeakerEq::kHighpassHz, 175.0f), "high-pass corner 175 Hz");
  check(nearlyHz(SmallSpeakerEq::kPresenceHz, 1200.0f), "presence shelf 1.2 kHz");
  check(SmallSpeakerEq::kPresenceBoost > 0.0f, "presence boost is positive");

  eq.reset(kSr);
  const size_t n = 8192;
  const size_t skip = 2048;

  std::vector<float> dc(n, 0.55f);
  std::vector<float> dcOut = runEq(eq, dc);
  float tailAbs = 0.0f;
  for (size_t i = n - 256; i < n; ++i) {
    const float a = std::fabs(dcOut[i]);
    if (a > tailAbs) tailAbs = a;
  }
  char detail[96];
  std::snprintf(detail, sizeof(detail), "tailAbs=%.5f", tailAbs);
  checkMsg(tailAbs < 0.02f, "DC blocking settles near zero", detail);
  check(finitef(dcOut.back()), "DC path stays finite");

  eq.reset(kSr);
  const std::vector<float> hz50 = sineWave(50.0f, 0.50f, n);
  const std::vector<float> out50 = runEq(eq, hz50);
  const float in50 = rmsOf(hz50, skip);
  const float rms50 = rmsOf(out50, skip);
  const float gain50 = (in50 > 1.0e-6f) ? (rms50 / in50) : 0.0f;
  std::snprintf(detail, sizeof(detail), "gain50=%.4f", gain50);
  checkMsg(gain50 < 0.45f, "50 Hz attenuation", detail);

  eq.reset(kSr);
  const std::vector<float> hz400 = sineWave(400.0f, 0.40f, n);
  const std::vector<float> out400 = runEq(eq, hz400);
  const float gain400 = rmsOf(out400, skip) / rmsOf(hz400, skip);

  eq.reset(kSr);
  const std::vector<float> hz1200 = sineWave(1200.0f, 0.40f, n);
  const std::vector<float> out1200 = runEq(eq, hz1200);
  const float gain1200 = rmsOf(out1200, skip) / rmsOf(hz1200, skip);
  std::snprintf(detail, sizeof(detail), "gain400=%.4f gain1200=%.4f", gain400, gain1200);
  checkMsg(gain1200 > 1.05f, "1.2 kHz presence boost above unity", detail);
  checkMsg(gain1200 > gain400 + 0.04f, "1.2 kHz louder than 400 Hz after EQ", detail);
  check(gain50 < gain400, "50 Hz more attenuated than 400 Hz");

  eq.reset(kSr);
  eq.setEnabled(false);
  check(!eq.enabled(), "disable clears enabled flag");
  bool bypassOk = true;
  const float probes[] = {0.0f, 0.25f, -0.40f, 1.5f, -2.0f, 9.0f, -9.0f};
  for (float x : probes) {
    float y = eq.process(x);
    float expect = x;
    if (expect > 8.0f) expect = 8.0f;
    if (expect < -8.0f) expect = -8.0f;
    if (std::fabs(y - expect) > 1.0e-6f) bypassOk = false;
  }
  check(bypassOk, "disable bypasses EQ (with input clamp)");

  const float nan = std::numeric_limits<float>::quiet_NaN();
  check(eq.process(nan) == 0.0f, "NaN input returns 0");

  eq.setEnabled(true);
  check(eq.enabled(), "re-enable EQ");
  eq.reset(0);
  check(finitef(eq.process(0.1f)), "reset(0) falls back to default sample rate");
}

void testVoiceProfiles() {
  std::printf("CASE voice_profiles\n");

  const CharacterVoiceProfile big = voiceProfileFor(CHAR_BIG);
  const CharacterVoiceProfile chu = voiceProfileFor(CHAR_CHU);
  const CharacterVoiceProfile chibi = voiceProfileFor(CHAR_CHIBI);
  const CharacterVoiceProfile fallback = voiceProfileFor(static_cast<CharId>(9));

  check(big.baseHz < chu.baseHz && chu.baseHz < chibi.baseHz, "Big < Chu < Chibi pitch");
  check(nearlyHz(big.baseHz, 146.83f), "Big is D3");
  check(nearlyHz(chu.baseHz, 392.00f), "Chu is G4");
  check(nearlyHz(chibi.baseHz, 1174.66f), "Chibi is D6");
  check(big.attackSec > chu.attackSec && chu.attackSec > chibi.attackSec,
        "attack shortens from Big to Chibi");
  check(big.decaySec > chu.decaySec && chu.decaySec > chibi.decaySec,
        "decay shortens from Big to Chibi");
  check(chu.breathMix > big.breathMix && big.breathMix > chibi.breathMix,
        "Chu is the breathiest voice");
  check(nearlyHz(fallback.baseHz, chu.baseHz), "unknown CharId falls back to Chu");
  check(big.harmonic2 > 0.0f && chu.harmonic3 > 0.0f && chibi.harmonic2 > 0.0f,
        "harmonic weights are positive");
}

void testMusicBox() {
  std::printf("CASE music_box\n");

  check(MELODY_COUNT == 6, "NONE + 5 melodies + COUNT");
  MusicBoxSequencer box;
  check(!box.isPlaying() && box.currentMelody() == MELODY_NONE, "idle after construct");
  check(box.nextSample() == 0.0f, "idle sample is silence");

  box.start(MELODY_NONE);
  check(!box.isPlaying(), "start NONE stays stopped");
  box.start(MELODY_COUNT);
  check(!box.isPlaying(), "start COUNT stays stopped");

  const MelodyId ids[] = {MELODY_BOOT_MEADOW, MELODY_SEED_RITUAL, MELODY_RAIN_LULLABY,
                          MELODY_TRIO_PARADE, MELODY_CELEBRATION};
  const char *names[] = {"BOOT_MEADOW", "SEED_RITUAL", "RAIN_LULLABY", "TRIO_PARADE",
                         "CELEBRATION"};

  for (int m = 0; m < 5; ++m) {
    box.reset(kSr);
    box.start(ids[m], 0.50f);
    check(box.isPlaying() && box.currentMelody() == ids[m], names[m]);

    bool allFinite = true;
    bool allBounded = true;
    bool anyNonZero = false;
    uint32_t samples = 0;
    const uint32_t cap = kSr * 12u;
    while (box.isPlaying() && samples < cap) {
      const float s = box.nextSample();
      if (!finitef(s)) allFinite = false;
      if (s < -1.0001f || s > 1.0001f) allBounded = false;
      if (std::fabs(s) > 1.0e-5f) anyNonZero = true;
      ++samples;
    }

    char detail[128];
    std::snprintf(detail, sizeof(detail), "%s samples=%u playing=%d", names[m],
                  static_cast<unsigned>(samples), box.isPlaying() ? 1 : 0);
    checkMsg(allFinite, "melody samples finite", detail);
    checkMsg(allBounded, "melody samples bounded to [-1,1]", detail);
    checkMsg(anyNonZero, "melody produces non-zero audio", detail);
    checkMsg(!box.isPlaying(), "melody auto-stops cleanly", detail);
    check(box.currentMelody() == MELODY_NONE, "stopped melody reports NONE");
    check(box.nextSample() == 0.0f, "post-stop sample is silence");
    check(samples > kSr / 2u, "melody lasts a musically useful duration");
  }

  box.reset(kSr);
  box.start(MELODY_BOOT_MEADOW, -1.0f);
  check(box.isPlaying(), "non-positive gain falls back and still starts");
  box.stop();
  check(!box.isPlaying() && box.nextSample() == 0.0f, "explicit stop silences output");
}

void testAudioDiagnostics() {
  std::printf("CASE audio_diagnostics\n");

  AudioSignalStats empty = AudioDiagnostics::analyzeBlock(nullptr, 16);
  check(empty.samples == 0 && empty.rms == 0.0f && empty.peak == 0.0f, "null block is zero");
  float dummy = 0.2f;
  empty = AudioDiagnostics::analyzeBlock(&dummy, 0);
  check(empty.samples == 0, "zero-length block is zero");

  const size_t n = 2205;
  std::vector<float> sine = sineWave(1000.0f, 0.50f, n);
  AudioSignalStats st = AudioDiagnostics::analyzeBlock(sine.data(), sine.size());
  const float expectRms = 0.50f / std::sqrt(2.0f);
  char detail[128];
  std::snprintf(detail, sizeof(detail), "rms=%.5f expect=%.5f peak=%.5f dc=%.5f zcr=%.5f",
                st.rms, expectRms, st.peak, st.dcOffset, st.zeroCrossRate);
  checkMsg(std::fabs(st.rms - expectRms) < 0.01f, "RMS accuracy on 1 kHz sine", detail);
  checkMsg(std::fabs(st.peak - 0.50f) < 0.01f, "peak accuracy on 1 kHz sine", detail);
  checkMsg(std::fabs(st.dcOffset) < 0.01f, "DC accuracy on 1 kHz sine", detail);
  const float expectZcr = 2.0f * 1000.0f / static_cast<float>(kSr);
  checkMsg(std::fabs(st.zeroCrossRate - expectZcr) < 0.02f, "ZCR accuracy on 1 kHz sine",
           detail);
  check(st.samples == static_cast<uint32_t>(n), "sample count recorded");
  check(st.clipCount == 0, "0.5 peak sine does not clip");

  std::vector<float> biased(n, 0.25f);
  st = AudioDiagnostics::analyzeBlock(biased.data(), biased.size());
  check(std::fabs(st.dcOffset - 0.25f) < 1.0e-5f, "DC of constant 0.25");
  check(std::fabs(st.rms - 0.25f) < 1.0e-5f, "RMS of constant 0.25");
  check(std::fabs(st.peak - 0.25f) < 1.0e-5f, "peak of constant 0.25");
  check(st.zeroCrossRate == 0.0f, "constant signal has zero ZCR");

  std::vector<float> clipped = {0.1f, 0.995f, -0.999f, 0.2f, 1.2f};
  st = AudioDiagnostics::analyzeBlock(clipped.data(), clipped.size(), 0.99f);
  check(st.clipCount == 3, "clip counter sees |x| >= clipAbs");
  check(std::fabs(st.peak - 1.2f) < 1.0e-6f, "peak tracks the largest abs sample");

  std::vector<float> withNan = {0.1f, std::numeric_limits<float>::quiet_NaN(), -0.1f};
  st = AudioDiagnostics::analyzeBlock(withNan.data(), withNan.size());
  check(finitef(st.rms) && finitef(st.dcOffset), "NaN samples treated as zero");

  AudioDiagnostics diag;
  diag.reset(kSr);
  st = diag.analyze(sine.data(), sine.size());
  check(std::fabs(diag.lastStats().rms - st.rms) < 1.0e-6f, "analyze stores lastStats");

  check(nearlyHz(AudioDiagnostics::kC5Hz, 523.25f), "cadence C5");
  check(nearlyHz(AudioDiagnostics::kE5Hz, 659.25f), "cadence E5");
  check(nearlyHz(AudioDiagnostics::kG5Hz, 783.99f), "cadence G5");
  check(nearlyHz(AudioDiagnostics::kC6Hz, 1046.50f), "cadence C6");

  diag.startSpeakerCheck(0.42f);
  check(diag.cadencePlaying() && diag.isSpeakerCheckPlaying(), "speaker check starts");

  std::vector<float> cadence;
  cadence.reserve(kSr);
  uint32_t guard = 0;
  while (diag.cadencePlaying() && guard < kSr) {
    cadence.push_back(diag.nextCadenceSample());
    ++guard;
  }
  check(!diag.cadencePlaying(), "4-tone cadence auto-stops");
  check(diag.nextCadenceSample() == 0.0f, "post-cadence sample is silence");

  const uint32_t toneN = (180u * kSr + 500u) / 1000u;
  const uint32_t gapN = (40u * kSr + 500u) / 1000u;
  const uint32_t expectLen = 4u * toneN + 4u * gapN;
  std::snprintf(detail, sizeof(detail), "got=%u expect=%u",
                static_cast<unsigned>(cadence.size()), static_cast<unsigned>(expectLen));
  checkMsg(cadence.size() + 2 >= expectLen && cadence.size() <= expectLen + 2,
           "cadence length matches 4x180ms tones + trailing 40ms gaps", detail);

  auto windowRmsAt = [&](uint32_t start, uint32_t count) {
    double acc = 0.0;
    uint32_t used = 0;
    for (uint32_t i = 0; i < count && start + i < cadence.size(); ++i) {
      const float v = cadence[start + i];
      acc += static_cast<double>(v) * static_cast<double>(v);
      ++used;
    }
    return used ? static_cast<float>(std::sqrt(acc / used)) : 0.0f;
  };

  int toneBursts = 0;
  bool finiteCadence = true;
  bool boundedCadence = true;
  float peakCadence = 0.0f;
  for (float s : cadence) {
    if (!finitef(s)) finiteCadence = false;
    if (s < -1.0001f || s > 1.0001f) boundedCadence = false;
    const float a = std::fabs(s);
    if (a > peakCadence) peakCadence = a;
  }
  for (uint32_t t = 0; t < 4u; ++t) {
    const uint32_t toneStart = t * (toneN + gapN);
    const float toneWin = windowRmsAt(toneStart + toneN / 4u, toneN / 2u);
    const float gapWin = windowRmsAt(toneStart + toneN + gapN / 4u, gapN / 2u);
    if (toneWin > 0.08f && gapWin < 0.02f) ++toneBursts;
  }
  std::snprintf(detail, sizeof(detail), "bursts=%d peak=%.3f n=%u", toneBursts, peakCadence,
                static_cast<unsigned>(cadence.size()));
  check(finiteCadence, "cadence samples finite");
  check(boundedCadence, "cadence samples bounded");
  checkMsg(toneBursts == 4, "4-tone cadence produces four bursts", detail);
  check(peakCadence > 0.15f && peakCadence <= 0.50f, "cadence peak near requested gain");

  const float toneRms = windowRmsAt(toneN / 4u, toneN / 2u);
  const float gapRms = windowRmsAt(toneN + gapN / 4u, gapN / 2u);
  std::snprintf(detail, sizeof(detail), "toneRms=%.4f gapRms=%.4f", toneRms, gapRms);
  checkMsg(toneRms > 0.10f && gapRms < 0.01f, "tone energy then silent gap", detail);

  diag.startCadence(0.30f, kSr);
  check(diag.cadencePlaying(), "startCadence works");
  diag.stopCadence();
  check(!diag.cadencePlaying() && diag.nextCadenceSample() == 0.0f, "stopCadence silences");
}

}  // namespace

int main() {
  std::printf("TotoroBuddy speaker EQ / voices / music box / diagnostics tests\n");
  testSpeakerEq();
  testVoiceProfiles();
  testMusicBox();
  testAudioDiagnostics();
  std::printf("\n==== SUMMARY  pass=%d  fail=%d  total=%d ====\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
