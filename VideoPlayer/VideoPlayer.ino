/*
  EvaPulse SPI TFT Video Player (Multi-Clip MJPEG from internal flash)
  Supports:
    - 2.0" 240x320 ST7789V SPI TFT (Unvision M200T-RGB-7-V1.0, default)
      Uses a dual-core pipeline on ESP32 (Core 0 decodes JPEG MCU tiles while
      Core 1 streams them to SPI inside a single transaction per frame).
    - 1.44" 128x128 ST7735S SPI TFT (KMR1441_SPI V2)

  ARDUINO IDE SETTINGS REQUIRED (ESP32 DevKit V1):
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Wiring (ESP32 DevKit V1 -> M200T-RGB-7-V1.0):
    CS   -> GPIO 5
    DC   -> GPIO 2
    RST  -> GPIO 4
    SDA  -> GPIO 23 (MOSI)
    SCL  -> GPIO 18 (SCLK)
    VCC  -> 3V3 (or VIN 5V if dim/blank due to onboard LDO Q1)
    GND  -> GND
    BOOT -> Onboard BOOT button (GPIO 0) to cycle animations

  Serial Commands (115200 baud):
    next | prev | clip <1..N> | rot <0..3> | inv <0|1> | spi <MHz> | test | info
*/

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <JPEGDEC.h>
#include "display_config.h"
#include "video_data.h"

#if defined(DISPLAY_ST7789_240X320)
#include <Adafruit_ST7789.h>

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

TunedST7789 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);

// Dual-core JPEG decode (Core 0) -> SPI pixel stream (Core 1) tile ring.
// Each MCU strip block from 320x240 4:2:0 JPEG is at most 128x16 = 2048 px.
static constexpr uint8_t  TILE_SLOTS       = 4;
static constexpr size_t   TILE_MAX_PIXELS  = 4096;  // 8 KB per slot (32 KB total)
static constexpr uint8_t  TILE_END_SENTINEL = 0xFF;

struct DecodeTile {
  int16_t  x;
  int16_t  y;
  int16_t  w;
  int16_t  wUsed;
  int16_t  h;
  uint16_t pixels[TILE_MAX_PIXELS];
};

static DecodeTile tileRing[TILE_SLOTS];
static QueueHandle_t tileFreeQ  = nullptr;
static QueueHandle_t tileReadyQ = nullptr;
static SemaphoreHandle_t decodeStartSem = nullptr;

static const uint8_t * volatile reqFramePtr = nullptr;
static volatile int reqFrameLen = 0;
static volatile int resOpened = 0;
static volatile int resDecoded = 0;
static volatile int resErr = 0;
static volatile int resW = 0;
static volatile int resH = 0;

#elif defined(DISPLAY_ST7735_128X128)
#include <Adafruit_ST7735.h>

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

  void setClockHz(uint32_t hz) {
    hz_ = hz;
    setSPISpeed(hz_);
  }

  uint32_t clockHz() const { return hz_; }

protected:
  void begin(uint32_t) override { Adafruit_ST7735::begin(hz_); }

private:
  uint32_t hz_;
};

SlowST7735 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);
static uint16_t frameBuf[VIDEO_WIDTH * VIDEO_HEIGHT];
#else
#error "Select DISPLAY_ST7789_240X320 or DISPLAY_ST7735_128X128 in display_config.h"
#endif

static JPEGDEC jpeg;

static uint32_t currentClip = 0;
static uint32_t clipFrame = 0;
static uint32_t nextFrameMs = 0;
static uint32_t frameIntervalMs = 1000UL / VIDEO_FPS;
static uint32_t lastFrameDrawMs = 0;
static bool logCallbacks = true;
static uint8_t currentRotation = 0;
static bool currentInvert = TFT_INIT_INV;
static int16_t drawOffX = 0;
static int16_t drawOffY = 0;

static volatile bool bootBtnPressed = false;
static bool btnCooldownActive = false;
static uint32_t lastSwitchMs = 0;
static uint32_t btnHighSinceMs = 0;
static constexpr uint32_t BTN_MIN_SWITCH_MS = 200;
static constexpr uint32_t BTN_RELEASE_STABLE_MS = 50;

