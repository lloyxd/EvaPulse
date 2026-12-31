/*
  Host C++17 tests for TotoroBuddy synth DSP, 19 procedural SFX, and the
  4-voice AudioMixer. Compiles with g++ against TotoroBuddy headers only.
*/
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "app_types.h"
#include "audio/audio_mixer.h"
#include "audio/sound_bank.h"
#include "audio/synth_osc.h"
#include "board_pins.h"

using namespace totoro;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr uint32_t kSr = AUDIO_SAMPLE_HZ;
constexpr float kMaxSfxSec = 1.5f;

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

void checkMsg(bool cond, const char *name, const char *detail) {
  if (cond) {
    ++gPass;
    std::printf("  PASS  %s\n", name);
  } else {
    ++gFail;
    std::printf("  FAIL  %s  (%s)\n", name, detail);
  }
}

bool finitef(float x) {
  return std::isfinite(static_cast<double>(x)) != 0;
}

float rmsOf(const std::vector<float> &s) {
  if (s.empty()) return 0.0f;
  double acc = 0.0;
  for (float v : s) acc += static_cast<double>(v) * static_cast<double>(v);
  return static_cast<float>(std::sqrt(acc / static_cast<double>(s.size())));
}

float peakOf(const std::vector<float> &s) {
  float p = 0.0f;
  for (float v : s) {
    const float a = dspAbs(v);
    if (a > p) p = a;
  }
  return p;
}

float zcrOf(const std::vector<float> &s) {
  if (s.size() < 2) return 0.0f;
  int crossings = 0;
  for (size_t i = 1; i < s.size(); ++i) {
    const bool aNeg = s[i - 1] < 0.0f;
    const bool bNeg = s[i] < 0.0f;
    if (aNeg != bNeg) ++crossings;
  }
  return static_cast<float>(crossings) / static_cast<float>(s.size() - 1);
}

float corrOf(const std::vector<float> &a, const std::vector<float> &b) {
  const size_t n = a.size() < b.size() ? a.size() : b.size();
  if (n < 8) return 0.0f;
  double sa = 0.0, sb = 0.0, saa = 0.0, sbb = 0.0, sab = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double x = a[i];
    const double y = b[i];
    sa += x;
    sb += y;
    saa += x * x;
    sbb += y * y;
    sab += x * y;
  }
  const double nn = static_cast<double>(n);
  const double cov = sab - (sa * sb) / nn;
  const double va = saa - (sa * sa) / nn;
  const double vb = sbb - (sb * sb) / nn;
  if (va <= 1.0e-18 || vb <= 1.0e-18) return 0.0f;
  return static_cast<float>(cov / std::sqrt(va * vb));
}

struct RenderedSfx {
  SfxId id;
  std::vector<float> samples;
  float rms;
  float peak;
  float zcr;
  uint32_t samplesUntilIdle;
  bool terminated;
  bool finite;
};

RenderedSfx renderSfx(SfxId id) {
  RenderedSfx out{};
  out.id = id;
  out.finite = true;
  out.terminated = false;
  out.samplesUntilIdle = 0;

  VoiceState v{};
  startVoice(v, id, 1.0f, kSr);

  const uint32_t maxN = static_cast<uint32_t>(kMaxSfxSec * static_cast<float>(kSr) + 0.5f);
  out.samples.reserve(maxN);

  for (uint32_t i = 0; i < maxN; ++i) {
    if (!v.active) {
      out.terminated = true;
      out.samplesUntilIdle = i;
      break;
    }
    const float s = renderVoiceSample(v);
    if (!finitef(s)) out.finite = false;
    out.samples.push_back(s);
  }
  if (!v.active && !out.terminated) {
    out.terminated = true;
    out.samplesUntilIdle = static_cast<uint32_t>(out.samples.size());
  }
  if (v.active) {
    out.terminated = false;
    out.samplesUntilIdle = maxN;
  }

  out.rms = rmsOf(out.samples);
  out.peak = peakOf(out.samples);
  out.zcr = zcrOf(out.samples);
  return out;
}

