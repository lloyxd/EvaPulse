/*
  KMR1441_SPI V2 — Chip ID Reader + Software-SPI Multi-Driver Probe
  Target: ESP32 DevKit V1

  Because KMR1441_SPI V2 routes SDA directly to the TFT glass with no
  unidirectional buffer, the display controller can talk BACK over SDA
  when we send read commands (0x04 RDDID, 0xDA/0xDB/0xDC, 0x09 RDDST).

  What Serial Monitor (115200 baud) tells you immediately:
    - Non-zero, non-FF ID (e.g. 7C 89 F0 = ST7735S, 54 80 66 = ILI9163C,
      85 85 52 = ST7789, 00 91 06 = GC9106):
        Wiring, power, and reset are GOOD — and we know the exact IC.
    - All 00 or all FF (or identical to pull-up/pull-down):
        The controller is NOT responding -> wiring mismatch on ESP32 side,
        bad jumper wire, wrong board/GPIO, or power/dead display.

  After reading the ID, it uses slow bit-banged software SPI (~250 kHz) to
  test ST7735S, ILI9163C, ST7789, and GC9106 in turn and fills the screen
  RED -> GREEN -> BLUE for each.
*/

#include <Arduino.h>

#define TFT_SCK  18
#define TFT_SDA  23
#define TFT_CS    5
#define TFT_DC    2   // Display "A0"
#define TFT_RST   4   // Display "RESET"

static inline void clkDelay() { delayMicroseconds(4); }

static void hardReset() {
  pinMode(TFT_RST, OUTPUT);
  digitalWrite(TFT_RST, HIGH);
  delay(50);
  digitalWrite(TFT_RST, LOW);
  delay(100);
  digitalWrite(TFT_RST, HIGH);
  delay(200);
}

static void swWriteByte(uint8_t b) {
  pinMode(TFT_SDA, OUTPUT);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(TFT_SCK, LOW);
    digitalWrite(TFT_SDA, (b >> i) & 1);
    clkDelay();
    digitalWrite(TFT_SCK, HIGH);
    clkDelay();
  }
  digitalWrite(TFT_SCK, LOW);
}

static uint8_t swReadByte() {
  uint8_t v = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(TFT_SCK, LOW);
    clkDelay();
    digitalWrite(TFT_SCK, HIGH);
    if (digitalRead(TFT_SDA)) v |= (1 << i);
    clkDelay();
  }
  digitalWrite(TFT_SCK, LOW);
  return v;
}

static uint32_t readReg(uint8_t cmd, uint8_t nBytes, bool dummyClock,
                        uint8_t sdaInputMode) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, LOW);
  swWriteByte(cmd);

  pinMode(TFT_SDA, sdaInputMode);
  digitalWrite(TFT_DC, HIGH);

  if (dummyClock) {
    digitalWrite(TFT_SCK, LOW);
    clkDelay();
    digitalWrite(TFT_SCK, HIGH);
    clkDelay();
    digitalWrite(TFT_SCK, LOW);
  }

  uint32_t result = 0;
  for (uint8_t i = 0; i < nBytes; i++) {
    result = (result << 8) | swReadByte();
  }
  digitalWrite(TFT_CS, HIGH);
  pinMode(TFT_SDA, OUTPUT);
  return result;
}

static void sendCmd(uint8_t cmd, const uint8_t *data = nullptr,
                    uint8_t len = 0) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, LOW);
  swWriteByte(cmd);
  if (len && data) {
    digitalWrite(TFT_DC, HIGH);
    for (uint8_t i = 0; i < len; i++) {
      swWriteByte(data[i]);
    }
  }
  digitalWrite(TFT_CS, HIGH);
}

static void fill128(uint16_t color, uint8_t colOff = 0, uint8_t rowOff = 0) {
  uint8_t caset[4] = {0, colOff, 0, (uint8_t)(colOff + 127)};
  uint8_t raset[4] = {0, rowOff, 0, (uint8_t)(rowOff + 127)};
  sendCmd(0x2A, caset, 4);
  sendCmd(0x2B, raset, 4);

  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, LOW);
  swWriteByte(0x2C);
  digitalWrite(TFT_DC, HIGH);
  uint8_t hi = color >> 8;
  uint8_t lo = color & 0xFF;
  for (uint32_t p = 0; p < 128UL * 128UL; p++) {
    swWriteByte(hi);
    swWriteByte(lo);
  }
  digitalWrite(TFT_CS, HIGH);
}

