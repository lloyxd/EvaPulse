/*
  EvaPulse TotoroBuddy — ST7789V display driver.
  Proven VideoPlayer path: init at <= 8 MHz, then run pixels at TFT_SPI_HZ.
  Pixel buffers are BIG-ENDIAN RGB565 so writePixels(..., true, true) needs
  no extra byte swap on the 27 MHz SPI bus.

  Arduino / SPI / Adafruit_ST7789 code is compiled only under ARDUINO so the
  rest of the graphics stack can be syntax-checked on host C++17.
*/
#pragma once

#include <stdint.h>
#include <stddef.h>

#include "board_pins.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_ST7789.h>
#endif

namespace totoro {

#ifdef ARDUINO

class TunedST7789 : public Adafruit_ST7789 {
public:
  TunedST7789(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7789(cs, dc, rst), hz_(hz) {}

  void setClockHz(uint32_t hz) {
    hz_ = hz;
    setSPISpeed(hz_);
  }

  uint32_t clockHz() const { return hz_; }

protected:
  void begin(uint32_t) override { Adafruit_ST7789::begin(hz_); }

private:
  uint32_t hz_;
};

class DisplayDriver {
public:
  DisplayDriver()
      : tft_(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ),
        spiHz_(TFT_SPI_HZ),
        rotation_(TFT_INIT_ROT),
        inverted_(TFT_INIT_INV),
        begun_(false) {}

  void begin(uint32_t spiHz = TFT_SPI_HZ) {
    spiHz_ = spiHz ? spiHz : TFT_SPI_HZ;
    SPI.end();
    SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);

    // Command latching is reliable at <= 8 MHz; pixel streaming then jumps
    // to the requested high-speed clock (27 MHz on the verified wiring).
    const uint32_t initHz = (spiHz_ < 8000000UL) ? spiHz_ : 8000000UL;
    tft_.setClockHz(initHz);
    tft_.init(TFT_PANEL_W, TFT_PANEL_H, SPI_MODE0);
    tft_.setClockHz(spiHz_);
    tft_.invertDisplay(inverted_);
    tft_.setRotation(rotation_);
    tft_.fillScreen(ST77XX_BLACK);
    begun_ = true;
  }

  void setSpiHz(uint32_t hz) {
    if (hz == 0) return;
    spiHz_ = hz;
    tft_.setClockHz(spiHz_);
  }

  void setRotation(uint8_t r) {
    rotation_ = (uint8_t)(r & 3);
    tft_.setRotation(rotation_);
  }

  void setInvert(bool inv) {
    inverted_ = inv;
    tft_.invertDisplay(inverted_);
  }

  void runColorBarTest() {
    const int16_t w = tft_.width();
    const int16_t h = tft_.height();
    const int16_t bw = (int16_t)(w / 4);
    tft_.fillRect(0, 0, bw, h, ST77XX_RED);
    tft_.fillRect(bw, 0, bw, h, ST77XX_GREEN);
    tft_.fillRect((int16_t)(bw * 2), 0, bw, h, ST77XX_BLUE);
    tft_.fillRect((int16_t)(bw * 3), 0, (int16_t)(w - bw * 3), h, ST77XX_WHITE);
    delay(600);
    tft_.fillScreen(ST77XX_BLACK);
  }

  void startFrame() { tft_.startWrite(); }

  void pushStrip(int16_t y, int16_t h, const uint16_t *pixelsBE) {
    if (!pixelsBE || h <= 0) return;
    const int16_t w = tft_.width();
    if (y < 0) {
      h = (int16_t)(h + y);
      y = 0;
    }
    if (y >= tft_.height() || h <= 0) return;
    if ((int16_t)(y + h) > tft_.height()) {
      h = (int16_t)(tft_.height() - y);
    }
    tft_.setAddrWindow(0, y, (uint16_t)w, (uint16_t)h);
    tft_.writePixels(const_cast<uint16_t *>(pixelsBE),
                     (uint32_t)w * (uint32_t)h, true, true);
  }

  void endFrame() { tft_.endWrite(); }

  int16_t width() const { return begun_ ? tft_.width() : (int16_t)SCREEN_W; }
  int16_t height() const { return begun_ ? tft_.height() : (int16_t)SCREEN_H; }
  uint32_t clockHz() const { return tft_.clockHz(); }
  uint8_t rotation() const { return rotation_; }
  bool inverted() const { return inverted_; }

  TunedST7789 &tft() { return tft_; }
  const TunedST7789 &tft() const { return tft_; }

private:
  TunedST7789 tft_;
  uint32_t spiHz_;
  uint8_t rotation_;
  bool inverted_;
  bool begun_;
};

#else  // Host C++17 stub — same API, no SPI hardware.

class DisplayDriver {
public:
  DisplayDriver()
      : spiHz_(TFT_SPI_HZ),
        rotation_(TFT_INIT_ROT),
        inverted_(TFT_INIT_INV),
        width_(SCREEN_W),
        height_(SCREEN_H),
        begun_(false),
        inFrame_(false) {}

  void begin(uint32_t spiHz = TFT_SPI_HZ) {
    spiHz_ = spiHz ? spiHz : TFT_SPI_HZ;
    rotation_ = TFT_INIT_ROT;
    inverted_ = TFT_INIT_INV;
    width_ = SCREEN_W;
    height_ = SCREEN_H;
    begun_ = true;
  }

  void setSpiHz(uint32_t hz) {
    if (hz) spiHz_ = hz;
  }

  void setRotation(uint8_t r) {
    rotation_ = (uint8_t)(r & 3);
    if (rotation_ & 1) {
      width_ = SCREEN_W;
      height_ = SCREEN_H;
    } else {
      width_ = TFT_PANEL_W;
      height_ = TFT_PANEL_H;
    }
  }

  void setInvert(bool inv) { inverted_ = inv; }

  void runColorBarTest() {}

  void startFrame() { inFrame_ = true; }

  void pushStrip(int16_t y, int16_t h, const uint16_t *pixelsBE) {
    (void)y;
    (void)h;
    (void)pixelsBE;
  }

  void endFrame() { inFrame_ = false; }

  int16_t width() const { return width_; }
  int16_t height() const { return height_; }
  uint32_t clockHz() const { return spiHz_; }
  uint8_t rotation() const { return rotation_; }
  bool inverted() const { return inverted_; }

private:
  uint32_t spiHz_;
  uint8_t rotation_;
  bool inverted_;
  int16_t width_;
  int16_t height_;
  bool begun_;
  bool inFrame_;
};

#endif  // ARDUINO

}  // namespace totoro
