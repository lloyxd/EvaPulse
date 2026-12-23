#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include "board_config.h"
#include "radio_mode.h"

// ST7735S driver tuned for KMR1441_SPI V2 (RDDID 0x7C89F0, 128x160 GRAM)
class SlowST7735 : public Adafruit_ST7735 {
public:
  SlowST7735(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7735(cs, dc, rst), hz_(hz) {}

  void setRotationKMR(uint8_t r) {
    setRotation(r);
    switch (r & 3) {
      case 0: _xstart = 0;  _ystart = 32; break;
      case 1: _xstart = 32; _ystart = 0;  break;
      case 2: _xstart = 0;  _ystart = 0;  break;
      case 3: _xstart = 0;  _ystart = 0;  break;
    }
  }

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

static SlowST7735 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);

// Forward declarations supplied by radio modules
static String activeIpString();
extern volatile bool bleConnected;

static inline void initDisplay() {
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  tft.initR(INITR_144GREENTAB);
  tft.clearAllGRAM();
  tft.setRotationKMR(2);
}

static inline void showStatusScreen(const char *heading, const String &line1,
                                    const String &line2 = "", uint16_t accent = ST77XX_CYAN) {
  tft.fillScreen(ST77XX_BLACK);
  tft.fillRect(0, 0, SCREEN_W, 18, accent);
  tft.setTextWrap(false);
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_BLACK);
  tft.setCursor(4, 5);
  tft.print(heading);

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextWrap(true);
  tft.setCursor(4, 26);
  tft.println(line1);
  if (!line2.isEmpty()) {
    tft.setTextColor(0xAD55);
    tft.setCursor(4, 60);
    tft.println(line2);
  }
  if (radioMode == RADIO_WIFI) {
    tft.setTextColor(ST77XX_GREEN);
    tft.setCursor(4, 98);
    tft.print("WiFi: ");
    tft.println(activeIpString());
  } else {
    tft.setTextColor(ST77XX_MAGENTA);
    tft.setCursor(4, 98);
    tft.print("BLE: ");
    tft.print(bleConnected ? "connected" : "ready");
  }
  tft.setTextColor(0x7BEF);
  tft.setCursor(4, 114);
  tft.print("Hold BOOT: switch");
}
