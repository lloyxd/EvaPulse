/*
  PIN TEST  -  proves each wire actually carries a signal, using only a
  multimeter. No oscilloscope or logic analyser needed.

  Upload, then watch the Serial Monitor at 115200. Each control line is
  driven HIGH for 1.5 s, then LOW for 1.5 s, one pin at a time, and the
  active pin is printed. Put the multimeter between the named module pin
  and GND and confirm the reading follows.

  This catches the single most common pure-white-screen fault: a broken or
  floating A0/DC lead. If DC never moves, the panel reads every byte as a
  command byte, never receives data, and stays blank with backlight on.

  Wiring is identical to ledDisplay.ino.
*/

#include <SPI.h>

#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4

static const struct {
  const char *label;   // as printed on the module
  const char *note;    // ESP32 side
  uint8_t pin;
} kLines[] = {
    {"CS  (chip select)", "GPIO5", TFT_CS},
    {"A0  (DC / RS)", "GPIO2", TFT_DC},
    {"RESET (RST)", "GPIO4", TFT_RST},
    {"SDA (MOSI)", "GPIO23", TFT_MOSI},
    {"SCK (clock)", "GPIO18", TFT_SCLK},
};
static const uint8_t kLineCount = sizeof(kLines) / sizeof(kLines[0]);

void setup() {
  Serial.begin(115200);
  delay(400);

  Serial.println();
  Serial.println("=== TFT pin continuity test ===");
  Serial.println("Meter each module pin against GND. It should read ~3.3V HIGH,");
  Serial.println("then ~0V LOW, in step with the messages below.");
  Serial.println();

  // Leave the panel deasserted so it cannot respond to the noise.
  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
}

void loop() {
  for (uint8_t i = 0; i < kLineCount; i++) {
    pinMode(kLines[i].pin, OUTPUT);

    Serial.printf("[%u/%u] %s  ->  %s   : HIGH (3.3V)\n", i + 1, kLineCount,
                  kLines[i].label, kLines[i].note);
    digitalWrite(kLines[i].pin, HIGH);
    delay(1500);

    Serial.printf("[%u/%u] %s  ->  %s   : LOW  (0V)\n", i + 1, kLineCount,
                  kLines[i].label, kLines[i].note);
    digitalWrite(kLines[i].pin, LOW);
    delay(1500);
  }

  Serial.println();
  Serial.println("Cycle done. Any pin that does not move = that wire/joint.");
  Serial.println("Remember to re-flash ledDisplay.ino afterwards.");
  Serial.println();
}