void testFastSin() {
  std::printf("\n[1] fastSin accuracy and wraparound continuity\n");

  float maxErr = 0.0f;
  float worstX = 0.0f;
  const int kSteps = 4096;
  for (int i = 0; i <= kSteps; ++i) {
    const float x = static_cast<float>(i) / static_cast<float>(kSteps);
    const float got = fastSin(x);
    const float ref = std::sin(kTwoPi * x);
    const float err = dspAbs(got - ref);
    if (err > maxErr) {
      maxErr = err;
      worstX = x;
    }
  }

  char buf[128];
  std::snprintf(buf, sizeof(buf), "maxErr=%.6f at x=%.5f (limit 0.005)", maxErr, worstX);
  checkMsg(maxErr < 0.005f, "fastSin max error vs std::sin(2*pi*x) < 0.005 on [0,1]", buf);

  const float s0 = fastSin(0.0f);
  const float s1 = fastSin(1.0f);
  const float sNear0 = fastSin(0.0001f);
  const float sNear1 = fastSin(0.9999f);
  const float sWrapNeg = fastSin(-0.0001f);
  const float sWrapHi = fastSin(1.0001f);
  const float sTwo = fastSin(2.0f);

  std::snprintf(buf, sizeof(buf), "|fastSin(0)-fastSin(1)|=%.6g", dspAbs(s0 - s1));
  checkMsg(dspAbs(s0 - s1) < 1.0e-5f, "fastSin wrap: phase 0 equals phase 1", buf);

  std::snprintf(buf, sizeof(buf), "near-wrap delta=%.6g", dspAbs(sNear0 - sNear1));
  checkMsg(dspAbs(sNear0 - sNear1) < 0.005f, "fastSin continuous across 0.9999 -> 0.0001", buf);

  std::snprintf(buf, sizeof(buf), "neg wrap vs 0.9999 delta=%.6g", dspAbs(sWrapNeg - sNear1));
  checkMsg(dspAbs(sWrapNeg - fastSin(0.9999f)) < 0.005f,
           "fastSin continuous for negative phase wrap", buf);

  std::snprintf(buf, sizeof(buf), "1.0001 vs 0.0001 delta=%.6g", dspAbs(sWrapHi - sNear0));
  checkMsg(dspAbs(sWrapHi - sNear0) < 0.005f, "fastSin continuous for phase just above 1", buf);

  check(dspAbs(sTwo - s0) < 1.0e-5f, "fastSin period-2 equals phase 0");

  check(dspAbs(fastSin(0.25f) - 1.0f) < 0.005f, "fastSin(0.25) ~= +1");
  check(dspAbs(fastSin(0.50f) - 0.0f) < 0.005f, "fastSin(0.50) ~= 0");
  check(dspAbs(fastSin(0.75f) + 1.0f) < 0.005f, "fastSin(0.75) ~= -1");

  float maxJump = 0.0f;
  float prev = fastSin(0.0f);
  for (int i = 1; i <= 2048; ++i) {
    const float x = static_cast<float>(i) / 2048.0f;
    const float y = fastSin(x);
    const float jump = dspAbs(y - prev);
    if (jump > maxJump) maxJump = jump;
    prev = y;
  }
  const float wrapJump = dspAbs(fastSin(0.0f) - prev);
  if (wrapJump > maxJump) maxJump = wrapJump;
  std::snprintf(buf, sizeof(buf), "max adjacent jump=%.6f", maxJump);
  checkMsg(maxJump < 0.03f, "fastSin sample-to-sample continuity including wrap", buf);
}

