/*
  EvaPulse RoboEyesBuddy — tuned ST7789V display driver.
  2.0" 240x320 panel, rotation 1 -> 320x240 landscape, invert on.
  Safe 8 MHz init, 27 MHz runtime SPI, single-transaction strip push.
  Host g++ compiles the stub path; Arduino uses Adafruit_ST7789.
*/
#pragma once

#include "board_pins.h"

#include <stdint.h>
#include <stddef.h>

#ifdef ARDUINO
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#endif

namespace roboeyes {

static constexpr uint32_t kTftInitSpiHz = 8000000UL;
static constexpr uint32_t kTftRunSpiHz = TFT_SPI_HZ;

#ifdef ARDUINO

class TunedST7789 {
 public:
  TunedST7789()
      : tft_(TFT_CS, TFT_DC, TFT_RST),
        width_(SCREEN_W),
        height_(SCREEN_H),
        clockHz_(kTftInitSpiHz),
        rotation_(TFT_INIT_ROT),
        inverted_(TFT_INIT_INV),
        ready_(false),
        inFrame_(false) {}

  bool begin() {
    SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
    tft_.setSPISpeed(kTftInitSpiHz);
    tft_.init(TFT_PANEL_W, TFT_PANEL_H);
    tft_.setSPISpeed(kTftInitSpiHz);
    tft_.setRotation(rotation_);
    tft_.invertDisplay(inverted_);
    applyGeometry_();
    tft_.fillScreen(ST77XX_BLACK);
    tft_.setSPISpeed(kTftRunSpiHz);
    clockHz_ = kTftRunSpiHz;
    ready_ = true;
    inFrame_ = false;
    return true;
  }

  void startFrame() {
    if (!ready_) {
      return;
    }
    if (!inFrame_) {
      tft_.startWrite();
      inFrame_ = true;
    }
  }

  void pushStrip(int16_t y, int16_t h, const uint16_t *pixelsBE) {
    if (!ready_ || pixelsBE == nullptr || h <= 0) {
      return;
    }
    if (y >= height_ || (y + h) <= 0) {
      return;
    }
    int16_t srcY = 0;
    if (y < 0) {
      srcY = static_cast<int16_t>(-y);
      h = static_cast<int16_t>(h + y);
      y = 0;
    }
    if (y + h > height_) {
      h = static_cast<int16_t>(height_ - y);
    }
    if (h <= 0) {
      return;
    }

    const bool startedHere = !inFrame_;
    if (startedHere) {
      tft_.startWrite();
    }
    tft_.setAddrWindow(0, y, width_, h);
    const uint16_t *src = pixelsBE + static_cast<int>(srcY) * static_cast<int>(width_);
    tft_.writePixels(const_cast<uint16_t *>(src),
                     static_cast<uint32_t>(width_) * static_cast<uint32_t>(h),
                     true, true);
    if (startedHere) {
      tft_.endWrite();
    }
  }

  void endFrame() {
    if (inFrame_) {
      tft_.endWrite();
      inFrame_ = false;
    }
  }

  void setSpiHz(uint32_t hz) {
    if (hz < 1000000UL) {
      hz = 1000000UL;
    }
    if (hz > 40000000UL) {
      hz = 40000000UL;
    }
    clockHz_ = hz;
    tft_.setSPISpeed(hz);
  }

  void setRotation(uint8_t rot) {
    rotation_ = static_cast<uint8_t>(rot & 3u);
    tft_.setRotation(rotation_);
    applyGeometry_();
  }

  void setInvert(bool inv) {
    inverted_ = inv;
    tft_.invertDisplay(inv);
  }

  int16_t width() const { return width_; }
  int16_t height() const { return height_; }
  uint32_t clockHz() const { return clockHz_; }
  uint8_t rotation() const { return rotation_; }
  bool inverted() const { return inverted_; }
  bool ready() const { return ready_; }

 private:
  void applyGeometry_() {
    width_ = tft_.width();
    height_ = tft_.height();
    if (width_ <= 0) {
      width_ = (rotation_ & 1u) ? SCREEN_W : TFT_PANEL_W;
    }
    if (height_ <= 0) {
      height_ = (rotation_ & 1u) ? SCREEN_H : TFT_PANEL_H;
    }
  }

  Adafruit_ST7789 tft_;
  int16_t width_;
  int16_t height_;
  uint32_t clockHz_;
  uint8_t rotation_;
  bool inverted_;
  bool ready_;
  bool inFrame_;
};

#else  // host stub — same API, no SPI / Adafruit

class TunedST7789 {
 public:
  TunedST7789()
      : width_(SCREEN_W),
        height_(SCREEN_H),
        clockHz_(kTftRunSpiHz),
        rotation_(TFT_INIT_ROT),
        inverted_(TFT_INIT_INV),
        ready_(false),
        inFrame_(false) {}

  bool begin() {
    ready_ = true;
    inFrame_ = false;
    clockHz_ = kTftRunSpiHz;
    applyGeometry_();
    return true;
  }

  void startFrame() {
    if (ready_) {
      inFrame_ = true;
    }
  }

  void pushStrip(int16_t y, int16_t h, const uint16_t *pixelsBE) {
    (void)y;
    (void)h;
    (void)pixelsBE;
  }

  void endFrame() { inFrame_ = false; }

  void setSpiHz(uint32_t hz) {
    if (hz < 1000000UL) {
      hz = 1000000UL;
    }
    if (hz > 40000000UL) {
      hz = 40000000UL;
    }
    clockHz_ = hz;
  }

  void setRotation(uint8_t rot) {
    rotation_ = static_cast<uint8_t>(rot & 3u);
    applyGeometry_();
  }

  void setInvert(bool inv) { inverted_ = inv; }

  int16_t width() const { return width_; }
  int16_t height() const { return height_; }
  uint32_t clockHz() const { return clockHz_; }
  uint8_t rotation() const { return rotation_; }
  bool inverted() const { return inverted_; }
  bool ready() const { return ready_; }

 private:
  void applyGeometry_() {
    if (rotation_ & 1u) {
      width_ = SCREEN_W;
      height_ = SCREEN_H;
    } else {
      width_ = TFT_PANEL_W;
      height_ = TFT_PANEL_H;
    }
  }

  int16_t width_;
  int16_t height_;
  uint32_t clockHz_;
  uint8_t rotation_;
  bool inverted_;
  bool ready_;
  bool inFrame_;
};

#endif  // ARDUINO

using DisplayDriver = TunedST7789;

}  // namespace roboeyes
