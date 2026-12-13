/*
  DRIVER PROBE  -  run this when nothing else works.

  Tronic.lk states the driver IC on this module "can occasionally vary by
  batch". A 128x128 panel in this form factor is almost always ST7735S, but
  ST7789-128x128 modules also exist and are indistinguishable by eye.
  Sending ST7735 init to an ST7789 (or vice versa) produces a backlit blank
  screen, which is exactly the symptom being chased.

  Procedure: upload, open Serial Monitor at 115200, answer the prompts.
    y = the screen turned RED      n = it stayed white/blank
  The sketch reports which driver matched.

  Wiring is identical to ledDisplay.ino.
*/

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Adafruit_ST7789.h>

#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4

#define TFT_SPI_HZ 8000000UL

// Both drivers get an 8 MHz begin() so the init tables run in spec.
class SlowST7735 : public Adafruit_ST7735 {
public:
  SlowST7735(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7735(cs, dc, rst), hz_(hz) {}

protected:
  void begin(uint32_t) override { Adafruit_ST77xx::begin(hz_); }

private:
  uint32_t hz_;
};

class SlowST7789 : public Adafruit_ST7789 {
public:
  SlowST7789(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7789(cs, dc, rst), hz_(hz) {}

protected:
  void begin(uint32_t) override { Adafruit_ST77xx::begin(hz_); }

private:
  uint32_t hz_;
};

SlowST7735 tft7735(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);
SlowST7789 tft7789(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);

// Reads one line from Serial, returns 'y', 'n', or 0 on timeout.
static char askYesNo(const char *prompt, uint32_t timeoutMs = 60000) {
  Serial.println(prompt);
  Serial.print("> ");
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    if (Serial.available()) {
      char c = (char)Serial.read();
      if (c == 'y' || c == 'Y') {
        Serial.println("y");
        return 'y';
      }
      if (c == 'n' || c == 'N') {
        Serial.println("n");
        return 'n';
      }
    }
  }
  Serial.println("(timeout)");
  return 0;
}

static void flashColour(Adafruit_GFX &g, uint16_t colour, uint16_t ms) {
  g.fillScreen(colour);
  delay(ms);
}

void setup() {
  Serial.begin(115200);
  delay(400);

  Serial.println();
  Serial.println("=== TFT driver probe ===");
  Serial.printf("CS=%d DC=%d RST=%d SCK=%d MOSI=%d  SPI=%lu Hz\n", TFT_CS,
                TFT_DC, TFT_RST, TFT_SCLK, TFT_MOSI, (unsigned long)TFT_SPI_HZ);

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);

  // --- Attempt 1: ST7735S, the expected part -------------------------
  Serial.println("\nAttempt 1: ST7735S / INITR_144GREENTAB");
  tft7735.initR(INITR_144GREENTAB);
  tft7735.setRotation(0);
  flashColour(tft7735, ST77XX_RED, 1200);
  flashColour(tft7735, ST77XX_BLUE, 800);

  if (askYesNo("Did the screen flash RED then BLUE? (y/n)") == 'y') {
    Serial.println("RESULT: ST7735S confirmed. Use ledDisplay.ino as-is.");
    return;
  }

  // --- Attempt 2: ST7789 128x128 -------------------------------------
  Serial.println("\nAttempt 2: ST7789 128x128");
  tft7789.init(128, 128);
  tft7789.setRotation(0);
  flashColour(tft7789, ST77XX_RED, 1200);
  flashColour(tft7789, ST77XX_BLUE, 800);

  if (askYesNo("Did the screen flash RED then BLUE? (y/n)") == 'y') {
    Serial.println("RESULT: panel is ST7789, not ST7735. Switch the sketch to");
    Serial.println("        Adafruit_ST7789 + tft.init(128,128).");
    Serial.println("        Note that the module may need offsets 2,1 as well.");
    return;
  }

  // --- Neither driver produced output -------------------------------
  Serial.println();
  Serial.println("RESULT: no driver produced a visible change.");
  Serial.println("The panel is not receiving valid SPI, or is not powered/DOA.");
  Serial.println("Work through, in this order:");
  Serial.println("  1. Feed module VCC from VIN (5V), not 3V3. The onboard");
  Serial.println("     AMS1117 needs headroom; 3.3V in gives ~2.6V out and the");
  Serial.println("     controller will not latch commands. Backlight still lights,");
  Serial.println("     so the screen looks white.");
  Serial.println("  2. Meter continuity SCK->GPIO18, SDA->GPIO23, CS->GPIO5,");
  Serial.println("     A0/DC->GPIO2, RESET->GPIO4. A floating DC line alone");
  Serial.println("     gives a perfect white screen.");
  Serial.println("  3. Confirm the header silkscreen: some modules label the");
  Serial.println("     backlight pin LED/BLK and the data pin SDA/DIN.");
  Serial.println("  4. If a logic analyser is available, you should see 200+ bytes");
  Serial.println("     on MOSI during setup. No traffic = wiring/CS problem.");
}

void loop() {}
