/*
  Wave 6 stress: AudioMixer, 10 seconds of 22,050 Hz PCM under hostile control.
*/
#include "audio/audio_mixer.h"
#include "board_pins.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

using namespace totoro;

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char *name) {
  if (cond) {
    ++gPass;
  } else {
    ++gFail;
    std::printf("FAIL: %s\n", name);
  }
}

bool finitef(float v) { return std::isfinite(static_cast<double>(v)) != 0; }

}  // namespace

int main() {
  AudioMixer mix;
  check(mix.begin(AUDIO_INIT_VOL), "AudioMixer begin on host");
  mix.setVolumePercent(AUDIO_INIT_VOL);
  mix.setMuted(false);
  mix.setEqEnabled(true);

  constexpr uint32_t kSr = AUDIO_SAMPLE_HZ;
  constexpr uint32_t kSeconds = 10;
  constexpr uint32_t kTotalFrames = kSr * kSeconds;
  constexpr uint32_t kBlock = AudioMixer::kBlockFrames;
  constexpr uint32_t kMuteRampFrames = 400;  // > 12 ms ramp at 22050 Hz

  std::vector<int16_t> block(kBlock * 2u, 0);

  uint32_t framesDone = 0;
  uint32_t samplesChecked = 0;
  uint32_t boundFails = 0;
  uint32_t parityFails = 0;
  uint32_t muteSilenceFails = 0;
  uint32_t statsFails = 0;
  uint32_t muteAge = 0;
  bool muted = false;
  int vol = AUDIO_INIT_VOL;
  int volDir = 1;
  uint32_t sfxCursor = 1;
  uint32_t melodyCursor = 1;
  uint32_t blockIndex = 0;

  const MelodyId kMelodies[] = {MELODY_BOOT_MEADOW, MELODY_SEED_RITUAL,
                                MELODY_RAIN_LULLABY, MELODY_TRIO_PARADE,
                                MELODY_CELEBRATION};

  while (framesDone < kTotalFrames) {
    uint32_t n = kBlock;
    if (framesDone + n > kTotalFrames) n = kTotalFrames - framesDone;

    // Rapid SFX bursts: fire several distinct ids so the 45 ms dup-guard
    // cannot stall the queue.
    if ((blockIndex % 2u) == 0u) {
      for (int k = 0; k < 4; ++k) {
        const SfxId id = static_cast<SfxId>(sfxCursor);
        mix.play(id, 1.0f, 1.0f + 0.05f * static_cast<float>(k));
        sfxCursor = (sfxCursor + 1u);
        if (sfxCursor >= static_cast<uint32_t>(SFX_COUNT)) sfxCursor = 1u;
      }
    }

    // Concurrent music-box melody switching.
    if ((blockIndex % 7u) == 0u) {
      mix.playMelody(kMelodies[melodyCursor % 5u], 0.55f);
      melodyCursor++;
    }
    if ((blockIndex % 23u) == 0u) {
      mix.stopMelody();
    }

    // Rapid EQ toggle.
    if ((blockIndex % 3u) == 0u) {
      mix.setEqEnabled(!mix.eqEnabled());
    }

    // Volume sweep 0 -> 100 -> 0.
    if ((blockIndex % 2u) == 0u) {
      vol += volDir * 4;
      if (vol >= 100) {
        vol = 100;
        volDir = -1;
      } else if (vol <= 0) {
        vol = 0;
        volDir = 1;
      }
      mix.setVolumePercent(vol);
    }

    // Mute toggles.
    if ((blockIndex % 11u) == 0u) {
      muted = !muted;
      mix.setMuted(muted);
      muteAge = 0;
    }

    // Host render is faster than realtime; advance wall clock so the 45 ms
    // per-id dup guard does not collapse rapid SFX bursts into one trigger.
    if ((blockIndex % 4u) == 0u) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    mix.renderBlock(block.data(), n);

    const AudioMixer::BlockStats &st = mix.lastBlockStats();
    if (!finitef(st.rms) || !finitef(st.peak) || !finitef(st.dcOffset) ||
        !finitef(st.zeroCrossRate) || !finitef(mix.peakLevel())) {
      ++statsFails;
    }

    for (uint32_t f = 0; f < n; ++f) {
      const int32_t L = block[f * 2u];
      const int32_t R = block[f * 2u + 1u];
      if (L != R) ++parityFails;
      if (L < -32767 || L > 32767 || R < -32767 || R > 32767) ++boundFails;
      if (muted) {
        ++muteAge;
        if (muteAge > kMuteRampFrames && (L != 0 || R != 0)) {
          ++muteSilenceFails;
        }
      }
      ++samplesChecked;
    }

    framesDone += n;
    ++blockIndex;
  }

  check(framesDone == kTotalFrames, "rendered a full 10 seconds of PCM");
  check(samplesChecked == kTotalFrames, "checked every output frame");
  check(boundFails == 0, "all PCM samples inside [-32767, 32767]");
  check(parityFails == 0, "L==R parity on every frame");
  check(statsFails == 0, "block stats and peakLevel stayed finite");
  check(muteSilenceFails == 0, "muted output is clean silence after the volume ramp");
  check(mix.totalTriggered() > 0, "SFX bursts actually triggered voices");

  // Final mute hold: force mute, drain ramp, demand exact zeros.
  mix.setMuted(true);
  uint32_t drained = 0;
  uint32_t leftover = 0;
  while (drained < kMuteRampFrames + kBlock) {
    mix.renderBlock(block.data(), kBlock);
    for (uint32_t i = 0; i < kBlock * 2u; ++i) {
      if (drained >= kMuteRampFrames && block[i] != 0) ++leftover;
      const int32_t s = block[i];
      if (s < -32767 || s > 32767) ++boundFails;
    }
    drained += kBlock;
  }
  check(leftover == 0, "explicit mute ends in exact PCM silence");

  // Hostile play() arguments must not crash or emit non-finite stats.
  mix.setMuted(false);
  mix.setVolumePercent(80);
  mix.play(SFX_NONE, 1.0f, 1.0f);
  mix.play(static_cast<SfxId>(255), 1.0f, 1.0f);
  mix.play(SFX_BOOT_CHIME, std::nanf(""), std::nanf(""));
  mix.play(SFX_SHAKE_EARTHQUAKE, HUGE_VALF, -HUGE_VALF);
  mix.playMelody(MELODY_NONE, 0.4f);
  mix.playMelody(static_cast<MelodyId>(255), std::nanf(""));
  mix.playMelody(MELODY_CELEBRATION, HUGE_VALF);
  mix.setVolumePercent(-50);
  mix.setVolumePercent(1000);
  bool hostileOk = true;
  for (int i = 0; i < 40; ++i) {
    mix.setEqEnabled((i & 1) != 0);
    mix.setMuted((i % 5) == 0);
    mix.renderBlock(block.data(), kBlock);
    const AudioMixer::BlockStats &st = mix.lastBlockStats();
    if (!finitef(st.rms) || !finitef(st.peak) || !finitef(mix.peakLevel())) {
      hostileOk = false;
    }
    for (uint32_t f = 0; f < kBlock; ++f) {
      const int32_t L = block[f * 2u];
      const int32_t R = block[f * 2u + 1u];
      if (L != R) hostileOk = false;
      if (L < -32767 || L > 32767) hostileOk = false;
    }
  }
  check(hostileOk, "hostile play/volume arguments stayed bounded, finite, L==R");

  mix.renderBlock(nullptr, kBlock);
  mix.renderBlock(block.data(), 0);
  check(true, "null/zero renderBlock did not crash");

  std::printf("test_stress_audio: frames=%u samples=%u pass=%d fail=%d triggered=%u\n",
              framesDone, samplesChecked, gPass, gFail, mix.totalTriggered());
  return gFail == 0 ? 0 : 1;
}
