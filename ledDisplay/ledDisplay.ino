/*
  1.44" 128x128 SPI TFT (ST7735S) bring-up test
  Target: ESP32 DevKit V1 (esp32:esp32:esp32, core 3.x)

  WHY THIS VERSION IS DIFFERENT FROM THE TUTORIAL SNIPPET
  -------------------------------------------------------
  1. Adafruit_ST77xx.cpp hardcodes  SPI_DEFAULT_FREQ = 32000000 (32 MHz).
     initR() has no clock argument, so the init sequence always runs at
     32 MHz unless you intercept it. ST7735S is only rated to about
     15 MHz on the wire, and 32 MHz over 20 cm dupont leads very often
     produces exactly one symptom: a lit but blank white panel.
     The SlowST7735 subclass below forces begin() to run at 8 MHz.

  2. The default SPI object is bound to the VSPI bus, but the pins are
     attached explicitly here so the wiring cannot silently drift.

  3. A reset pulse is driven and the screen is filled with a known colour
     FIRST, so a white screen can be told apart from an all-black or
     garbage screen (see the Serial output).
*/

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ---------------------------------------------------------------------
// Wiring: ESP32 DevKit V1 -> 1.44" module 8-pin header
//   display VCC  -> 3V3
//   display GND  -> GND
//   display CS   -> GPIO 5
//   display RESET-> GPIO 4
//   display A0/DC-> GPIO 2
//   display SDA  -> GPIO 23  (MOSI)
//   display SCK  -> GPIO 18  (SCK)
//   display LED  -> 3V3      (backlight, always on)
// ---------------------------------------------------------------------
#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4

// ST7735S is comfortable up to ~15 MHz; 8 MHz survives long jumper wires.
#define TFT_SPI_HZ 8000000UL

// Subclass only to make initR() run its command table at a safe clock.
class SlowST7735 : public Adafruit_ST7735 {
public:
  SlowST7735(int16_t cs, int16_t dc, int16_t rst, uint32_t hz)
      : Adafruit_ST7735(cs, dc, rst), hz_(hz) {}

protected:
  // commonInit() calls begin(), which dispatches here instead of using
  // the 32 MHz default.
  void begin(uint32_t) override { Adafruit_ST7735::begin(hz_); }

private:
  uint32_t hz_;
};

SlowST7735 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);

void drawTestPage() {
  tft.fillScreen(ST77XX_BLACK);

  // Full-width colour bars: if these appear, SPI data is getting through.
  uint16_t bars[6] = {ST77XX_RED,    ST77XX_GREEN,  ST77XX_BLUE,
                      ST77XX_YELLOW, ST77XX_CYAN,   ST77XX_MAGENTA};
  for (uint8_t i = 0; i < 6; i++) {
    tft.fillRect(0, i * 8, 128, 8, bars[i]);
  }

  // Corner markers identify orientation and prove the origin is correct.
  tft.fillRect(0, 0, 8, 8, ST77XX_WHITE);          // top-left
  tft.fillRect(120, 0, 8, 8, ST77XX_WHITE);        // top-right
  tft.fillRect(0, 120, 8, 8, ST77XX_WHITE);        // bottom-left
  tft.fillRect(120, 120, 8, 8, ST77XX_WHITE);      // bottom-right

  tft.drawRect(0, 0, 128, 128, ST77XX_WHITE);

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(16, 58);
  tft.print("ESP32");

  tft.setTextSize(1);
  tft.setCursor(8, 84);
  tft.print("1.44 128x128 OK");
  tft.setCursor(8, 96);
  tft.print("ST7735S @ 8MHz");
}

void setup() {
  Serial.begin(115200);
  delay(400);  // let USB-CDC come up so the first lines are not lost

  Serial.println();
  Serial.println("=== 1.44\" 128x128 TFT bring-up ===");
  Serial.printf("CS=%d DC=%d RST=%d SCK=%d MOSI=%d  SPI=%lu Hz\n", TFT_CS,
                TFT_DC, TFT_RST, TFT_SCLK, TFT_MOSI, (unsigned long)TFT_SPI_HZ);

  // Attach the bus pins ourselves. MISO/SS are -1: the module has no MISO
  // and CS is driven by the library, not by the hardware peripheral.
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  Serial.println("SPI bus started");

  Serial.println("Calling initR(INITR_144GREENTAB)...");
  tft.initR(INITR_144GREENTAB);
  Serial.println("initR returned");

  tft.setRotation(0);

  // Tell a completely silent panel from a wrong-colour one.
  tft.fillScreen(ST77XX_RED);
  delay(700);
  tft.fillScreen(ST77XX_GREEN);
  delay(700);
  tft.fillScreen(ST77XX_BLUE);
  delay(700);

  drawTestPage();

  Serial.println("Test page drawn.");
  Serial.println("Expect: red/green/blue flash, then colour bars + 4 corner");
  Serial.println("squares + 'ESP32'. Corner squares on the WRONG sides or in the");
  Serial.println("middle => offset/tab mismatch, not a dead panel.");
}

void loop() {
  // Slow blink of the border proves the sketch is still alive.
  static uint32_t last = 0;
  static bool on = false;
  if (millis() - last > 1000) {
    last = millis();
    on = !on;
    tft.drawRect(0, 0, 128, 128, on ? ST77XX_CYAN : ST77XX_WHITE);
  }
}
