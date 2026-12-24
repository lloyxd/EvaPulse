/*
  EvaPulse AVPlayer — ST7735S MJPEG renderer.
  SlowST7735 + setRotationKMR(2) + clearAllGRAM() keep the verified
  KMR1441_SPI V2 panel free of diagonal shift and leftover GRAM static.
*/
#pragma once

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <JPEGDEC.h>
#include <string.h>
#include "av_data.h"
#include "board_config.h"

class SlowST7735 : public Adafruit_ST7735 {
public:
  SlowST7735(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7735(cs, dc, rst), hz_(hz) {}

  // KMR1441_SPI V2 (ST7735S 0x7C89F0, GM=128x160):
  // Hardware column range is 0..127 (NOT 2..129!). Using _xstart=2 clamps XEND
  // at 127 (126px wide), which shifts every scanline +2px/row diagonally.
  void setRotationKMR(uint8_t r) {
    setRotation(r);
    switch (r & 3) {
      case 0: _xstart = 0;  _ystart = 32; break;  // MY=1, MX=1 (pins at bottom)
      case 1: _xstart = 32; _ystart = 0;  break;  // MY=1, MV=1
      case 2: _xstart = 0;  _ystart = 0;  break;  // MY=0, MX=0 (pins at top)
      case 3: _xstart = 0;  _ystart = 0;  break;  // MX=1, MV=1
    }
  }

  // Wipe the full 128x160 ST7735S GRAM black so no uninitialized static remains.
  void clearAllGRAM() {
    uint8_t oldX = _xstart, oldY = _ystart;
    _xstart = 0;
    _ystart = 0;
    startWrite();
    setAddrWindow(0, 0, 128, 160);
    writeColor(ST77XX_BLACK, 128UL * 160UL);
    endWrite();
    _xstart = oldX;
    _ystart = oldY;
  }

protected:
  void begin(uint32_t) override { Adafruit_ST7735::begin(hz_); }

private:
  uint32_t hz_;
};

class VideoEngine {
public:
  void begin() {
    SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
    tft_.initR(INITR_144GREENTAB);
    tft_.clearAllGRAM();
    tft_.setRotationKMR(2);
  }

  bool drawFrame(uint32_t frameIndex) {
    if (frameIndex >= AV_VIDEO_FRAMES) {
      frameIndex = AV_VIDEO_FRAMES - 1;
    }

    uint32_t startOff = pgm_read_dword(&av_video_offsets[frameIndex]);
    uint32_t endOff = pgm_read_dword(&av_video_offsets[frameIndex + 1]);
    int frameLen = (int)(endOff - startOff);
    if (frameLen <= 0) {
      return false;
    }

    uint32_t t0 = millis();
    int opened = jpeg_.openFLASH(av_video_mjpeg + startOff, frameLen, jpegDrawCallback);
    if (!opened) {
      return false;
    }

    jpeg_.setPixelType(RGB565_LITTLE_ENDIAN);
    int decoded = jpeg_.decode(0, 0, 0);
    jpeg_.close();
    if (!decoded) {
      return false;
    }

    tft_.drawRGBBitmap(0, 0, frameBuf_, AV_VIDEO_WIDTH, AV_VIDEO_HEIGHT);
    if (logFirstFrame_) {
      Serial.printf("Frame %lu: open=%d decode=%d err=%d %dx%d total=%lu ms\n",
                    (unsigned long)frameIndex, opened, decoded,
                    jpeg_.getLastError(), jpeg_.getWidth(), jpeg_.getHeight(),
                    (unsigned long)(millis() - t0));
      logFirstFrame_ = false;
    }
    return true;
  }

private:
  static int jpegDrawCallback(JPEGDRAW *pDraw) {
    const int copyW = pDraw->iWidthUsed;
    const int stride = pDraw->iWidth;
    for (int row = 0; row < pDraw->iHeight; row++) {
      int dstY = pDraw->y + row;
      if (dstY < 0 || dstY >= AV_VIDEO_HEIGHT) continue;
      int dstX = pDraw->x;
      int w = copyW;
      if (dstX < 0) {
        w += dstX;
        dstX = 0;
      }
      if (dstX + w > AV_VIDEO_WIDTH) w = AV_VIDEO_WIDTH - dstX;
      if (w <= 0) continue;
      memcpy(&frameBuf_[dstY * AV_VIDEO_WIDTH + dstX],
             &pDraw->pPixels[row * stride],
             (size_t)w * sizeof(uint16_t));
    }
    return 1;
  }

  SlowST7735 tft_{TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ};
  JPEGDEC jpeg_;
  bool logFirstFrame_ = true;

  // Full RGB565 framebuffer so each frame goes out in one drawRGBBitmap()
  // transfer with zero MCU-window misalignment or tearing.
  static uint16_t frameBuf_[AV_VIDEO_WIDTH * AV_VIDEO_HEIGHT];
};

uint16_t VideoEngine::frameBuf_[AV_VIDEO_WIDTH * AV_VIDEO_HEIGHT];