static void probeIDs(const char *label, uint8_t inputMode) {
  uint32_t rddid = readReg(0x04, 3, true, inputMode);
  uint32_t rddst = readReg(0x09, 4, true, inputMode);
  uint8_t id1 = (uint8_t)readReg(0xDA, 1, false, inputMode);
  uint8_t id2 = (uint8_t)readReg(0xDB, 1, false, inputMode);
  uint8_t id3 = (uint8_t)readReg(0xDC, 1, false, inputMode);
  Serial.printf("  [%s] RDDID(0x04)=0x%06lX  RDID1..3=0x%02X 0x%02X 0x%02X  "
                "RDDST(0x09)=0x%08lX\n",
                label, (unsigned long)rddid, id1, id2, id3,
                (unsigned long)rddst);
}

static void tryMinimalInit(const char *name, uint8_t madctl, bool invOn,
                           bool isILI9163) {
  Serial.printf("\n--- Software-SPI test: %s ---\n", name);
  hardReset();
  sendCmd(0x01);  // SWRESET
  delay(150);
  sendCmd(0x11);  // SLPOUT
  delay(200);

  if (isILI9163) {
    uint8_t p1[2] = {0x0A, 0x02};
    uint8_t p2[1] = {0x02};
    uint8_t vm[2] = {0x50, 0x63};
    uint8_t vo[1] = {0x00};
    sendCmd(0xC0, p1, 2);
    sendCmd(0xC1, p2, 1);
    sendCmd(0xC5, vm, 2);
    sendCmd(0xC7, vo, 1);
  }

  uint8_t colmod[1] = {0x05};  // 16-bit RGB565
  sendCmd(0x3A, colmod, 1);
  delay(10);

  sendCmd(0x36, &madctl, 1);
  sendCmd(invOn ? 0x21 : 0x20);  // INVON / INVOFF
  sendCmd(0x13);                 // NORON
  delay(10);
  sendCmd(0x29);                 // DISPON
  delay(100);

  Serial.println("  Filling RED -> GREEN -> BLUE (watch the screen)...");
  fill128(0xF800, 2, 3);  // RED
  delay(800);
  fill128(0x07E0, 2, 3);  // GREEN
  delay(800);
  fill128(0x001F, 2, 3);  // BLUE
  delay(800);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(TFT_CS, OUTPUT);
  pinMode(TFT_DC, OUTPUT);
  pinMode(TFT_SCK, OUTPUT);
  pinMode(TFT_SDA, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_SCK, LOW);
  digitalWrite(TFT_SDA, LOW);

  Serial.println();
  Serial.println("=== KMR1441_SPI V2 Chip ID & Soft-SPI Probe ===");
  Serial.printf("Pins: CS=%d  RST=%d  DC(A0)=%d  SDA=%d  SCK=%d\n", TFT_CS,
                TFT_RST, TFT_DC, TFT_SDA, TFT_SCK);

  hardReset();
  Serial.println("Reading chip ID over bidirectional SDA:");
  probeIDs("INPUT_PULLDOWN", INPUT_PULLDOWN);
  probeIDs("INPUT_PULLUP  ", INPUT_PULLUP);
  Serial.println("  (If PULLDOWN reads all 00 AND PULLUP reads all FF,");
  Serial.println("   the display controller is NOT driving SDA at all ->");
  Serial.println("   check ESP32 wiring, jumper wires, or VCC=5V/VIN.)");

  tryMinimalInit("Generic ST7735S / ST7789 (INVOFF)", 0xC8, false, false);
  tryMinimalInit("ST7789 / IPS variant (INVON)", 0x00, true, false);
  tryMinimalInit("ILI9163C init", 0x08, false, true);

  Serial.println("\nProbe complete. Paste this entire Serial output back.");
}

void loop() {}