static String serialLine;

void IRAM_ATTR onBootBtnFall() {
  bootBtnPressed = true;
}

static void updateDrawOffsets() {
  drawOffX = (tft.width() - (int16_t)VIDEO_WIDTH) / 2;
  drawOffY = (tft.height() - (int16_t)VIDEO_HEIGHT) / 2;
}

static void applyRotation(uint8_t r) {
  currentRotation = r & 3;
#if defined(DISPLAY_ST7789_240X320)
  tft.setRotation(currentRotation);
#else
  tft.setRotationKMR(currentRotation);
#endif
  updateDrawOffsets();
  tft.fillScreen(ST77XX_BLACK);
}

static void runColorBarTest() {
  int16_t w = tft.width();
  int16_t h = tft.height();
  int16_t bw = w / 4;
  tft.fillRect(0, 0, bw, h, ST77XX_RED);
  tft.fillRect(bw, 0, bw, h, ST77XX_GREEN);
  tft.fillRect(bw * 2, 0, bw, h, ST77XX_BLUE);
  tft.fillRect(bw * 3, 0, w - bw * 3, h, ST77XX_WHITE);
  delay(600);
  tft.fillScreen(ST77XX_BLACK);
}

static void initDisplay(uint32_t spiHz) {
  SPI.end();
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  tft.setClockHz(spiHz);
#if defined(DISPLAY_ST7789_240X320)
  // Run panel init at 8 MHz for reliable command latching, then switch to
  // target high-speed pixel clock for smooth video streaming.
  tft.setClockHz(min(spiHz, 8000000UL));
  tft.init(TFT_PANEL_W, TFT_PANEL_H, SPI_MODE0);
  tft.setClockHz(spiHz);
  tft.invertDisplay(currentInvert);
  applyRotation(currentRotation);
#else
  tft.initR(INITR_144GREENTAB);
  tft.clearAllGRAM();
  tft.invertDisplay(currentInvert);
  applyRotation(currentRotation);
#endif
}

static void printInfo() {
  const VideoClip &clip = video_clips[currentClip];
  Serial.printf("Info: clip=%lu/%u [%s] (%lu frames @ %u fps) | video=%dx%d | "
                "screen=%dx%d rot=%u inv=%d spi=%.1fMHz | lastFrame=%lu ms | freeHeap=%lu B\n",
                (unsigned long)(currentClip + 1), (unsigned)VIDEO_CLIP_COUNT,
                clip.name, (unsigned long)clip.frameCount, (unsigned)clip.fps,
                VIDEO_WIDTH, VIDEO_HEIGHT, tft.width(), tft.height(),
                (unsigned)currentRotation, currentInvert ? 1 : 0,
                tft.clockHz() / 1e6f, (unsigned long)lastFrameDrawMs,
                (unsigned long)ESP.getFreeHeap());
}

static void selectClip(uint32_t idx, uint32_t now) {
  currentClip = idx % VIDEO_CLIP_COUNT;
  clipFrame = 0;
  uint16_t fps = video_clips[currentClip].fps;
  frameIntervalMs = (fps > 0) ? (1000UL / fps) : (1000UL / VIDEO_FPS);
  nextFrameMs = now;
  logCallbacks = true;
  Serial.printf("Clip %lu/%u: %s (%lu frames @ %u fps)\n",
                (unsigned long)(currentClip + 1), (unsigned)VIDEO_CLIP_COUNT,
                video_clips[currentClip].name,
                (unsigned long)video_clips[currentClip].frameCount,
                (unsigned)fps);
}