void testSoftLimit() {
  std::printf("\n[2] softLimit monotonicity, symmetry, and bound\n");

  bool mono = true;
  float prev = softLimit(-100.0f);
  const int kSteps = 20000;
  for (int i = 1; i <= kSteps; ++i) {
    const float x = -100.0f + 200.0f * (static_cast<float>(i) / static_cast<float>(kSteps));
    const float y = softLimit(x);
    if (y + 1.0e-6f < prev) {
      mono = false;
      break;
    }
    prev = y;
  }
  check(mono, "softLimit is monotonic non-decreasing on [-100, 100]");

  bool symmetric = true;
  float maxAsym = 0.0f;
  for (int i = 0; i <= 4000; ++i) {
    const float x = 100.0f * (static_cast<float>(i) / 4000.0f);
    const float a = softLimit(x);
    const float b = softLimit(-x);
    const float d = dspAbs(a + b);
    if (d > maxAsym) maxAsym = d;
    if (d > 1.0e-6f) symmetric = false;
  }
  char buf[96];
  std::snprintf(buf, sizeof(buf), "max |f(x)+f(-x)|=%.6g", maxAsym);
  checkMsg(symmetric, "softLimit symmetry: softLimit(-x) == -softLimit(x)", buf);

  bool bounded = true;
  float maxAbs = 0.0f;
  const float probes[] = {-100.0f, -10.0f, -1.5f, -1.0f, -0.5f, 0.0f,
                          0.5f,    1.0f,   1.5f,  10.0f,  100.0f};
  for (float x : probes) {
    const float y = softLimit(x);
    const float a = dspAbs(y);
    if (a > maxAbs) maxAbs = a;
    if (a > 0.96f) bounded = false;
  }
  for (int i = 0; i <= 2000; ++i) {
    const float x = -100.0f + 0.1f * static_cast<float>(i);
    const float a = dspAbs(softLimit(x));
    if (a > maxAbs) maxAbs = a;
    if (a > 0.96f) bounded = false;
  }
  std::snprintf(buf, sizeof(buf), "max |softLimit|=%.6f (limit 0.96)", maxAbs);
  checkMsg(bounded, "softLimit bound |y| <= 0.96 including x = +/-100", buf);

  check(dspAbs(softLimit(0.0f)) < 1.0e-7f, "softLimit(0) == 0");
  check(softLimit(100.0f) > 0.0f && softLimit(-100.0f) < 0.0f,
        "softLimit preserves sign of large inputs");
}

