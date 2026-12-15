/*
  1.44" 128x128 SPI TFT Video Player (Multi-Clip MJPEG from internal flash)
  Target: ESP32 DevKit V1 + KMR1441_SPI V2 (ST7735S, RDDID 0x7C89F0)

  ARDUINO IDE SETTINGS REQUIRED:
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Wiring:
    VCC   -> VIN (5V)
    GND   -> GND
    CS    -> GPIO 5
    RESET -> GPIO 4
    A0/DC -> GPIO 2
    SDA   -> GPIO 23 (MOSI)
    SCK   -> GPIO 18 (SCLK)
    LED   -> 3V3
    BOOT  -> Onboard BOOT button (GPIO 0 on ESP32/ESP32-S3, GPIO 9 on ESP32-C3)
             Press to switch to the next bundled animation.

  To bundle new animations later:
    python FormattedVideos/convert_video.py clip1.mp4 clip2.mp4 clip3.mp4 --install
*/

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <JPEGDEC.h>
#include "video_data.h"

#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4

#ifdef CONFIG_IDF_TARGET_ESP32C3
#define BOOT_BTN_PIN 9
#else
#define BOOT_BTN_PIN 0
#endif

// Match ledDisplay.ino's proven 8 MHz clock for clean signal integrity over jumper wires.
#define TFT_SPI_HZ 8000000UL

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

SlowST7735 tft(TFT_CS, TFT_DC, TFT_RST, TFT_SPI_HZ);
JPEGDEC jpeg;

// Full 128x128 RGB565 framebuffer (32 KB) so each frame goes out in one clean
// drawRGBBitmap() transfer with zero MCU-window misalignment or tearing.
static uint16_t frameBuf[VIDEO_WIDTH * VIDEO_HEIGHT];

static uint32_t currentClip = 0;
static uint32_t clipFrame = 0;
static uint32_t nextFrameMs = 0;
static uint32_t frameIntervalMs = 1000UL / VIDEO_FPS;
static bool logCallbacks = true;

static volatile bool bootBtnPressed = false;
static bool btnCooldownActive = false;
static uint32_t lastSwitchMs = 0;
static uint32_t btnHighSinceMs = 0;
static constexpr uint32_t BTN_MIN_SWITCH_MS = 200;
static constexpr uint32_t BTN_RELEASE_STABLE_MS = 50;

void IRAM_ATTR onBootBtnFall() {
  bootBtnPressed = true;
}

static void selectClip(uint32_t idx, uint32_t now) {
  currentClip = idx % VIDEO_CLIP_COUNT;
  clipFrame = 0;
  uint16_t fps = video_clips[currentClip].fps;
  frameIntervalMs = (fps > 0) ? (1000UL / fps) : (1000UL / VIDEO_FPS);
  nextFrameMs = now;
  Serial.printf("Clip %lu/%u: %s (%lu frames @ %u fps)\n",
                (unsigned long)(currentClip + 1), (unsigned)VIDEO_CLIP_COUNT,
                video_clips[currentClip].name,
                (unsigned long)video_clips[currentClip].frameCount,
                (unsigned)fps);
}

static bool pollBootButton(uint32_t now) {
  if (btnCooldownActive) {
    // Discard press/release contact bounce until the button stays released.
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

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaBox 128x128 Video Player ===");
  Serial.printf("Clips: %u | Total frames: %u @ %u fps (%lu bytes)\n",
                (unsigned)VIDEO_CLIP_COUNT, (unsigned)VIDEO_FRAME_COUNT,
                (unsigned)VIDEO_FPS, (unsigned long)VIDEO_TOTAL_BYTES);
  Serial.printf("Press BOOT button (GPIO %d) to switch animations.\n", BOOT_BTN_PIN);

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BOOT_BTN_PIN), onBootBtnFall, FALLING);

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  tft.initR(INITR_144GREENTAB);
  tft.clearAllGRAM();
  tft.setRotationKMR(2);    // Change 0..3 to rotate (all 4 cover full 128x128)
  // tft.invertDisplay(true); // Uncomment if colors look inverted

  selectClip(0, millis());
}

void loop() {
  uint32_t now = millis();

  if (VIDEO_CLIP_COUNT > 1 && pollBootButton(now)) {
    selectClip(currentClip + 1, now);
  }

  if ((int32_t)(now - nextFrameMs) < 0) {
    return;
  }
  nextFrameMs = now + frameIntervalMs;

  const VideoClip &clip = video_clips[currentClip];
  uint32_t frameIndex = clip.startFrame + clipFrame;

  uint32_t startOff = pgm_read_dword(&video_frame_offsets[frameIndex]);
  uint32_t endOff = pgm_read_dword(&video_frame_offsets[frameIndex + 1]);
  int frameLen = (int)(endOff - startOff);

  uint32_t t0 = millis();
  int opened = jpeg.openFLASH(video_mjpeg + startOff, frameLen, jpegDrawCallback);
  if (opened) {
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
    int decoded = jpeg.decode(0, 0, 0);
    jpeg.close();
    if (decoded) {
      tft.drawRGBBitmap(0, 0, frameBuf, VIDEO_WIDTH, VIDEO_HEIGHT);
    }
    if (logCallbacks) {
      Serial.printf("Frame %lu: open=%d decode=%d err=%d %dx%d total=%lu ms\n",
                    (unsigned long)frameIndex, opened, decoded,
                    jpeg.getLastError(), jpeg.getWidth(), jpeg.getHeight(),
                    (unsigned long)(millis() - t0));
      logCallbacks = false;
    }
  }

  clipFrame++;
  if (clipFrame >= clip.frameCount) {
    clipFrame = 0;
  }
}