static bool pollBootButton(uint32_t now) {
  if (btnCooldownActive) {
    bootBtnPressed = false;
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      btnHighSinceMs = 0;
    } else {
      if (btnHighSinceMs == 0) {
        btnHighSinceMs = now;
      }
      if ((now - btnHighSinceMs) >= BTN_RELEASE_STABLE_MS &&
          (now - lastSwitchMs) >= BTN_MIN_SWITCH_MS) {
        btnCooldownActive = false;
        btnHighSinceMs = 0;
        bootBtnPressed = false;
      }
    }
    return false;
  }

  if (bootBtnPressed) {
    bootBtnPressed = false;
    btnCooldownActive = true;
    lastSwitchMs = now;
    btnHighSinceMs = 0;
    return true;
  }
  return false;
}

#if defined(DISPLAY_ST7789_240X320)
static int jpegDecodeToRingCallback(JPEGDRAW *pDraw) {
  size_t pxCount = (size_t)pDraw->iWidth * (size_t)pDraw->iHeight;
  if (pxCount == 0 || pxCount > TILE_MAX_PIXELS) {
    return 1;
  }
  uint8_t slot = 0;
  xQueueReceive(tileFreeQ, &slot, portMAX_DELAY);
  DecodeTile &tile = tileRing[slot];
  tile.x = pDraw->x;
  tile.y = pDraw->y;
  tile.w = pDraw->iWidth;
  tile.wUsed = pDraw->iWidthUsed;
  tile.h = pDraw->iHeight;
  memcpy(tile.pixels, pDraw->pPixels, pxCount * sizeof(uint16_t));
  xQueueSend(tileReadyQ, &slot, portMAX_DELAY);
  return 1;
}

static void jpegDecodeTask(void *) {
  for (;;) {
    xSemaphoreTake(decodeStartSem, portMAX_DELAY);
    const uint8_t *ptr = reqFramePtr;
    int len = reqFrameLen;
    int opened = jpeg.openFLASH((uint8_t *)ptr, len, jpegDecodeToRingCallback);
    int decoded = 0;
    if (opened) {
      jpeg.setPixelType(RGB565_BIG_ENDIAN);
      decoded = jpeg.decode(0, 0, 0);
      resErr = jpeg.getLastError();
      resW = jpeg.getWidth();
      resH = jpeg.getHeight();
      jpeg.close();
    } else {
      resErr = jpeg.getLastError();
      resW = 0;
      resH = 0;
    }
    resOpened = opened;
    resDecoded = decoded;
    uint8_t done = TILE_END_SENTINEL;
    xQueueSend(tileReadyQ, &done, portMAX_DELAY);
  }
}

static void drawTileToDisplay(const DecodeTile &tile) {
  int16_t srcX = 0;
  int16_t srcY = 0;
  int16_t dstX = drawOffX + tile.x;
  int16_t dstY = drawOffY + tile.y;
  int16_t w = tile.wUsed;
  int16_t h = tile.h;

  if (dstX < 0) { srcX = -dstX; w -= srcX; dstX = 0; }
  if (dstY < 0) { srcY = -dstY; h -= srcY; dstY = 0; }
  if (dstX + w > tft.width())  w = tft.width() - dstX;
  if (dstY + h > tft.height()) h = tft.height() - dstY;
  if (w <= 0 || h <= 0) return;

  tft.setAddrWindow(dstX, dstY, w, h);
  if (srcX == 0 && srcY == 0 && w == tile.w) {
    tft.writePixels((uint16_t *)tile.pixels, (uint32_t)w * (uint32_t)h, true, true);
  } else {
    for (int16_t row = 0; row < h; row++) {
      tft.writePixels((uint16_t *)&tile.pixels[(srcY + row) * tile.w + srcX],
                      (uint32_t)w, true, true);
    }
  }
}
#else
static int jpegDrawCallback(JPEGDRAW *pDraw) {
  if (logCallbacks) {
    Serial.printf("  cb: x=%d y=%d w=%d wUsed=%d h=%d px0=0x%04X\n",
                  pDraw->x, pDraw->y, pDraw->iWidth, pDraw->iWidthUsed,
                  pDraw->iHeight, pDraw->pPixels[0]);
  }
  const int copyW = pDraw->iWidthUsed;
  const int stride = pDraw->iWidth;
  for (int row = 0; row < pDraw->iHeight; row++) {
    int dstY = pDraw->y + row;
    if (dstY < 0 || dstY >= VIDEO_HEIGHT) continue;
    int dstX = pDraw->x;
    int w = copyW;
    if (dstX < 0) { w += dstX; dstX = 0; }
    if (dstX + w > VIDEO_WIDTH) w = VIDEO_WIDTH - dstX;
    if (w <= 0) continue;
    memcpy(&frameBuf[dstY * VIDEO_WIDTH + dstX],
           &pDraw->pPixels[row * stride],
           (size_t)w * sizeof(uint16_t));
  }
  return 1;
}
#endif