void testAllSfx() {
  std::printf("\n[3] All 19 SFX: duration, finite samples, RMS, termination, distinction\n");

  check(static_cast<int>(SFX_LAND_THUD) - static_cast<int>(SFX_BOOT_CHIME) + 1 == 19,
        "SFX enum span BOOT_CHIME..LAND_THUD is 19 ids");

  RenderedSfx rendered[19];
  int idx = 0;
  for (int id = static_cast<int>(SFX_BOOT_CHIME); id <= static_cast<int>(SFX_LAND_THUD); ++id) {
    const SfxId sid = static_cast<SfxId>(id);
    rendered[idx] = renderSfx(sid);

    char name[160];
    char detail[192];
    const RenderedSfx &r = rendered[idx];

    std::snprintf(name, sizeof(name), "%s finite samples (no NaN/Inf)", sfxName(sid));
    check(r.finite, name);

    std::snprintf(name, sizeof(name), "%s non-zero RMS energy (audible)", sfxName(sid));
    std::snprintf(detail, sizeof(detail), "rms=%.5f peak=%.5f n=%zu", r.rms, r.peak, r.samples.size());
    checkMsg(r.rms > 0.01f && r.peak > 0.04f, name, detail);

    const float dur = sfxDurationSec(sid);
    const uint32_t minBody = static_cast<uint32_t>(dur * static_cast<float>(kSr) * 0.90f);
    std::snprintf(name, sizeof(name), "%s renders full duration", sfxName(sid));
    std::snprintf(detail, sizeof(detail), "samples=%zu minBody=%u dur=%.3fs",
                  r.samples.size(), minBody, dur);
    checkMsg(r.samples.size() >= minBody, name, detail);

    std::snprintf(name, sizeof(name), "%s terminates (active==false) within 1.5s", sfxName(sid));
    std::snprintf(detail, sizeof(detail), "idleAt=%u samples (%.3fs) terminated=%d",
                  r.samplesUntilIdle,
                  static_cast<float>(r.samplesUntilIdle) / static_cast<float>(kSr),
                  r.terminated ? 1 : 0);
    checkMsg(r.terminated && r.samplesUntilIdle <= static_cast<uint32_t>(kMaxSfxSec * kSr),
             name, detail);

    std::printf("         %s  rms=%.4f  peak=%.4f  zcr=%.4f  dur=%.3fs  n=%zu\n",
                sfxName(sid), r.rms, r.peak, r.zcr,
                static_cast<float>(r.samples.size()) / static_cast<float>(kSr),
                r.samples.size());
    ++idx;
  }

  const RenderedSfx *whooshL = nullptr;
  const RenderedSfx *whooshR = nullptr;
  const RenderedSfx *roar = nullptr;
  const RenderedSfx *chibi = nullptr;
  for (int i = 0; i < 19; ++i) {
    if (rendered[i].id == SFX_TILT_WHOOSH_L) whooshL = &rendered[i];
    if (rendered[i].id == SFX_TILT_WHOOSH_R) whooshR = &rendered[i];
    if (rendered[i].id == SFX_BIG_ROAR_LAUGH) roar = &rendered[i];
    if (rendered[i].id == SFX_CHIBI_SQUEAK) chibi = &rendered[i];
  }

  check(whooshL && whooshR && roar && chibi, "located distinction-check SFX renders");

  if (whooshL && whooshR) {
    const float c = corrOf(whooshL->samples, whooshR->samples);
    const float zcrDelta = dspAbs(whooshL->zcr - whooshR->zcr);
    const float rmsDelta = dspAbs(whooshL->rms - whooshR->rms);
    char detail[192];
    std::snprintf(detail, sizeof(detail),
                  "corr=%.4f zcrL=%.4f zcrR=%.4f rmsL=%.4f rmsR=%.4f",
                  c, whooshL->zcr, whooshR->zcr, whooshL->rms, whooshR->rms);
    checkMsg(c < 0.85f && (zcrDelta > 0.01f || rmsDelta > 0.005f),
             "SFX_TILT_WHOOSH_L vs SFX_TILT_WHOOSH_R are spectrally/RMS distinct",
             detail);

    auto halfZcr = [](const std::vector<float> &s, bool first) {
      if (s.size() < 16) return 0.0f;
      const size_t mid = s.size() / 2;
      std::vector<float> part;
      if (first) part.assign(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(mid));
      else part.assign(s.begin() + static_cast<std::ptrdiff_t>(mid), s.end());
      return zcrOf(part);
    };
    const float lFirst = halfZcr(whooshL->samples, true);
    const float lSecond = halfZcr(whooshL->samples, false);
    const float rFirst = halfZcr(whooshR->samples, true);
    const float rSecond = halfZcr(whooshR->samples, false);
    std::snprintf(detail, sizeof(detail),
                  "L zcr %.4f->%.4f  R zcr %.4f->%.4f", lFirst, lSecond, rFirst, rSecond);
    checkMsg((lFirst - lSecond) > 0.005f && (rSecond - rFirst) > 0.005f,
             "whoosh L darkens (ZCR falls) while whoosh R brightens (ZCR rises)",
             detail);
  }

  if (roar && chibi) {
    char detail[160];
    std::snprintf(detail, sizeof(detail), "zcrChibi=%.4f zcrRoar=%.4f rmsChibi=%.4f rmsRoar=%.4f",
                  chibi->zcr, roar->zcr, chibi->rms, roar->rms);
    checkMsg(chibi->zcr > roar->zcr,
             "ZCR(SFX_CHIBI_SQUEAK) > ZCR(SFX_BIG_ROAR_LAUGH)", detail);
    const float c = corrOf(roar->samples, chibi->samples);
    std::snprintf(detail, sizeof(detail), "corr=%.4f", c);
    checkMsg(c < 0.50f, "SFX_BIG_ROAR_LAUGH vs SFX_CHIBI_SQUEAK waveforms are distinct", detail);
  }

  int distinctPairs = 0;
  int compared = 0;
  for (int i = 0; i < 19; ++i) {
    for (int j = i + 1; j < 19; ++j) {
      ++compared;
      const float c = dspAbs(corrOf(rendered[i].samples, rendered[j].samples));
      const bool rmsDiff = dspAbs(rendered[i].rms - rendered[j].rms) > 0.002f;
      const bool zcrDiff = dspAbs(rendered[i].zcr - rendered[j].zcr) > 0.004f;
      if (c < 0.92f || rmsDiff || zcrDiff) ++distinctPairs;
    }
  }
  char detail[96];
  std::snprintf(detail, sizeof(detail), "%d/%d pairs distinct", distinctPairs, compared);
  checkMsg(distinctPairs == compared, "all 19 SFX are pairwise distinct by corr/RMS/ZCR", detail);
}

