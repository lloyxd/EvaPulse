/*
  EvaPulse TotoroBuddy — Studio Ghibli character voice profiles.
  Harmonic weights, breath mix, and envelopes for Big / Chu / Chibi chirps.
*/
#pragma once

#include "../app_types.h"

namespace totoro {

struct CharacterVoiceProfile {
  float baseHz;
  float harmonic2;
  float harmonic3;
  float breathMix;
  float attackSec;
  float decaySec;
};

inline CharacterVoiceProfile voiceProfileFor(CharId id) {
  switch (id) {
    case CHAR_BIG: {
      // Warm deep baritone: low fundamental, strong body harmonics, slow bloom.
      CharacterVoiceProfile p;
      p.baseHz = 146.83f;     // D3
      p.harmonic2 = 0.46f;
      p.harmonic3 = 0.22f;
      p.breathMix = 0.07f;
      p.attackSec = 0.022f;
      p.decaySec = 0.240f;
      return p;
    }
    case CHAR_CHU: {
      // Playful mid-alto ocarina: airy 2nd partial, moderate breath, lively decay.
      CharacterVoiceProfile p;
      p.baseHz = 392.00f;     // G4
      p.harmonic2 = 0.24f;
      p.harmonic3 = 0.09f;
      p.breathMix = 0.18f;
      p.attackSec = 0.012f;
      p.decaySec = 0.155f;
      return p;
    }
    case CHAR_CHIBI: {
      // Bright tiny soprano bell-squeak: high fundamental, fast attack, short ring.
      CharacterVoiceProfile p;
      p.baseHz = 1174.66f;    // D6
      p.harmonic2 = 0.30f;
      p.harmonic3 = 0.18f;
      p.breathMix = 0.035f;
      p.attackSec = 0.004f;
      p.decaySec = 0.085f;
      return p;
    }
    default: {
      CharacterVoiceProfile p;
      p.baseHz = 392.00f;
      p.harmonic2 = 0.24f;
      p.harmonic3 = 0.09f;
      p.breathMix = 0.18f;
      p.attackSec = 0.012f;
      p.decaySec = 0.155f;
      return p;
    }
  }
}

}  // namespace totoro