static void handleSerialCommand(String cmd, uint32_t now) {
  cmd.trim();
  if (cmd.length() == 0) return;

  if (cmd.equalsIgnoreCase("next")) {
    selectClip(currentClip + 1, now);
  } else if (cmd.equalsIgnoreCase("prev")) {
    selectClip((currentClip + VIDEO_CLIP_COUNT - 1) % VIDEO_CLIP_COUNT, now);
  } else if (cmd.startsWith("clip ")) {
    int idx = cmd.substring(5).toInt();
    if (idx >= 1 && idx <= VIDEO_CLIP_COUNT) {
      selectClip((uint32_t)(idx - 1), now);
    } else {
      Serial.printf("clip must be 1..%u\n", (unsigned)VIDEO_CLIP_COUNT);
    }
  } else if (cmd.startsWith("rot ")) {
    int r = cmd.substring(4).toInt();
    applyRotation((uint8_t)r);
    Serial.printf("Rotation set to %u (%dx%d)\n",
                  (unsigned)currentRotation, tft.width(), tft.height());
  } else if (cmd.startsWith("inv ")) {
    currentInvert = (cmd.substring(4).toInt() != 0);
    tft.invertDisplay(currentInvert);
    Serial.printf("Invert set to %d\n", currentInvert ? 1 : 0);
  } else if (cmd.startsWith("spi ")) {
    float mhz = cmd.substring(4).toFloat();
    if (mhz >= 1.0f && mhz <= 40.0f) {
      uint32_t hz = (uint32_t)(mhz * 1000000.0f);
      initDisplay(hz);
      Serial.printf("SPI clock set to %.1f MHz (re-initialized)\n", hz / 1e6f);
    } else {
      Serial.println("spi must be 1..40 (MHz)");
    }
  } else if (cmd.equalsIgnoreCase("test")) {
    Serial.println("Running RGB+White color bar test...");
    runColorBarTest();
  } else if (cmd.equalsIgnoreCase("info")) {
    printInfo();
  } else {
    Serial.println("Commands: next | prev | clip <1..N> | rot <0..3> | inv <0|1> | spi <MHz> | test | info");
  }
}

static void pollSerial(uint32_t now) {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      handleSerialCommand(serialLine, now);
      serialLine = "";
    } else if (serialLine.length() < 64) {
      serialLine += c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
#if defined(DISPLAY_ST7789_240X320)
  Serial.println("=== EvaPulse 2.0\" ST7789V (240x320) Dual-Core Video Player ===");
  currentRotation = (VIDEO_WIDTH > VIDEO_HEIGHT) ? 1 : 0;
#else
  Serial.println("=== EvaPulse 1.44\" ST7735S (128x128) Video Player ===");
  currentRotation = 2;
#endif
  Serial.printf("Pins: CS=%d DC=%d RST=%d MOSI(SDA)=%d SCLK(SCL)=%d BOOT=%d\n",
                TFT_CS, TFT_DC, TFT_RST, TFT_MOSI, TFT_SCLK, BOOT_BTN_PIN);
  Serial.printf("Video: %dx%d | Clips: %u | Total frames: %u (%lu bytes)\n",
                VIDEO_WIDTH, VIDEO_HEIGHT, (unsigned)VIDEO_CLIP_COUNT,
                (unsigned)VIDEO_FRAME_COUNT, (unsigned long)VIDEO_TOTAL_BYTES);
  Serial.printf("Press BOOT button (GPIO %d) to switch animations.\n", BOOT_BTN_PIN);
  Serial.println("Serial commands: next | prev | clip <1..N> | rot <0..3> | inv <0|1> | spi <MHz> | test | info");

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BOOT_BTN_PIN), onBootBtnFall, FALLING);