void renderUntilIdle(AudioMixer &mix, int maxBlocks) {
  int16_t block[AudioMixer::kBlockFrames * 2u];
  for (int i = 0; i < maxBlocks; ++i) {
    mix.renderBlock(block, AudioMixer::kBlockFrames);
    if (mix.activeVoiceCount() == 0) break;
  }
}

void testMixerPolyphony() {
  std::printf("\n[4] AudioMixer polyphony, voice stealing, PCM bounds, stereo parity\n");

  AudioMixer mix;
  check(mix.begin(100), "AudioMixer begin() succeeds on host stub");
  mix.setVolumePercent(100);

  const SfxId five[5] = {
      SFX_BOOT_CHIME, SFX_SHAKE_EARTHQUAKE, SFX_TRIO_OCARINA, SFX_BIG_ROAR_LAUGH, SFX_COZY_PURR};
  int accepted = 0;
  for (SfxId id : five) {
    if (mix.play(id, 1.0f)) ++accepted;
  }
  check(accepted == 5, "five distinct SFX accepted by play() queue");

  int16_t block[AudioMixer::kBlockFrames * 2u];
  std::memset(block, 0, sizeof(block));
  mix.renderBlock(block, AudioMixer::kBlockFrames);

  const int voices = mix.activeVoiceCount();
  char detail[96];
  std::snprintf(detail, sizeof(detail), "activeVoiceCount=%d", voices);
  checkMsg(voices <= AudioMixer::kVoices, "polyphony bounded at <= 4 voices after 5 plays", detail);
  checkMsg(voices == 4, "voice stealing keeps exactly 4 active voices", detail);

  bool inRange = true;
  bool stereo = true;
  int16_t minS = 32767;
  int16_t maxS = -32767;
  bool anyNonZero = false;
  for (size_t f = 0; f < AudioMixer::kBlockFrames; ++f) {
    const int16_t L = block[f * 2u];
    const int16_t R = block[f * 2u + 1u];
    if (L != R) stereo = false;
    const int32_t l32 = static_cast<int32_t>(L);
    const int32_t r32 = static_cast<int32_t>(R);
    if (l32 < -32767 || l32 > 32767 || r32 < -32767 || r32 > 32767) inRange = false;
    if (L < minS) minS = L;
    if (L > maxS) maxS = L;
    if (L != 0) anyNonZero = true;
  }

  // Continue rendering the rest of the overlapping duration and keep checking bounds.
  const int extraBlocks = static_cast<int>((1.2f * static_cast<float>(kSr)) / AudioMixer::kBlockFrames);
  for (int b = 0; b < extraBlocks; ++b) {
    mix.renderBlock(block, AudioMixer::kBlockFrames);
    if (mix.activeVoiceCount() > AudioMixer::kVoices) {
      check(false, "active voices never exceed 4 during overlap render");
    }
    for (size_t f = 0; f < AudioMixer::kBlockFrames; ++f) {
      const int16_t L = block[f * 2u];
      const int16_t R = block[f * 2u + 1u];
      if (L != R) stereo = false;
      const int32_t l32 = static_cast<int32_t>(L);
      const int32_t r32 = static_cast<int32_t>(R);
      if (l32 < -32767 || l32 > 32767 || r32 < -32767 || r32 > 32767) inRange = false;
      if (L < minS) minS = L;
      if (L > maxS) maxS = L;
      if (L != 0) anyNonZero = true;
    }
  }

  std::snprintf(detail, sizeof(detail), "pcm min=%d max=%d", static_cast<int>(minS),
                static_cast<int>(maxS));
  checkMsg(inRange, "mixed PCM never overflows int16 [-32767, 32767]", detail);
  check(stereo, "stereo L==R parity on every mixed frame");
  check(anyNonZero, "polyphonic mix produces non-zero speaker PCM");
  check(mix.activeVoiceCount() <= AudioMixer::kVoices, "voices remain <= 4 after overlap render");
}

