/*
  ST7735 TAB / OFFSET SWEEP  -  use when the panel lights but the image is
  shifted, wrapped, cut off, or the wrong colour.

  Upload, open Serial Monitor at 115200, and send a single character to
  advance to the next variant. Note the number where the image is correct,
  then put that variant into your real sketch.

  Wiring is identical to ledDisplay.ino.
*/

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4

#define TFT_SPI_HZ 8000000UL

class SlowST7735 : public Adafruit_ST7735 {
public:
  SlowST7735(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7735(cs, dc, rst), hz_(hz) {}

  // setColRowStart() is protected in Adafruit_ST77xx, so expose it here.
  void applyOffset(int8_t col, int8_t row) { setColRowStart(col, row); }

protected:
  void begin(uint32_t) override { Adafruit_ST77xx::begin(hz_); }

private:
  uint32_t hz_;
};

SlowST7735 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);

// A reference pattern whose every edge is meaningful:
//  - 1px border hugging the glass
//  - crosshair at exact centre (64,64)
//  - red square flush to top-left, blue flush to bottom-right
//  - "1".."4" in the four quadrants
void drawReference(uint8_t variant, const char *label) {
  tft.fillScreen(ST77XX_BLACK);
  tft.drawRect(0, 0, tft.width(), tft.height(), ST77XX_WHITE);

  tft.fillRect(0, 0, 10, 10, ST77XX_RED);
  tft.fillRect(tft.width() - 10, tft.height() - 10, 10, 10, ST77XX_BLUE);

  int16_t cx = tft.width() / 2;
  int16_t cy = tft.height() / 2;
  tft.drawFastHLine(0, cy, tft.width(), ST77XX_GREEN);
  tft.drawFastVLine(cx, 0, tft.height(), ST77XX_GREEN);

  tft.setTextColor(ST77XX_YELLOW);
  tft.setTextSize(2);
  tft.setCursor(6, 16);
  tft.print("1");
  tft.setCursor(tft.width() - 18, 16);
  tft.print("2");
  tft.setCursor(6, tft.height() - 30);
  tft.print("3");
  tft.setCursor(tft.width() - 18, tft.height() - 30);
  tft.print("4");

  tft.setTextSize(1);
  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(4, cy + 4);
  tft.print(label);

  Serial.printf("#%u  %s  (%dx%d)\n", variant, label, tft.width(),
                tft.height());
}

void setup() {
  Serial.begin(115200);
  delay(400);

  Serial.println();
  Serial.println("=== ST7735 tab sweep ===");
  Serial.println("Send any character to advance.");

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);

  tft.initR(INITR_144GREENTAB);
  tft.setRotation(0);
  drawReference(1, "144GREENTAB");
}

void loop() {
  if (!Serial.available()) {
    return;
  }
  Serial.read();

  static uint8_t step = 1;
  step = (step % 8) + 1;

  // Re-init each time: tab choice changes memory offsets, so a bare
  // setRotation() is not enough.
  switch (step) {
  case 2:
    tft.initR(INITR_BLACKTAB);
    tft.setRotation(0);
    drawReference(2, "BLACKTAB");
    break;
  case 3:
    tft.initR(INITR_REDTAB);
    tft.setRotation(0);
    drawReference(3, "REDTAB");
    break;
  case 4:
    tft.initR(INITR_GREENTAB);
    tft.setRotation(0);
    drawReference(4, "GREENTAB");
    break;
  case 5:
    // 144GREENTAB with offsets nudged by hand: some batches sit 1-2px off.
    // setRotation() must run *after* the offsets are applied, because that is
    // where _xstart/_ystart are derived from _colstart/_rowstart.
    tft.initR(INITR_144GREENTAB);
    tft.applyOffset(0, 0);
    tft.setRotation(0);
    drawReference(5, "144 +0,0");
    break;
  case 6:
    tft.initR(INITR_144GREENTAB);
    tft.applyOffset(2, 1);
    tft.setRotation(0);
    drawReference(6, "144 +2,1");
    break;
  case 7:
    tft.initR(INITR_144GREENTAB);
    tft.setRotation(0);
    tft.invertDisplay(true);
    drawReference(7, "144 INV");
    break;
  default:
    tft.initR(INITR_144GREENTAB);
    tft.setRotation(0);
    tft.invertDisplay(false);
    drawReference(1, "144GREENTAB");
    step = 1;
    break;
  }
}