#if defined(DISPLAY_ST7789_240X320)
  tileFreeQ = xQueueCreate(TILE_SLOTS, sizeof(uint8_t));
  tileReadyQ = xQueueCreate(TILE_SLOTS + 1, sizeof(uint8_t));
  decodeStartSem = xSemaphoreCreateBinary();
  for (uint8_t i = 0; i < TILE_SLOTS; i++) {
    xQueueSend(tileFreeQ, &i, 0);
  }
  xTaskCreatePinnedToCore(jpegDecodeTask, "jpegDec", 8192, nullptr, 2, nullptr, 0);
#endif

  initDisplay(TFT_SPI_HZ);
  runColorBarTest();

  selectClip(0, millis());
  printInfo();
}

void loop() {
  uint32_t now = millis();

  pollSerial(now);

  if (VIDEO_CLIP_COUNT > 1 && pollBootButton(now)) {
    selectClip(currentClip + 1, now);
  }

  if ((int32_t)(now - nextFrameMs) < 0) {
    return;
  }
  // Keep steady cadence without drift or runaway catch-up bursts.
  nextFrameMs += frameIntervalMs;
  if ((int32_t)(now - nextFrameMs) > (int32_t)(frameIntervalMs * 2)) {
    nextFrameMs = now + frameIntervalMs;
  }

  const VideoClip &clip = video_clips[currentClip];
  uint32_t frameIndex = clip.startFrame + clipFrame;

  uint32_t startOff = pgm_read_dword(&video_frame_offsets[frameIndex]);
  uint32_t endOff = pgm_read_dword(&video_frame_offsets[frameIndex + 1]);
  int frameLen = (int)(endOff - startOff);

  uint32_t t0 = millis();
#if defined(DISPLAY_ST7789_240X320)
  reqFramePtr = video_mjpeg + startOff;
  reqFrameLen = frameLen;
  xSemaphoreGive(decodeStartSem);

  // Hold one SPI transaction across the entire frame while Core 0 decodes
  // upcoming MCU tiles in parallel.
  tft.startWrite();
  uint8_t slot = 0;
  while (xQueueReceive(tileReadyQ, &slot, portMAX_DELAY) == pdTRUE) {
    if (slot == TILE_END_SENTINEL) {
      break;
    }
    drawTileToDisplay(tileRing[slot]);
    xQueueSend(tileFreeQ, &slot, portMAX_DELAY);
  }
  tft.endWrite();

  lastFrameDrawMs = millis() - t0;
  if (logCallbacks) {
    Serial.printf("Frame %lu: open=%d decode=%d err=%d %dx%d total=%lu ms (dual-core @ %.1f MHz)\n",
                  (unsigned long)frameIndex, resOpened, resDecoded,
                  resErr, resW, resH, (unsigned long)lastFrameDrawMs,
                  tft.clockHz() / 1e6f);
    logCallbacks = false;
  }
#else
  int opened = jpeg.openFLASH((uint8_t *)(video_mjpeg + startOff), frameLen, jpegDrawCallback);
  if (opened) {
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
    int decoded = jpeg.decode(0, 0, 0);
    jpeg.close();
    if (decoded) {
      tft.drawRGBBitmap(0, 0, frameBuf, VIDEO_WIDTH, VIDEO_HEIGHT);
    }
    lastFrameDrawMs = millis() - t0;
    if (logCallbacks) {
      Serial.printf("Frame %lu: open=%d decode=%d err=%d %dx%d total=%lu ms\n",
                    (unsigned long)frameIndex, opened, decoded,
                    jpeg.getLastError(), jpeg.getWidth(), jpeg.getHeight(),
                    (unsigned long)lastFrameDrawMs);
      logCallbacks = false;
    }
  }
#endif

  clipFrame++;
  if (clipFrame >= clip.frameCount) {
    clipFrame = 0;
  }
}
