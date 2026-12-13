#include <Arduino.h>
#include "AudioFileSourcePROGMEM.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2S.h"
#include "music.h"

AudioGeneratorMP3 *mp3;
AudioFileSourcePROGMEM *file;
AudioOutputI2S *out;

void setup() {
  out = new AudioOutputI2S();
  out->SetPinout(26, 27, 25); // BCLK = 26, LRC = 27, DIN = 25
  out->SetGain(0.25);         // 25% volume to protect your 0.5W speaker

  file = new AudioFileSourcePROGMEM(music_mp3, sizeof(music_mp3));
  mp3 = new AudioGeneratorMP3();
  mp3->begin(file, out);
}

void loop() {
  if (mp3->isRunning()) {
    if (!mp3->loop()) mp3->stop();
  }
}