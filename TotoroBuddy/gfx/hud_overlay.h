/*
  EvaPulse TotoroBuddy — compact optional HUD overlay.
  5x7 bitmap font drawn straight into the strip buffer (no Adafruit_GFX).
  Top-left scene/gesture pill, top-right tilt bubble + FPS + volume bar.
*/
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "rle_sprite.h"

namespace totoro {

class HudOverlay {
public:
  HudOverlay()
      : enabled_(true),
        gravX_(0.0f),
        gravY_(1.0f),
        fps_(24.0f),
        volume_(AUDIO_INIT_VOL),
        badgeHold_(0.0f),
        volumeHold_(0.0f),
        highlight_(0.0f),
        audioActive_(false),
        audioLevel_(0.0f),
        shakeEnergy_(0.0f),
        demoActive_(false) {
    badge_[0] = '\0';
    setBadge("IDLE");
  }

  void setEnabled(bool on) { enabled_ = on; }
  bool enabled() const { return enabled_; }
  void toggle() { enabled_ = !enabled_; }

  void setDemoActive(bool active) { demoActive_ = active; }
  bool demoActive() const { return demoActive_; }

  void setBadge(const char *text) {
    if (!text) text = "";
    size_t n = 0;
    while (text[n] && n + 1 < sizeof(badge_)) {
      badge_[n] = text[n];
      ++n;
    }
    badge_[n] = '\0';
  }

  void triggerBadge(const char *text, float holdSec = 0.9f) {
    setBadge(text);
    badgeHold_ = holdSec;
    highlight_ = 1.0f;
  }

  void setTilt(float gravX, float gravY) {
    gravX_ = gravX;
    gravY_ = gravY;
  }

  void setFps(float fps) {
    // Quantize to nearest integer FPS so strip 0-1 avoids spurious dirty redraws.
    fps_ = (float)(int)(fps + 0.5f);
  }

  void showVolume(int volume, float holdSec = 1.2f) {
    if (volume < 0) volume = 0;
    if (volume > AUDIO_MAX_VOL) volume = AUDIO_MAX_VOL;
    volume_ = volume;
    volumeHold_ = holdSec;
  }

  void setAudioActive(bool active, float level = 0.0f) {
    audioActive_ = active;
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    audioLevel_ = level;
  }

  void setShakeEnergy(float energy) {
    if (energy < 0.0f) energy = 0.0f;
    if (energy > 1.0f) energy = 1.0f;
    shakeEnergy_ = energy;
  }

  void update(float dtSec) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    if (badgeHold_ > 0.0f) {
      badgeHold_ -= dtSec;
      if (badgeHold_ < 0.0f) badgeHold_ = 0.0f;
    }
    if (volumeHold_ > 0.0f) {
      volumeHold_ -= dtSec;
      if (volumeHold_ < 0.0f) volumeHold_ = 0.0f;
    }
    if (highlight_ > 0.0f) {
      highlight_ -= dtSec * 1.6f;
      if (highlight_ < 0.0f) highlight_ = 0.0f;
    }
  }

  void renderToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    if (!enabled_ || !stripBuf || stripH <= 0 || stripW <= 0) return;
    drawBadgePill(stripBuf, stripY, stripH, stripW);
    if (demoActive_) drawDemoTag(stripBuf, stripY, stripH, stripW);
    drawTiltBubble(stripBuf, stripY, stripH, stripW);
    drawFps(stripBuf, stripY, stripH, stripW);
    if (volumeHold_ > 0.0f) drawVolumeBar(stripBuf, stripY, stripH, stripW);
  }

  // Map scene / gesture to the compact badge strings requested by the HUD spec.
  static const char *badgeForScene(TrioScene scene) {
    switch (scene) {
      case SCENE_UMBRELLA_RAIN:     return "UMBRELLA";
      case SCENE_SEED_DANCE:        return "DANCE";
      case SCENE_BELLY_BOUNCE:      return "BOUNCE";
      case SCENE_UPSIDE_DOWN_FLOAT: return "FLOAT";
      case SCENE_EARTHQUAKE:        return "SHAKE!";
      default:                      return sceneName(scene);
    }
  }

  static const char *badgeForGesture(MotionGesture g) {
    switch (g) {
      case GESTURE_SHAKE_MILD:
      case GESTURE_SHAKE_HARD:  return "SHAKE!";
      case GESTURE_TILT_LEFT:   return "TILT L";
      case GESTURE_TILT_RIGHT:  return "TILT R";
      case GESTURE_FREEFALL:    return "FLOAT";
      default:                  return gestureName(g);
    }
  }