void testDupGuard() {
  std::printf("\n[5] AudioMixer duplicate-spam guard (45 ms)\n");

  AudioMixer mix;
  check(mix.begin(100), "dup-guard mixer begin()");

  const bool first = mix.play(SFX_TAP_BOING, 1.0f);
  const bool second = mix.play(SFX_TAP_BOING, 1.0f);
  check(first, "first SFX_TAP_BOING trigger accepted");
  check(!second, "immediate duplicate SFX_TAP_BOING rejected within 45 ms");
  check(mix.totalTriggered() == 1u, "duplicate spam does not increment trigger count");

  const bool other = mix.play(SFX_RAIN_DROP, 1.0f);
  check(other, "different SFX is not blocked by another id's dup guard");

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const bool third = mix.play(SFX_TAP_BOING, 1.0f);
  check(third, "same SFX accepted again after 45 ms guard window");
}

void testVolumeRampAndMute() {
  std::printf("\n[6] AudioMixer smooth volume ramp and mute to exact silence\n");

  AudioMixer mix;
  check(mix.begin(100), "volume-ramp mixer begin(100)");
  mix.setVolumePercent(100);
  check(mix.play(SFX_COZY_PURR, 1.0f), "play long SFX for volume ramp observation");

  int16_t block[AudioMixer::kBlockFrames * 2u];
  // Settle a few blocks at full volume so the voice is in its body.
  for (int i = 0; i < 8; ++i) mix.renderBlock(block, AudioMixer::kBlockFrames);

  int16_t lastFull = block[(AudioMixer::kBlockFrames - 1u) * 2u];
  mix.setVolumePercent(0);

  const int rampBlocks = 8;  // 8*256/22050 ~= 93 ms, well past the 12 ms ramp
  int16_t prev = lastFull;
  int32_t maxStep = 0;
  bool sawClick = false;
  bool reachedZero = false;
  int zeroRun = 0;
  int samplesAfterZeroCmd = 0;

  for (int b = 0; b < rampBlocks; ++b) {
    mix.renderBlock(block, AudioMixer::kBlockFrames);
    for (size_t f = 0; f < AudioMixer::kBlockFrames; ++f) {
      const int16_t s = block[f * 2u];
      const int32_t step = static_cast<int32_t>(s) - static_cast<int32_t>(prev);
      const int32_t absStep = step < 0 ? -step : step;
      if (absStep > maxStep) maxStep = absStep;
      // A full-scale click would slam from loud PCM to 0 in one sample.
      if (samplesAfterZeroCmd < 8 && dspAbs(static_cast<float>(prev)) > 4000.0f && s == 0) {
        sawClick = true;
      }
      if (s == 0) {
        ++zeroRun;
        if (zeroRun >= 64) reachedZero = true;
      } else {
        zeroRun = 0;
      }
      prev = s;
      ++samplesAfterZeroCmd;
    }
  }

  char detail[128];
  std::snprintf(detail, sizeof(detail), "max consecutive PCM step=%d", static_cast<int>(maxStep));
  checkMsg(!sawClick, "volume 100 -> 0 has no single-sample full-scale click to silence", detail);
  checkMsg(maxStep < 20000, "volume ramp sample steps stay well below full-scale slam", detail);

  // Keep rendering until the 12 ms ramp plus a little margin must have finished.
  for (int b = 0; b < 4; ++b) mix.renderBlock(block, AudioMixer::kBlockFrames);
  bool allZero = true;
  int16_t leftover = 0;
  for (size_t i = 0; i < AudioMixer::kBlockFrames * 2u; ++i) {
    if (block[i] != 0) {
      allZero = false;
      leftover = block[i];
      break;
    }
  }
  std::snprintf(detail, sizeof(detail), "leftover=%d reachedZero=%d", static_cast<int>(leftover),
                reachedZero ? 1 : 0);
  checkMsg(allZero && reachedZero, "volume 0 eventually reaches exact PCM silence", detail);

  // Unmute / restore volume, then mute and confirm the same exact-silence end state.
  mix.setMuted(false);
  mix.setVolumePercent(100);
  renderUntilIdle(mix, 200);
  check(mix.play(SFX_TRIO_OCARINA, 1.0f), "play SFX before mute test");
  for (int i = 0; i < 6; ++i) mix.renderBlock(block, AudioMixer::kBlockFrames);

  mix.setMuted(true);
  check(mix.isMuted(), "setMuted(true) reports muted");
  prev = block[(AudioMixer::kBlockFrames - 1u) * 2u];
  sawClick = false;
  samplesAfterZeroCmd = 0;
  for (int b = 0; b < rampBlocks; ++b) {
    mix.renderBlock(block, AudioMixer::kBlockFrames);
    for (size_t f = 0; f < AudioMixer::kBlockFrames; ++f) {
      const int16_t s = block[f * 2u];
      if (samplesAfterZeroCmd < 8 && dspAbs(static_cast<float>(prev)) > 4000.0f && s == 0) {
        sawClick = true;
      }
      prev = s;
      ++samplesAfterZeroCmd;
    }
  }
  for (int b = 0; b < 4; ++b) mix.renderBlock(block, AudioMixer::kBlockFrames);
  allZero = true;
  leftover = 0;
  for (size_t i = 0; i < AudioMixer::kBlockFrames * 2u; ++i) {
    if (block[i] != 0) {
      allZero = false;
      leftover = block[i];
      break;
    }
  }
  check(!sawClick, "mute ramp has no single-sample full-scale click to silence");
  std::snprintf(detail, sizeof(detail), "leftover=%d", static_cast<int>(leftover));
  checkMsg(allZero, "mute eventually reaches exact PCM silence", detail);
}

}  // namespace

int main() {
  std::printf("TotoroBuddy audio synth / sound bank / mixer host tests\n");
  std::printf("sampleHz=%u  voices=%d  dupGuardMs=%u\n",
              static_cast<unsigned>(kSr), AudioMixer::kVoices,
              static_cast<unsigned>(AudioMixer::kDupGuardMs));

  testFastSin();
  testSoftLimit();
  testAllSfx();
  testMixerPolyphony();
  testDupGuard();
  testVolumeRampAndMute();

  std::printf("\n==== SUMMARY  pass=%d  fail=%d  total=%d ====\n", gPass, gFail, gPass + gFail);
  return gFail == 0 ? 0 : 1;
}