private:
  bool enabled_;
  float gravX_;
  float gravY_;
  float fps_;
  int volume_;
  float badgeHold_;
  float volumeHold_;
  float highlight_;
  bool audioActive_;
  float audioLevel_;
  float shakeEnergy_;
  bool demoActive_;
  char badge_[16];

  static const uint8_t *glyph(char ch) {
    // 5 columns, bit 0 = top pixel. Index 0 = ASCII 32.
    static const uint8_t FONT[96][5] = {
        {0x00, 0x00, 0x00, 0x00, 0x00},  //
        {0x00, 0x00, 0x5F, 0x00, 0x00},  // !
        {0x00, 0x07, 0x00, 0x07, 0x00},  // "
        {0x14, 0x7F, 0x14, 0x7F, 0x14},  // #
        {0x24, 0x2A, 0x7F, 0x2A, 0x12},  // $
        {0x23, 0x13, 0x08, 0x64, 0x62},  // %
        {0x36, 0x49, 0x55, 0x22, 0x50},  // &
        {0x00, 0x05, 0x03, 0x00, 0x00},  // '
        {0x00, 0x1C, 0x22, 0x41, 0x00},  // (
        {0x00, 0x41, 0x22, 0x1C, 0x00},  // )
        {0x14, 0x08, 0x3E, 0x08, 0x14},  // *
        {0x08, 0x08, 0x3E, 0x08, 0x08},  // +
        {0x00, 0x50, 0x30, 0x00, 0x00},  // ,
        {0x08, 0x08, 0x08, 0x08, 0x08},  // -
        {0x00, 0x60, 0x60, 0x00, 0x00},  // .
        {0x20, 0x10, 0x08, 0x04, 0x02},  // /
        {0x3E, 0x51, 0x49, 0x45, 0x3E},  // 0
        {0x00, 0x42, 0x7F, 0x40, 0x00},  // 1
        {0x42, 0x61, 0x51, 0x49, 0x46},  // 2
        {0x21, 0x41, 0x45, 0x4B, 0x31},  // 3
        {0x18, 0x14, 0x12, 0x7F, 0x10},  // 4
        {0x27, 0x45, 0x45, 0x45, 0x39},  // 5
        {0x3C, 0x4A, 0x49, 0x49, 0x30},  // 6
        {0x01, 0x71, 0x09, 0x05, 0x03},  // 7
        {0x36, 0x49, 0x49, 0x49, 0x36},  // 8
        {0x06, 0x49, 0x49, 0x29, 0x1E},  // 9
        {0x00, 0x36, 0x36, 0x00, 0x00},  // :
        {0x00, 0x56, 0x36, 0x00, 0x00},  // ;
        {0x08, 0x14, 0x22, 0x41, 0x00},  // <
        {0x14, 0x14, 0x14, 0x14, 0x14},  // =
        {0x00, 0x41, 0x22, 0x14, 0x08},  // >
        {0x02, 0x01, 0x51, 0x09, 0x06},  // ?
        {0x32, 0x49, 0x79, 0x41, 0x3E},  // @
        {0x7E, 0x11, 0x11, 0x11, 0x7E},  // A
        {0x7F, 0x49, 0x49, 0x49, 0x36},  // B
        {0x3E, 0x41, 0x41, 0x41, 0x22},  // C
        {0x7F, 0x41, 0x41, 0x22, 0x1C},  // D
        {0x7F, 0x49, 0x49, 0x49, 0x41},  // E
        {0x7F, 0x09, 0x09, 0x09, 0x01},  // F
        {0x3E, 0x41, 0x49, 0x49, 0x7A},  // G
        {0x7F, 0x08, 0x08, 0x08, 0x7F},  // H
        {0x00, 0x41, 0x7F, 0x41, 0x00},  // I
        {0x20, 0x40, 0x41, 0x3F, 0x01},  // J
        {0x7F, 0x08, 0x14, 0x22, 0x41},  // K
        {0x7F, 0x40, 0x40, 0x40, 0x40},  // L
        {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // M
        {0x7F, 0x04, 0x08, 0x10, 0x7F},  // N
        {0x3E, 0x41, 0x41, 0x41, 0x3E},  // O
        {0x7F, 0x09, 0x09, 0x09, 0x06},  // P
        {0x3E, 0x41, 0x51, 0x21, 0x5E},  // Q
        {0x7F, 0x09, 0x19, 0x29, 0x46},  // R
        {0x46, 0x49, 0x49, 0x49, 0x31},  // S
        {0x01, 0x01, 0x7F, 0x01, 0x01},  // T
        {0x3F, 0x40, 0x40, 0x40, 0x3F},  // U
        {0x1F, 0x20, 0x40, 0x20, 0x1F},  // V
        {0x3F, 0x40, 0x38, 0x40, 0x3F},  // W
        {0x63, 0x14, 0x08, 0x14, 0x63},  // X
        {0x07, 0x08, 0x70, 0x08, 0x07},  // Y
        {0x61, 0x51, 0x49, 0x45, 0x43},  // Z
        {0x00, 0x7F, 0x41, 0x41, 0x00},  // [
        {0x02, 0x04, 0x08, 0x10, 0x20},  // backslash
        {0x00, 0x41, 0x41, 0x7F, 0x00},  // ]
        {0x04, 0x02, 0x01, 0x02, 0x04},  // ^
        {0x40, 0x40, 0x40, 0x40, 0x40},  // _
        {0x00, 0x01, 0x02, 0x04, 0x00},  // `
        {0x20, 0x54, 0x54, 0x54, 0x78},  // a
        {0x7F, 0x48, 0x44, 0x44, 0x38},  // b
        {0x38, 0x44, 0x44, 0x44, 0x20},  // c
        {0x38, 0x44, 0x44, 0x48, 0x7F},  // d
        {0x38, 0x54, 0x54, 0x54, 0x18},  // e
        {0x08, 0x7E, 0x09, 0x01, 0x02},  // f
        {0x0C, 0x52, 0x52, 0x52, 0x3E},  // g
        {0x7F, 0x08, 0x04, 0x04, 0x78},  // h
        {0x00, 0x44, 0x7D, 0x40, 0x00},  // i
        {0x20, 0x40, 0x44, 0x3D, 0x00},  // j
        {0x7F, 0x10, 0x28, 0x44, 0x00},  // k
        {0x00, 0x41, 0x7F, 0x40, 0x00},  // l
        {0x7C, 0x04, 0x18, 0x04, 0x78},  // m
        {0x7C, 0x08, 0x04, 0x04, 0x78},  // n
        {0x38, 0x44, 0x44, 0x44, 0x38},  // o
        {0x7C, 0x14, 0x14, 0x14, 0x08},  // p
        {0x08, 0x14, 0x14, 0x18, 0x7C},  // q
        {0x7C, 0x08, 0x04, 0x04, 0x08},  // r
        {0x48, 0x54, 0x54, 0x54, 0x20},  // s
        {0x04, 0x3F, 0x44, 0x40, 0x20},  // t
        {0x3C, 0x40, 0x40, 0x20, 0x7C},  // u
        {0x1C, 0x20, 0x40, 0x20, 0x1C},  // v
        {0x3C, 0x40, 0x30, 0x40, 0x3C},  // w
        {0x44, 0x28, 0x10, 0x28, 0x44},  // x
        {0x0C, 0x50, 0x50, 0x50, 0x3C},  // y
        {0x44, 0x64, 0x54, 0x4C, 0x44},  // z
        {0x00, 0x08, 0x36, 0x41, 0x00},  // {
        {0x00, 0x00, 0x7F, 0x00, 0x00},  // |
        {0x00, 0x41, 0x36, 0x08, 0x00},  // }
        {0x10, 0x08, 0x08, 0x10, 0x08},  // ~
        {0x00, 0x00, 0x00, 0x00, 0x00},  // DEL
    };
    unsigned idx = (unsigned char)ch;
    if (idx < 32 || idx > 127) idx = (unsigned)'?';
    return FONT[idx - 32];
  }

  static int textWidth(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (*s++) ++n;
    return n * 6;
  }

  static void fillRect(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                       int16_t stripW, int16_t x, int16_t y, int16_t w, int16_t h,
                       uint16_t color) {
    for (int16_t yy = y; yy < (int16_t)(y + h); ++yy) {
      for (int16_t xx = x; xx < (int16_t)(x + w); ++xx) {
        plotStripPixel(stripBuf, stripY, stripH, stripW, xx, yy, color);
      }
    }
  }

  static void drawChar(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                       int16_t stripW, int16_t x, int16_t y, char ch,
                       uint16_t color) {
    const uint8_t *g = glyph(ch);
    for (int col = 0; col < 5; ++col) {
      uint8_t bits = g[col];
      for (int row = 0; row < 7; ++row) {
        if (bits & 0x01) {
          plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(x + col),
                         (int16_t)(y + row), color);
        }
        bits = (uint8_t)(bits >> 1);
      }
    }
  }

  static void drawText(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                       int16_t stripW, int16_t x, int16_t y, const char *s,
                       uint16_t color) {
    if (!s) return;
    while (*s) {
      drawChar(stripBuf, stripY, stripH, stripW, x, y, *s, color);
      x = (int16_t)(x + 6);
      ++s;
    }
  }

  void drawBadgePill(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    const char *label = badge_[0] ? badge_ : "IDLE";
    const int tw = textWidth(label);
    const int16_t padX = 4;
    const int16_t padY = 3;
    const int16_t x = 4;
    const int16_t y = 4;
    const int16_t w = (int16_t)(tw + padX * 2);
    const int16_t h = (int16_t)(7 + padY * 2);
    const uint8_t glow = (uint8_t)(highlight_ * 255.0f);
    const uint16_t fill = blendBE(rgb565BE(28, 36, 32), rgb565BE(255, 196, 64), glow);
    const uint16_t ink = (highlight_ > 0.35f) ? rgb565BE(32, 24, 8)
                                              : rgb565BE(236, 244, 230);
    fillRect(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y,
             (int16_t)(w - 2), h, fill);
    fillRect(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), w,
             (int16_t)(h - 2), fill);
    drawText(stripBuf, stripY, stripH, stripW, (int16_t)(x + padX),
             (int16_t)(y + padY), label, ink);
  }

  void drawDemoTag(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW) const {
    const char *label = badge_[0] ? badge_ : "IDLE";
    const int tw = textWidth(label);
    const int16_t padX = 4;
    const int16_t x = (int16_t)(4 + tw + padX * 2 + 4);
    const int16_t y = 4;
    const int16_t w = (int16_t)(textWidth("DEMO") + 6);
    const int16_t h = 13;
    const uint16_t fill = rgb565BE(10, 28, 36);
    const uint16_t ink = rgb565BE(64, 236, 255);
    fillRect(stripBuf, stripY, stripH, stripW, (int16_t)(x + 1), y,
             (int16_t)(w - 2), h, fill);
    fillRect(stripBuf, stripY, stripH, stripW, x, (int16_t)(y + 1), w,
             (int16_t)(h - 2), fill);
    drawText(stripBuf, stripY, stripH, stripW, (int16_t)(x + 3),
             (int16_t)(y + 3), "DEMO", ink);
  }

  void drawTiltBubble(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                      int16_t stripW) const {
    const int16_t cx = (int16_t)(stripW - 28);
    const int16_t cy = 12;
    const int16_t r = 8;  // 16px ring
    const uint8_t heat = (uint8_t)(shakeEnergy_ * 255.0f + 0.5f);
    const uint16_t ring = blendBE(rgb565BE(220, 228, 220), rgb565BE(255, 168, 56), heat);
    const uint16_t fill = rgb565BE(24, 32, 36);
    const uint16_t dot = rgb565BE(255, 210, 72);

    for (int16_t dy = (int16_t)(-r); dy <= r; ++dy) {
      for (int16_t dx = (int16_t)(-r); dx <= r; ++dx) {
        const int d2 = dx * dx + dy * dy;
        if (d2 > r * r) continue;
        const uint16_t c = (d2 >= (r - 1) * (r - 1)) ? ring : fill;
        plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(cx + dx),
                       (int16_t)(cy + dy), c);
      }
    }

    float gx = gravX_;
    float gy = gravY_;
    if (gx < -1.0f) gx = -1.0f;
    if (gx > 1.0f) gx = 1.0f;
    if (gy < -1.0f) gy = -1.0f;
    if (gy > 1.0f) gy = 1.0f;
    const int16_t dx = gfxRoundToI16(gx * 5.0f);
    const int16_t dy = gfxRoundToI16(gy * 5.0f);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(cx + dx),
                   (int16_t)(cy + dy), dot);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(cx + dx + 1),
                   (int16_t)(cy + dy), dot);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(cx + dx),
                   (int16_t)(cy + dy + 1), dot);
  }

  void drawFps(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
               int16_t stripW) const {
    char buf[8];
    int fps = (int)(fps_ + 0.5f);
    if (fps < 0) fps = 0;
    if (fps > 99) fps = 99;
    snprintf(buf, sizeof(buf), "%df", fps);
    const int tw = textWidth(buf);
    const int16_t fpsX = (int16_t)(stripW - 18 - tw);
    drawText(stripBuf, stripY, stripH, stripW, (int16_t)(fpsX + 1), 19, buf,
             rgb565BE(8, 10, 12));
    drawText(stripBuf, stripY, stripH, stripW, fpsX, 18, buf,
             rgb565BE(230, 236, 220));
    if (audioActive_) drawSpeakerIcon(stripBuf, stripY, stripH, stripW, fpsX);
  }

  void drawSpeakerIcon(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                       int16_t stripW, int16_t fpsX) const {
    const int16_t ix = (int16_t)(fpsX - 9);
    const int16_t iy = 18;
    const uint16_t ink = rgb565BE(168, 224, 255);
    // Tiny speaker cone: 2px body + flared horn.
    plotStripPixel(stripBuf, stripY, stripH, stripW, ix, (int16_t)(iy + 2), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, ix, (int16_t)(iy + 3), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, ix, (int16_t)(iy + 4), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 1),
                   (int16_t)(iy + 1), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 1),
                   (int16_t)(iy + 2), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 1),
                   (int16_t)(iy + 3), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 1),
                   (int16_t)(iy + 4), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 1),
                   (int16_t)(iy + 5), ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 2), iy, ink);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 2),
                   (int16_t)(iy + 6), ink);

    const int waves = (audioLevel_ > 0.66f) ? 3 : ((audioLevel_ > 0.28f) ? 2 : 1);
    plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 4),
                   (int16_t)(iy + 3), ink);
    if (waves >= 2) {
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 5),
                     (int16_t)(iy + 2), ink);
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 5),
                     (int16_t)(iy + 4), ink);
    }
    if (waves >= 3) {
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 6),
                     (int16_t)(iy + 1), ink);
      plotStripPixel(stripBuf, stripY, stripH, stripW, (int16_t)(ix + 6),
                     (int16_t)(iy + 5), ink);
    }
  }

  void drawVolumeBar(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                     int16_t stripW) const {
    const int16_t x = (int16_t)(stripW - 54);
    const int16_t y = 28;
    const int16_t w = 46;
    const int16_t h = 5;
    fillRect(stripBuf, stripY, stripH, stripW, x, y, w, h, rgb565BE(20, 24, 22));
    const int16_t fillW =
        (int16_t)((int)w * volume_ / (AUDIO_MAX_VOL ? AUDIO_MAX_VOL : 1));
    if (fillW > 0) {
      fillRect(stripBuf, stripY, stripH, stripW, x, y, fillW, h,
               rgb565BE(120, 210, 96));
    }
  }
};

}  // namespace totoro
