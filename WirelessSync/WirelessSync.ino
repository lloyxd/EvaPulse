/*
  EvaPulse — Wi-Fi & BLE Media Transfer + Live 1.44" TFT Playback
  Target: ESP32 DevKit V1 + KMR1441_SPI V2 (ST7735S 128x128)
          (modular pins so it scales cleanly to ESP32-S3 + ST7789V)

  ARDUINO IDE SETTINGS REQUIRED (ESP32 DevKit V1 — 4MB Flash):
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Display Wiring (ESP32 DevKit V1 — KMR1441_SPI V2):
    VCC   -> VIN (5V)
    GND   -> GND
    CS    -> GPIO 5
    RESET -> GPIO 4
    A0/DC -> GPIO 2
    SDA   -> GPIO 23 (MOSI)
    SCK   -> GPIO 18 (SCLK)
    LED   -> 3V3
    BOOT  -> GPIO 0 (press to cycle playable .evav/.jpg files in /media)

  Supported Playable Media in LittleFS (/media/):
    - .evav  Self-contained EvaPulse MJPEG container (16-byte header + frame offsets + JPEGs)
    - .jpg / .jpeg  Baseline 128x128 JPEG still image

  Serial commands (115200 baud):
    status              Show Wi-Fi, BLE, heap, playback, and LittleFS status
    files               List files in /media with sizes
    wifi <ssid> <pass>  Save & connect to home Wi-Fi (STA + mDNS)
    clearwifi           Forget saved home Wi-Fi credentials
    clear               Delete all files in /media
*/

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <JPEGDEC.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <mbedtls/sha256.h>

// ---------------------------------------------------------------------------
// Modular Board Pin Map (ESP32 DevKit V1 vs ESP32-S3)
// ---------------------------------------------------------------------------
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  #define TFT_SCLK     12
  #define TFT_MOSI     11
  #define TFT_CS       10
  #define TFT_DC        9
  #define TFT_RST       8
  #define BOOT_BTN_PIN  0
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  #define TFT_SCLK      4
  #define TFT_MOSI      6
  #define TFT_CS        7
  #define TFT_DC        2
  #define TFT_RST       3
  #define BOOT_BTN_PIN  9
#else
  #define TFT_SCLK     18
  #define TFT_MOSI     23
  #define TFT_CS        5
  #define TFT_DC        2
  #define TFT_RST       4
  #define BOOT_BTN_PIN  0
#endif

#define TFT_SPI_HZ   8000000UL
#define SCREEN_W     128
#define SCREEN_H     128

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
static constexpr char DEVICE_NAME[]   = "EvaPulse-Sync";
static constexpr char AP_SSID[]       = "EvaPulse-Sync";
static constexpr char AP_PASS[]       = "evapulse123";
static constexpr char MDNS_HOST[]     = "evapulse";
static constexpr char MEDIA_DIR[]     = "/media";

static constexpr size_t FS_SAFETY_MARGIN_BYTES = 16384;

// BLE GATT UUIDs (EvaPulse Sync Service)
static constexpr char BLE_SERVICE_UUID[]   = "e7a00001-5055-4c53-4500-000000000001";
static constexpr char BLE_CTRL_CHAR_UUID[] = "e7a00002-5055-4c53-4500-000000000001";
static constexpr char BLE_DATA_CHAR_UUID[] = "e7a00003-5055-4c53-4500-000000000001";

// BLE ring buffer + windowed flow control (plenty of RAM in dedicated BLE mode)
static constexpr size_t BLE_RING_SIZE    = 16384;
static constexpr size_t BLE_WINDOW_BYTES = 8192;
static constexpr size_t BLE_DRAIN_CHUNK  = 2048;

enum RadioMode {
  RADIO_BLE = 0,
  RADIO_WIFI = 1
};

static RadioMode radioMode = RADIO_BLE;
static bool pendingReboot = false;
static uint32_t rebootAtMs = 0;

// ---------------------------------------------------------------------------
// Display Driver (KMR1441_SPI V2 — ST7735S 128x128)
// ---------------------------------------------------------------------------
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
static JPEGDEC jpeg;

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
static WebServer server(80);
static Preferences prefs;

static bool staConnected = false;
static String staSsid;

static BLEServer *bleServer = nullptr;
static BLECharacteristic *bleCtrlChar = nullptr;
static BLECharacteristic *bleDataChar = nullptr;
static volatile bool bleConnected = false;
static bool bleAdvertisingRestart = false;

// ---------------------------------------------------------------------------
// Playback Engine (.evav video & .jpg still image directly from LittleFS)
// ---------------------------------------------------------------------------
enum PlayMode {
  PLAY_NONE = 0,
  PLAY_EVAV,
  PLAY_JPG
};

struct EvavSlice {
  File *file;
  uint32_t baseOffset;
  int32_t length;
};

struct PlayerState {
  PlayMode mode = PLAY_NONE;
  String activeName;
  File file;
  uint16_t width = SCREEN_W;
  uint16_t height = SCREEN_H;
  uint16_t fps = 12;
  uint32_t frameCount = 0;
  uint32_t currentFrame = 0;
  uint32_t frameIntervalMs = 83;
  uint32_t nextFrameMs = 0;
  bool stillDrawn = false;
};

static PlayerState player;

static bool bootLastRaw = false;
static bool bootStable = false;
static uint32_t bootDebounceMs = 0;
static uint32_t bootPressMs = 0;
static bool bootHoldHandled = false;

static void switchRadioMode(RadioMode nextMode) {
  prefs.begin("evapulse", false);
  prefs.putString("radio_mode", (nextMode == RADIO_WIFI) ? "wifi" : "ble");
  prefs.end();
  Serial.printf("[SYS] Switching radio mode -> %s (rebooting...)\n",
                (nextMode == RADIO_WIFI) ? "WIFI" : "BLE");
  pendingReboot = true;
  rebootAtMs = millis() + 350;
}

static bool isPlayableName(const String &name) {
  String lower = name;
  lower.toLowerCase();
  return lower.endsWith(".evav") || lower.endsWith(".jpg") || lower.endsWith(".jpeg");
}

static String activeIpString() {
  if (radioMode != RADIO_WIFI) return "BLE-mode";
  if (staConnected && WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();
  }
  return WiFi.softAPIP().toString();
}

static void showStatusScreen(const char *heading, const String &line1,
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
    tft.setTextColor(0xAD55);  // soft gray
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

static int jpegDrawCallback(JPEGDRAW *pDraw) {
  int dstX = pDraw->x;
  int dstY = pDraw->y;
  int w = pDraw->iWidthUsed;
  int h = pDraw->iHeight;
  int stride = pDraw->iWidth;

  if (dstX >= SCREEN_W || dstY >= SCREEN_H || w <= 0 || h <= 0) return 1;
  if (dstX + w > SCREEN_W) w = SCREEN_W - dstX;
  if (dstY + h > SCREEN_H) h = SCREEN_H - dstY;

  tft.startWrite();
  tft.setAddrWindow(dstX, dstY, w, h);
  if (w == stride) {
    tft.writePixels(pDraw->pPixels, (uint32_t)w * (uint32_t)h, true, false);
  } else {
    for (int row = 0; row < h; row++) {
      tft.writePixels(&pDraw->pPixels[row * stride], (uint32_t)w, true, false);
    }
  }
  tft.endWrite();
  return 1;
}

static int32_t evavRead(JPEGFILE *pFile, uint8_t *pBuf, int32_t iLen) {
  EvavSlice *s = (EvavSlice *)pFile->fHandle;
  int32_t remain = s->length - pFile->iPos;
  if (remain <= 0) return 0;
  if (iLen > remain) iLen = remain;
  size_t n = s->file->read(pBuf, (size_t)iLen);
  pFile->iPos += (int32_t)n;
  return (int32_t)n;
}

static int32_t evavSeek(JPEGFILE *pFile, int32_t iPosition) {
  EvavSlice *s = (EvavSlice *)pFile->fHandle;
  if (iPosition < 0) iPosition = 0;
  if (iPosition > s->length) iPosition = s->length;
  s->file->seek(s->baseOffset + (uint32_t)iPosition);
  pFile->iPos = iPosition;
  return iPosition;
}

static void evavClose(void *pHandle) {
  (void)pHandle;
}

static void stopPlayback() {
  if (player.file) {
    player.file.close();
  }
  player.mode = PLAY_NONE;
  player.activeName = "";
  player.frameCount = 0;
  player.currentFrame = 0;
  player.stillDrawn = false;
}

static uint16_t readU16LE(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t readU32LE(const uint8_t *p) {
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static bool startPlayback(const String &shortName) {
  stopPlayback();
  if (!isPlayableName(shortName)) {
    return false;
  }

  String path = String(MEDIA_DIR) + "/" + shortName;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    Serial.printf("[PLAY] Failed to open %s\n", path.c_str());
    return false;
  }

  String lower = shortName;
  lower.toLowerCase();

  if (lower.endsWith(".evav")) {
    uint8_t hdr[16];
    if (f.read(hdr, sizeof(hdr)) != sizeof(hdr) ||
        hdr[0] != 'E' || hdr[1] != 'V' || hdr[2] != 'A' || hdr[3] != 'V') {
      Serial.printf("[PLAY] Invalid EVAV header in %s\n", shortName.c_str());
      f.close();
      return false;
    }

    uint16_t version = readU16LE(hdr + 4);
    uint16_t w = readU16LE(hdr + 6);
    uint16_t h = readU16LE(hdr + 8);
    uint16_t fps = readU16LE(hdr + 10);
    uint32_t count = readU32LE(hdr + 12);
    if (version != 1 || count == 0) {
      Serial.printf("[PLAY] Unsupported EVAV v%u frames=%lu\n",
                    (unsigned)version, (unsigned long)count);
      f.close();
      return false;
    }

    player.file = f;
    player.mode = PLAY_EVAV;
    player.activeName = shortName;
    player.width = w;
    player.height = h;
    player.fps = (fps > 0) ? fps : 12;
    player.frameCount = count;
    player.currentFrame = 0;
    player.frameIntervalMs = 1000UL / player.fps;
    player.nextFrameMs = millis();

    tft.fillScreen(ST77XX_BLACK);
    Serial.printf("[PLAY] EVAV started: %s (%ux%u @ %u fps, %lu frames)\n",
                  shortName.c_str(), (unsigned)w, (unsigned)h,
                  (unsigned)player.fps, (unsigned long)count);
    return true;
  }

  // .jpg / .jpeg still image
  player.file = f;
  player.mode = PLAY_JPG;
  player.activeName = shortName;
  player.stillDrawn = false;
  tft.fillScreen(ST77XX_BLACK);
  Serial.printf("[PLAY] JPEG started: %s (%u B)\n", shortName.c_str(), (unsigned)f.size());
  return true;
}

static bool startAnyPlayable(const String &afterName = "") {
  File dir = LittleFS.open(MEDIA_DIR);
  if (!dir || !dir.isDirectory()) return false;

  String firstPlayable;
  String nextPlayable;
  bool seenAfter = afterName.isEmpty();

  File entry = dir.openNextFile();
  while (entry) {
    String raw = entry.name();
    entry.close();
    int slash = raw.lastIndexOf('/');
    String name = (slash >= 0) ? raw.substring(slash + 1) : raw;
    if (isPlayableName(name)) {
      if (firstPlayable.isEmpty()) firstPlayable = name;
      if (seenAfter && nextPlayable.isEmpty() && name != afterName) {
        nextPlayable = name;
      }
      if (name == afterName) {
        seenAfter = true;
      }
    }
    entry = dir.openNextFile();
  }
  dir.close();

  String chosen = !nextPlayable.isEmpty() ? nextPlayable : firstPlayable;
  if (chosen.isEmpty()) {
    stopPlayback();
    showStatusScreen("EvaPulse Sync", "Ready for media", "Upload .evav or .jpg");
    return false;
  }
  return startPlayback(chosen);
}

static void renderNextFrame() {
  if (player.mode == PLAY_NONE || !player.file) return;

  if (player.mode == PLAY_JPG) {
    if (player.stillDrawn) return;
    EvavSlice slice{&player.file, 0, (int32_t)player.file.size()};
    player.file.seek(0);
    if (jpeg.open(&slice, slice.length, evavClose, evavRead, evavSeek, jpegDrawCallback)) {
      jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
      int offX = max(0, (SCREEN_W - jpeg.getWidth()) / 2);
      int offY = max(0, (SCREEN_H - jpeg.getHeight()) / 2);
      jpeg.decode(offX, offY, 0);
      jpeg.close();
    } else {
      Serial.printf("[PLAY] JPEG decode failed (err=%d)\n", jpeg.getLastError());
    }
    player.stillDrawn = true;
    return;
  }

  if (player.mode == PLAY_EVAV) {
    uint32_t now = millis();
    if ((int32_t)(now - player.nextFrameMs) < 0) return;
    player.nextFrameMs = now + player.frameIntervalMs;

    uint32_t tablePos = 16UL + player.currentFrame * 4UL;
    uint8_t offBuf[8];
    if (!player.file.seek(tablePos) || player.file.read(offBuf, 8) != 8) {
      player.currentFrame = 0;
      return;
    }

    uint32_t startOff = readU32LE(offBuf);
    uint32_t endOff = readU32LE(offBuf + 4);
    if (endOff > startOff) {
      int32_t frameLen = (int32_t)(endOff - startOff);
      EvavSlice slice{&player.file, startOff, frameLen};
      if (player.file.seek(startOff) &&
          jpeg.open(&slice, frameLen, evavClose, evavRead, evavSeek, jpegDrawCallback)) {
        jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
        jpeg.decode(0, 0, 0);
        jpeg.close();
      }
    }

    player.currentFrame++;
    if (player.currentFrame >= player.frameCount) {
      player.currentFrame = 0;
    }
  }
}

static void pollBootButton() {
  uint32_t now = millis();
  bool raw = (digitalRead(BOOT_BTN_PIN) == LOW);
  if (raw != bootLastRaw) {
    bootLastRaw = raw;
    bootDebounceMs = now;
  }
  if ((now - bootDebounceMs) >= 35 && raw != bootStable) {
    bootStable = raw;
    if (bootStable) {
      bootPressMs = now;
      bootHoldHandled = false;
    } else {
      if (!bootHoldHandled) {
        startAnyPlayable(player.activeName);
      }
      bootHoldHandled = false;
    }
  }
  if (bootStable && !bootHoldHandled && (now - bootPressMs) >= 1500) {
    bootHoldHandled = true;
    RadioMode nextMode = (radioMode == RADIO_WIFI) ? RADIO_BLE : RADIO_WIFI;
    showStatusScreen("Switching Mode",
                     (nextMode == RADIO_WIFI) ? "Starting Wi-Fi..." : "Starting BLE...",
                     "", ST77XX_YELLOW);
    switchRadioMode(nextMode);
  }
}

// ---------------------------------------------------------------------------
// Helpers: SHA-256, filename sanitization, LittleFS accounting
// ---------------------------------------------------------------------------
static String bytesToHex(const uint8_t *buf, size_t len) {
  static const char HEX_CHARS[] = "0123456789abcdef";
  String out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    out += HEX_CHARS[(buf[i] >> 4) & 0x0F];
    out += HEX_CHARS[buf[i] & 0x0F];
  }
  return out;
}

static String sanitizeFilename(const String &raw) {
  String name = raw;
  int slash = name.lastIndexOf('/');
  if (slash >= 0) name = name.substring(slash + 1);
  int bslash = name.lastIndexOf('\\');
  if (bslash >= 0) name = name.substring(bslash + 1);

  String clean;
  clean.reserve(name.length());
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    bool ok = (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-';
    if (ok) {
      clean += c;
    } else if (c == ' ') {
      clean += '_';
    }
  }

  while (clean.startsWith(".")) clean.remove(0, 1);
  if (clean.length() > 60) {
    int dot = clean.lastIndexOf('.');
    if (dot > 0 && (clean.length() - dot) <= 10) {
      String ext = clean.substring(dot);
      clean = clean.substring(0, 60 - ext.length()) + ext;
    } else {
      clean = clean.substring(0, 60);
    }
  }
  if (clean.isEmpty()) clean = "upload.bin";
  return clean;
}

static size_t fsFreeBytes() {
  size_t total = LittleFS.totalBytes();
  size_t used = LittleFS.usedBytes();
  return (total > used) ? (total - used) : 0;
}

static size_t fsAvailableForFile(const String &finalPath) {
  (void)finalPath;
  size_t avail = fsFreeBytes();
  return (avail > FS_SAFETY_MARGIN_BYTES) ? (avail - FS_SAFETY_MARGIN_BYTES) : 0;
}

static void ensureMediaDir() {
  if (!LittleFS.exists(MEDIA_DIR)) {
    LittleFS.mkdir(MEDIA_DIR);
  }
}

static String computeFileSha256(const String &path, size_t *outSize = nullptr) {
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return "";

  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);

  uint8_t buf[512];
  size_t total = 0;
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    if (n == 0) break;
    mbedtls_sha256_update(&ctx, buf, n);
    total += n;
  }
  f.close();

  uint8_t hash[32];
  mbedtls_sha256_finish(&ctx, hash);
  mbedtls_sha256_free(&ctx);

  if (outSize) *outSize = total;
  return bytesToHex(hash, sizeof(hash));
}

static bool clearAllMediaFiles() {
  stopPlayback();
  File dir = LittleFS.open(MEDIA_DIR);
  if (!dir || !dir.isDirectory()) return false;

  String paths[32];
  int count = 0;
  File entry = dir.openNextFile();
  while (entry && count < 32) {
    String p = entry.name();
    entry.close();
    if (!p.startsWith("/")) p = String(MEDIA_DIR) + "/" + p;
    paths[count++] = p;
    entry = dir.openNextFile();
  }
  dir.close();

  for (int i = 0; i < count; i++) {
    LittleFS.remove(paths[i]);
  }
  showStatusScreen("EvaPulse Sync", "Storage cleared", "Upload .evav or .jpg");
  return true;
}

// ---------------------------------------------------------------------------
// Wi-Fi HTTP Upload State
// ---------------------------------------------------------------------------
struct WifiUploadState {
  bool active = false;
  bool ok = false;
  String filename;
  String tmpPath;
  String finalPath;
  String error;
  String sha256;
  File file;
  mbedtls_sha256_context shaCtx;
  bool shaInit = false;
  size_t bytesWritten = 0;
  uint32_t startMs = 0;
  uint32_t elapsedMs = 0;
};

static WifiUploadState wifiUp;

// ---------------------------------------------------------------------------
// BLE Transfer State (ISR/callback-safe ring buffer -> loop() writes LittleFS)
// ---------------------------------------------------------------------------
static portMUX_TYPE bleRingMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t bleRing[BLE_RING_SIZE];
static volatile size_t bleRingHead = 0;
static volatile size_t bleRingTail = 0;
static volatile size_t bleRingCount = 0;
static volatile bool bleRingOverflow = false;

static volatile bool bleCmdPending = false;
static String blePendingCmd;

struct BleTransferState {
  bool active = false;
  bool endRequested = false;
  String filename;
  String tmpPath;
  String finalPath;
  File file;
  mbedtls_sha256_context shaCtx;
  bool shaInit = false;
  size_t expectedSize = 0;
  size_t bytesWritten = 0;
  size_t lastAckBytes = 0;
  uint32_t startMs = 0;
};

static BleTransferState bleTx;

static void bleRingReset() {
  portENTER_CRITICAL(&bleRingMux);
  bleRingHead = 0;
  bleRingTail = 0;
  bleRingCount = 0;
  bleRingOverflow = false;
  portEXIT_CRITICAL(&bleRingMux);
}

static bool bleRingPush(const uint8_t *data, size_t len) {
  portENTER_CRITICAL(&bleRingMux);
  if (len > (BLE_RING_SIZE - bleRingCount)) {
    bleRingOverflow = true;
    portEXIT_CRITICAL(&bleRingMux);
    return false;
  }
  size_t head = bleRingHead;
  size_t first = min(len, BLE_RING_SIZE - head);
  memcpy(bleRing + head, data, first);
  if (len > first) {
    memcpy(bleRing, data + first, len - first);
  }
  bleRingHead = (head + len) % BLE_RING_SIZE;
  bleRingCount = bleRingCount + len;
  portEXIT_CRITICAL(&bleRingMux);
  return true;
}

static size_t bleRingPop(uint8_t *dst, size_t maxLen) {
  portENTER_CRITICAL(&bleRingMux);
  size_t avail = bleRingCount;
  size_t n = min(maxLen, avail);
  if (n > 0) {
    size_t tail = bleRingTail;
    size_t first = min(n, BLE_RING_SIZE - tail);
    memcpy(dst, bleRing + tail, first);
    if (n > first) {
      memcpy(dst + first, bleRing, n - first);
    }
    bleRingTail = (tail + n) % BLE_RING_SIZE;
    bleRingCount = avail - n;
  }
  portEXIT_CRITICAL(&bleRingMux);
  return n;
}

static void bleNotify(const String &msg) {
  if (!bleCtrlChar || !bleConnected) return;
  bleCtrlChar->setValue((uint8_t *)msg.c_str(), msg.length());
  bleCtrlChar->notify();
}

static void bleAbortTransfer(const char *reason, bool sendNotify) {
  if (bleTx.file) bleTx.file.close();
  if (bleTx.shaInit) {
    mbedtls_sha256_free(&bleTx.shaCtx);
    bleTx.shaInit = false;
  }
  if (!bleTx.tmpPath.isEmpty() && LittleFS.exists(bleTx.tmpPath)) {
    LittleFS.remove(bleTx.tmpPath);
  }
  bleTx.active = false;
  bleTx.endRequested = false;
  bleRingReset();
  Serial.printf("[BLE] Transfer aborted: %s\n", reason);
  if (sendNotify) {
    bleNotify(String("ERR:") + reason);
  }
  startAnyPlayable();
}

// ---------------------------------------------------------------------------
// Wi-Fi Setup (AP + optional STA)
// ---------------------------------------------------------------------------
static bool connectSta(const String &ssid, const String &pass, uint32_t timeoutMs = 10000) {
  if (ssid.isEmpty()) return false;
  WiFi.mode(WIFI_STA);
  // Dedicated Wi-Fi mode (BLE off) -> full Wi-Fi speed with modem sleep disabled
  WiFi.setSleep(false);
  Serial.printf("[WIFI] Connecting to STA \"%s\"...\n", ssid.c_str());
  WiFi.begin(ssid.c_str(), pass.c_str());

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < timeoutMs) {
    delay(200);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    staConnected = true;
    staSsid = ssid;
    Serial.printf("[WIFI] STA connected! IP: %s\n", WiFi.localIP().toString().c_str());
    MDNS.end();
    if (MDNS.begin(MDNS_HOST)) {
      MDNS.addService("http", "tcp", 80);
      Serial.printf("[WIFI] mDNS active: http://%s.local\n", MDNS_HOST);
    }
    return true;
  }

  staConnected = false;
  Serial.println("[WIFI] STA connect timed out.");
  return false;
}

static void setupWifi() {
  prefs.begin("evapulse", true);
  String savedSsid = prefs.getString("wifi_ssid", "");
  String savedPass = prefs.getString("wifi_pass", "");
  prefs.end();

  if (!savedSsid.isEmpty()) {
    if (connectSta(savedSsid, savedPass, 10000)) {
      return;
    }
  }

  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  bool apOk = WiFi.softAP(AP_SSID, AP_PASS);
  Serial.printf("[WIFI] SoftAP %s: SSID=\"%s\" PASS=\"%s\" IP=%s\n",
                apOk ? "ready" : "FAILED", AP_SSID, AP_PASS,
                WiFi.softAPIP().toString().c_str());
  if (MDNS.begin(MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("[WIFI] mDNS active on AP: http://%s.local\n", MDNS_HOST);
  }
}

// ---------------------------------------------------------------------------
// Built-in Web UI (GET /)
// ---------------------------------------------------------------------------
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>EvaPulse Sync & Play</title>
<style>
  body { font-family: system-ui, sans-serif; background: #0f1115; color: #e6e9ef; max-width: 640px; margin: 24px auto; padding: 0 16px; }
  h1 { font-size: 1.4rem; margin-bottom: 4px; }
  .card { background: #181c24; border: 1px solid #2a3140; border-radius: 10px; padding: 16px; margin: 14px 0; }
  .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  button { background: #4c8bf5; color: #fff; border: 0; border-radius: 7px; padding: 9px 14px; cursor: pointer; font-weight: 600; }
  button.danger { background: #d9534f; }
  button:disabled { opacity: 0.5; cursor: not-allowed; }
  progress { width: 100%; height: 14px; margin-top: 10px; }
  pre { background: #0b0d11; padding: 10px; border-radius: 7px; overflow-x: auto; font-size: 0.82rem; }
  table { width: 100%; border-collapse: collapse; font-size: 0.88rem; }
  td, th { text-align: left; padding: 6px 4px; border-bottom: 1px solid #262c38; }
  .muted { color: #9aa3b2; font-size: 0.86rem; }
</style>
</head>
<body>
  <h1>EvaPulse Wi-Fi Sync &amp; Display</h1>
  <div id="info" class="muted">Loading device info...</div>

  <div class="card">
    <div class="row">
      <input type="file" id="fileInput">
      <button id="uploadBtn" onclick="uploadFile()">Upload via Wi-Fi</button>
    </div>
    <progress id="prog" value="0" max="100"></progress>
    <pre id="log">Upload .evav videos or 128x128 .jpg images to play live on screen.</pre>
  </div>

  <div class="card">
    <div class="row" style="justify-content:space-between;">
      <strong>Stored Files (/media)</strong>
      <div>
        <button onclick="refreshAll()">Refresh</button>
        <button class="danger" onclick="clearAll()">Clear All</button>
      </div>
    </div>
    <table>
      <thead><tr><th>Name</th><th>Size</th><th>Actions</th></tr></thead>
      <tbody id="files"></tbody>
    </table>
  </div>

<script>
const $ = id => document.getElementById(id);

async function refreshAll() {
  const info = await fetch('/api/info').then(r => r.json());
  $('info').textContent =
    `${info.chip} | ${info.screen_w}x${info.screen_h} | IP: ${info.ip} | Free: ${(info.fs_free/1024).toFixed(1)}/${(info.fs_total/1024).toFixed(1)} KB | Playing: ${info.playing || 'none'}`;

  const data = await fetch('/api/files').then(r => r.json());
  const tb = $('files');
  tb.innerHTML = '';
  if (!data.files.length) {
    tb.innerHTML = '<tr><td colspan="3" class="muted">No files yet</td></tr>';
    return;
  }
  for (const f of data.files) {
    const playable = /\.(evav|jpe?g)$/i.test(f.name);
    const tr = document.createElement('tr');
    tr.innerHTML = `<td>${f.name}</td><td>${(f.size/1024).toFixed(1)} KB</td>
      <td>
        ${playable ? `<a href="#" onclick="playFile('${encodeURIComponent(f.name)}');return false;" style="color:#6ee7b7;margin-right:10px;">Play</a>` : ''}
        <a href="/api/download?name=${encodeURIComponent(f.name)}" style="color:#7ab0ff;margin-right:10px;">Download</a>
        <a href="#" onclick="delFile('${encodeURIComponent(f.name)}');return false;" style="color:#ff7b7b;">Delete</a>
      </td>`;
    tb.appendChild(tr);
  }
}

function uploadFile() {
  const file = $('fileInput').files[0];
  if (!file) return alert('Choose a file first');
  $('uploadBtn').disabled = true;
  $('prog').value = 0;
  $('log').textContent = `Uploading ${file.name} (${file.size} bytes)...`;

  const t0 = performance.now();
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/upload?name=' + encodeURIComponent(file.name));
  xhr.upload.onprogress = e => {
    if (e.lengthComputable) $('prog').value = (e.loaded / e.total) * 100;
  };
  xhr.onload = () => {
    $('uploadBtn').disabled = false;
    const dt = (performance.now() - t0) / 1000;
    const kbps = (file.size / 1024) / Math.max(dt, 0.001);
    $('log').textContent = `HTTP ${xhr.status} (${dt.toFixed(2)}s, ${kbps.toFixed(1)} KB/s)\n${xhr.responseText}`;
    refreshAll();
  };
  xhr.onerror = () => {
    $('uploadBtn').disabled = false;
    $('log').textContent = 'Upload failed (network error)';
  };
  const fd = new FormData();
  fd.append('file', file, file.name);
  xhr.send(fd);
}

async function playFile(encName) {
  await fetch('/api/play?name=' + encName, { method: 'POST' });
  refreshAll();
}

async function delFile(encName) {
  await fetch('/api/files?name=' + encName, { method: 'DELETE' });
  refreshAll();
}

async function clearAll() {
  await fetch('/api/files?all=1', { method: 'DELETE' });
  refreshAll();
}

refreshAll();
</script>
</body>
</html>)HTML";

// ---------------------------------------------------------------------------
// HTTP Handlers
// ---------------------------------------------------------------------------
static void sendCorsHeaders() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET,POST,DELETE,OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

static void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

static void handleApiInfo() {
  sendCorsHeaders();
  String json = "{";
  json += "\"device\":\"" + String(DEVICE_NAME) + "\",";
  json += "\"chip\":\"" + String(ESP.getChipModel()) + "\",";
  json += "\"screen_w\":" + String(SCREEN_W) + ",";
  json += "\"screen_h\":" + String(SCREEN_H) + ",";
  json += "\"playing\":\"" + player.activeName + "\",";
  json += "\"flash_bytes\":" + String(ESP.getFlashChipSize()) + ",";
  json += "\"free_heap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"fs_total\":" + String(LittleFS.totalBytes()) + ",";
  json += "\"fs_used\":" + String(LittleFS.usedBytes()) + ",";
  json += "\"fs_free\":" + String(fsFreeBytes()) + ",";
  json += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"sta_connected\":" + String(staConnected ? "true" : "false") + ",";
  json += "\"sta_ip\":\"" + (staConnected ? WiFi.localIP().toString() : String("")) + "\",";
  json += "\"ip\":\"" + activeIpString() + "\",";
  json += "\"ble_connected\":" + String(bleConnected ? "true" : "false") + ",";
  json += "\"ble_window\":" + String(BLE_WINDOW_BYTES);
  json += "}";
  server.send(200, "application/json", json);
}

static void handleApiPlay() {
  sendCorsHeaders();
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing name\"}");
    return;
  }
  String name = sanitizeFilename(server.arg("name"));
  bool ok = startPlayback(name);
  server.send(ok ? 200 : 400, "application/json",
              ok ? "{\"ok\":true,\"playing\":\"" + name + "\"}"
                 : "{\"ok\":false,\"error\":\"cannot play file\"}");
}

static void handleApiMode() {
  sendCorsHeaders();
  String m = server.arg("m");
  m.toLowerCase();
  if (m != "ble" && m != "wifi") {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"use m=ble or m=wifi\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":true,\"mode\":\"" + m + "\",\"rebooting\":true}");
  switchRadioMode((m == "wifi") ? RADIO_WIFI : RADIO_BLE);
}

static void handleApiFilesGet() {
  sendCorsHeaders();
  ensureMediaDir();
  bool includeHash = server.hasArg("hash") && server.arg("hash") == "1";

  String json = "{\"files\":[";
  File dir = LittleFS.open(MEDIA_DIR);
  bool first = true;
  if (dir && dir.isDirectory()) {
    File entry = dir.openNextFile();
    while (entry) {
      String rawName = entry.name();
      size_t sz = entry.size();
      entry.close();

      int slash = rawName.lastIndexOf('/');
      String shortName = (slash >= 0) ? rawName.substring(slash + 1) : rawName;
      if (!shortName.endsWith(".tmp")) {
        if (!first) json += ",";
        first = false;
        json += "{\"name\":\"" + shortName + "\",\"size\":" + String(sz);
        if (includeHash) {
          String h = computeFileSha256(String(MEDIA_DIR) + "/" + shortName);
          json += ",\"sha256\":\"" + h + "\"";
        }
        json += "}";
      }
      entry = dir.openNextFile();
    }
    dir.close();
  }
  json += "],\"fs_free\":" + String(fsFreeBytes()) + "}";
  server.send(200, "application/json", json);
}

static void handleApiFilesDelete() {
  sendCorsHeaders();
  if (server.hasArg("all") && server.arg("all") == "1") {
    clearAllMediaFiles();
    server.send(200, "application/json", "{\"ok\":true,\"cleared\":true}");
    return;
  }
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing name\"}");
    return;
  }
  String name = sanitizeFilename(server.arg("name"));
  if (player.activeName == name) {
    stopPlayback();
  }
  String path = String(MEDIA_DIR) + "/" + name;
  if (!LittleFS.exists(path)) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  bool removed = LittleFS.remove(path);
  if (removed && player.mode == PLAY_NONE) {
    startAnyPlayable();
  }
  server.send(removed ? 200 : 500, "application/json",
              removed ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"remove failed\"}");
}

static void handleApiDownload() {
  sendCorsHeaders();
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing name\"}");
    return;
  }
  String name = sanitizeFilename(server.arg("name"));
  String path = String(MEDIA_DIR) + "/" + name;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
  server.streamFile(f, "application/octet-stream");
  f.close();
}

static void handleApiUploadData() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    if (bleTx.active) {
      wifiUp.active = false;
      wifiUp.ok = false;
      wifiUp.error = "BLE transfer currently in progress";
      return;
    }

    // Pause TFT playback while writing flash so LittleFS writes stay fast & clean
    stopPlayback();
    ensureMediaDir();

    String requestedName = server.hasArg("name") ? server.arg("name") : upload.filename;
    wifiUp.filename = sanitizeFilename(requestedName);
    wifiUp.finalPath = String(MEDIA_DIR) + "/" + wifiUp.filename;
    wifiUp.tmpPath = wifiUp.finalPath + ".tmp";
    wifiUp.bytesWritten = 0;
    wifiUp.elapsedMs = 0;
    wifiUp.sha256 = "";
    wifiUp.error = "";
    wifiUp.ok = false;
    wifiUp.active = true;
    wifiUp.startMs = millis();

    if (LittleFS.exists(wifiUp.tmpPath)) LittleFS.remove(wifiUp.tmpPath);
    if (LittleFS.exists(wifiUp.finalPath)) LittleFS.remove(wifiUp.finalPath);

    if (server.hasHeader("Content-Length")) {
      size_t clen = (size_t)server.header("Content-Length").toInt();
      if (clen > fsAvailableForFile(wifiUp.finalPath) + 4096) {
        wifiUp.active = false;
        wifiUp.error = "File too large for LittleFS free space (" + String(fsFreeBytes()) + " bytes free)";
        Serial.printf("[WIFI] Rejected %s: %s\n", wifiUp.filename.c_str(), wifiUp.error.c_str());
        startAnyPlayable();
        return;
      }
    }

    wifiUp.file = LittleFS.open(wifiUp.tmpPath, FILE_WRITE);
    if (!wifiUp.file) {
      wifiUp.active = false;
      wifiUp.error = "Failed to open LittleFS temp file";
      startAnyPlayable();
      return;
    }

    mbedtls_sha256_init(&wifiUp.shaCtx);
    mbedtls_sha256_starts(&wifiUp.shaCtx, 0);
    wifiUp.shaInit = true;

    showStatusScreen("Wi-Fi Upload", wifiUp.filename, "Receiving...", ST77XX_BLUE);
    Serial.printf("[WIFI] Upload START: %s (free=%u B)\n",
                  wifiUp.filename.c_str(), (unsigned)fsFreeBytes());
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!wifiUp.active || !wifiUp.file) return;

    if (upload.currentSize > 0) {
      size_t written = wifiUp.file.write(upload.buf, upload.currentSize);
      if (written != upload.currentSize) {
        wifiUp.error = "LittleFS write failed (disk full?)";
        wifiUp.file.close();
        LittleFS.remove(wifiUp.tmpPath);
        if (wifiUp.shaInit) {
          mbedtls_sha256_free(&wifiUp.shaCtx);
          wifiUp.shaInit = false;
        }
        wifiUp.active = false;
        Serial.printf("[WIFI] Upload ERROR: %s\n", wifiUp.error.c_str());
        return;
      }
      mbedtls_sha256_update(&wifiUp.shaCtx, upload.buf, written);
      wifiUp.bytesWritten += written;
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (!wifiUp.active) return;

    wifiUp.file.close();
    uint8_t hash[32];
    if (wifiUp.shaInit) {
      mbedtls_sha256_finish(&wifiUp.shaCtx, hash);
      mbedtls_sha256_free(&wifiUp.shaCtx);
      wifiUp.shaInit = false;
      wifiUp.sha256 = bytesToHex(hash, sizeof(hash));
    }

    if (!LittleFS.rename(wifiUp.tmpPath, wifiUp.finalPath)) {
      LittleFS.remove(wifiUp.tmpPath);
      wifiUp.error = "Atomic rename failed";
      wifiUp.active = false;
      return;
    }

    wifiUp.elapsedMs = millis() - wifiUp.startMs;
    wifiUp.ok = true;
    wifiUp.active = false;

    float secs = max(wifiUp.elapsedMs / 1000.0f, 0.001f);
    float kbps = (wifiUp.bytesWritten / 1024.0f) / secs;
    Serial.printf("[WIFI] Upload DONE: %s (%u B in %lu ms = %.1f KB/s) sha256=%s\n",
                  wifiUp.filename.c_str(), (unsigned)wifiUp.bytesWritten,
                  (unsigned long)wifiUp.elapsedMs, kbps, wifiUp.sha256.c_str());

    if (!startPlayback(wifiUp.filename)) {
      showStatusScreen("Wi-Fi Saved", wifiUp.filename,
                       String(wifiUp.bytesWritten / 1024) + " KB saved", ST77XX_GREEN);
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (wifiUp.file) wifiUp.file.close();
    if (wifiUp.shaInit) {
      mbedtls_sha256_free(&wifiUp.shaCtx);
      wifiUp.shaInit = false;
    }
    if (!wifiUp.tmpPath.isEmpty()) LittleFS.remove(wifiUp.tmpPath);
    wifiUp.active = false;
    wifiUp.ok = false;
    wifiUp.error = "Upload aborted";
    Serial.println("[WIFI] Upload ABORTED");
    startAnyPlayable();
  }
}

static void handleApiUploadComplete() {
  sendCorsHeaders();
  if (!wifiUp.ok) {
    String err = wifiUp.error.isEmpty() ? "Upload failed" : wifiUp.error;
    server.send(500, "application/json",
                "{\"ok\":false,\"error\":\"" + err + "\"}");
    return;
  }

  float secs = max(wifiUp.elapsedMs / 1000.0f, 0.001f);
  float kbps = (wifiUp.bytesWritten / 1024.0f) / secs;
  String json = "{";
  json += "\"ok\":true,";
  json += "\"transport\":\"wifi\",";
  json += "\"name\":\"" + wifiUp.filename + "\",";
  json += "\"size\":" + String(wifiUp.bytesWritten) + ",";
  json += "\"ms\":" + String(wifiUp.elapsedMs) + ",";
  json += "\"kbps\":" + String(kbps, 1) + ",";
  json += "\"sha256\":\"" + wifiUp.sha256 + "\",";
  json += "\"playing\":\"" + player.activeName + "\",";
  json += "\"fs_free\":" + String(fsFreeBytes());
  json += "}";
  server.send(200, "application/json", json);
}

static void setupHttpServer() {
  static const char *HEADER_KEYS[] = {"Content-Length"};
  server.collectHeaders(HEADER_KEYS, 1);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/info", HTTP_GET, handleApiInfo);
  server.on("/api/play", HTTP_POST, handleApiPlay);
  server.on("/api/mode", HTTP_POST, handleApiMode);
  server.on("/api/files", HTTP_GET, handleApiFilesGet);
  server.on("/api/files", HTTP_DELETE, handleApiFilesDelete);
  server.on("/api/download", HTTP_GET, handleApiDownload);
  server.on("/api/upload", HTTP_POST, handleApiUploadComplete, handleApiUploadData);
  server.onNotFound([]() {
    if (server.method() == HTTP_OPTIONS) {
      sendCorsHeaders();
      server.send(204);
      return;
    }
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
  });

  server.begin();
  Serial.println("[WIFI] HTTP server listening on port 80");
}

// ---------------------------------------------------------------------------
// BLE Callbacks & Main-Loop Transfer Engine
// ---------------------------------------------------------------------------
class SyncServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer) override {
    (void)pServer;
    bleConnected = true;
    Serial.println("[BLE] Client connected");
  }

  void onDisconnect(BLEServer *pServer) override {
    (void)pServer;
    bleConnected = false;
    bleAdvertisingRestart = true;
    Serial.println("[BLE] Client disconnected");
  }
};

class CtrlCharCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChar) override {
    const uint8_t *data = pChar->getData();
    size_t len = pChar->getLength();
    if (!data || len == 0) return;

    String cmd;
    cmd.reserve(len);
    for (size_t i = 0; i < len; i++) {
      cmd += (char)data[i];
    }
    cmd.trim();
    blePendingCmd = cmd;
    bleCmdPending = true;
  }
};

class DataCharCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChar) override {
    if (!bleTx.active) return;
    const uint8_t *data = pChar->getData();
    size_t len = pChar->getLength();
    if (!data || len == 0) return;
    bleRingPush(data, len);
  }
};

static void setupBle() {
  BLEDevice::init(DEVICE_NAME);
  BLEDevice::setMTU(517);

  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new SyncServerCallbacks());

  BLEService *service = bleServer->createService(BLE_SERVICE_UUID);

  bleCtrlChar = service->createCharacteristic(
      BLE_CTRL_CHAR_UUID,
      BLECharacteristic::PROPERTY_WRITE |
      BLECharacteristic::PROPERTY_WRITE_NR |
      BLECharacteristic::PROPERTY_NOTIFY);
  bleCtrlChar->addDescriptor(new BLE2902());
  bleCtrlChar->setCallbacks(new CtrlCharCallbacks());

  bleDataChar = service->createCharacteristic(
      BLE_DATA_CHAR_UUID,
      BLECharacteristic::PROPERTY_WRITE |
      BLECharacteristic::PROPERTY_WRITE_NR);
  bleDataChar->setCallbacks(new DataCharCallbacks());

  service->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.printf("[BLE] Advertising as \"%s\" (service %s)\n",
                DEVICE_NAME, BLE_SERVICE_UUID);
}

static void processBleCommand(const String &cmd) {
  Serial.printf("[BLE] CMD: %s\n", cmd.c_str());

  if (cmd == "INFO") {
    String resp = "INFO:" + String(fsFreeBytes()) + ":" +
                  String(LittleFS.totalBytes()) + ":" + activeIpString();
    bleNotify(resp);
    return;
  }

  if (cmd == "ABORT") {
    if (bleTx.active) {
      bleAbortTransfer("CLIENT_ABORT", false);
    }
    bleNotify("ABORTED");
    return;
  }

  if (cmd == "END") {
    if (!bleTx.active) {
      bleNotify("ERR:NOT_ACTIVE");
      return;
    }
    bleTx.endRequested = true;
    return;
  }

  if (cmd.startsWith("START:")) {
    if (wifiUp.active) {
      bleNotify("ERR:WIFI_BUSY");
      return;
    }
    if (bleTx.active) {
      bleAbortTransfer("RESTARTED", false);
    }

    int sep = cmd.lastIndexOf(':');
    if (sep <= 6) {
      bleNotify("ERR:BAD_START_FORMAT");
      return;
    }
    String rawName = cmd.substring(6, sep);
    size_t expectedSize = (size_t)cmd.substring(sep + 1).toInt();

    stopPlayback();
    ensureMediaDir();
    bleTx.filename = sanitizeFilename(rawName);
    bleTx.finalPath = String(MEDIA_DIR) + "/" + bleTx.filename;
    bleTx.tmpPath = bleTx.finalPath + ".tmp";

    if (LittleFS.exists(bleTx.tmpPath)) LittleFS.remove(bleTx.tmpPath);
    if (LittleFS.exists(bleTx.finalPath)) LittleFS.remove(bleTx.finalPath);

    size_t avail = fsAvailableForFile(bleTx.finalPath);
    if (expectedSize > 0 && expectedSize > avail) {
      bleNotify("ERR:NO_SPACE:" + String(avail));
      Serial.printf("[BLE] Rejected %s (%u B > %u B avail)\n",
                    bleTx.filename.c_str(), (unsigned)expectedSize, (unsigned)avail);
      startAnyPlayable();
      return;
    }

    bleTx.file = LittleFS.open(bleTx.tmpPath, FILE_WRITE);
    if (!bleTx.file) {
      bleNotify("ERR:OPEN_FAILED");
      startAnyPlayable();
      return;
    }

    mbedtls_sha256_init(&bleTx.shaCtx);
    mbedtls_sha256_starts(&bleTx.shaCtx, 0);
    bleTx.shaInit = true;

    bleRingReset();
    bleTx.expectedSize = expectedSize;
    bleTx.bytesWritten = 0;
    bleTx.lastAckBytes = 0;
    bleTx.endRequested = false;
    bleTx.startMs = millis();
    bleTx.active = true;

    showStatusScreen("BLE Upload", bleTx.filename, "Receiving...", ST77XX_MAGENTA);
    Serial.printf("[BLE] Transfer START: %s (%u B)\n",
                  bleTx.filename.c_str(), (unsigned)expectedSize);
    bleNotify("READY:" + String(BLE_WINDOW_BYTES) + ":" + String(avail));
    return;
  }

  if (cmd == "MODE:WIFI") {
    bleNotify("MODE_OK:WIFI");
    switchRadioMode(RADIO_WIFI);
    return;
  }

  if (cmd.startsWith("WIFI:")) {
    int tab = cmd.indexOf('\t', 5);
    if (tab < 0) {
      bleNotify("WIFI_ERR:BAD_FORMAT");
      return;
    }
    String ssid = cmd.substring(5, tab);
    String pass = cmd.substring(tab + 1);
    prefs.begin("evapulse", false);
    prefs.putString("wifi_ssid", ssid);
    prefs.putString("wifi_pass", pass);
    prefs.end();

    bleNotify("WIFI_SAVED:REBOOTING");
    switchRadioMode(RADIO_WIFI);
    return;
  }

  bleNotify("ERR:UNKNOWN_CMD");
}

static void serviceBleTransfer() {
  if (bleAdvertisingRestart) {
    bleAdvertisingRestart = false;
    if (bleTx.active) {
      bleAbortTransfer("DISCONNECTED", false);
    }
    delay(100);
    BLEDevice::startAdvertising();
    Serial.println("[BLE] Restarted advertising");
  }

  if (bleCmdPending) {
    String cmd = blePendingCmd;
    bleCmdPending = false;
    processBleCommand(cmd);
  }

  if (!bleTx.active) return;

  if (bleRingOverflow) {
    bleAbortTransfer("RING_OVERFLOW", true);
    return;
  }

  uint8_t buf[BLE_DRAIN_CHUNK];
  size_t n = bleRingPop(buf, sizeof(buf));
  if (n > 0) {
    size_t written = bleTx.file.write(buf, n);
    if (written != n) {
      bleAbortTransfer("FS_WRITE_FAILED", true);
      return;
    }
    mbedtls_sha256_update(&bleTx.shaCtx, buf, written);
    bleTx.bytesWritten += written;

    if ((bleTx.bytesWritten - bleTx.lastAckBytes) >= BLE_WINDOW_BYTES) {
      bleTx.lastAckBytes = bleTx.bytesWritten;
      bleNotify("ACK:" + String(bleTx.bytesWritten));
    }
  }

  if (bleTx.endRequested && bleRingCount == 0) {
    bleTx.file.close();

    uint8_t hash[32];
    mbedtls_sha256_finish(&bleTx.shaCtx, hash);
    mbedtls_sha256_free(&bleTx.shaCtx);
    bleTx.shaInit = false;
    String shaHex = bytesToHex(hash, sizeof(hash));

    if (bleTx.expectedSize > 0 && bleTx.bytesWritten != bleTx.expectedSize) {
      LittleFS.remove(bleTx.tmpPath);
      bleTx.active = false;
      bleTx.endRequested = false;
      String err = "SIZE_MISMATCH:" + String(bleTx.bytesWritten) + "/" +
                   String(bleTx.expectedSize);
      Serial.printf("[BLE] %s\n", err.c_str());
      bleNotify("ERR:" + err);
      startAnyPlayable();
      return;
    }

    if (!LittleFS.rename(bleTx.tmpPath, bleTx.finalPath)) {
      LittleFS.remove(bleTx.tmpPath);
      bleTx.active = false;
      bleTx.endRequested = false;
      bleNotify("ERR:RENAME_FAILED");
      startAnyPlayable();
      return;
    }

    uint32_t elapsedMs = millis() - bleTx.startMs;
    float secs = max(elapsedMs / 1000.0f, 0.001f);
    float kbps = (bleTx.bytesWritten / 1024.0f) / secs;

    Serial.printf("[BLE] Transfer DONE: %s (%u B in %lu ms = %.1f KB/s) sha256=%s\n",
                  bleTx.filename.c_str(), (unsigned)bleTx.bytesWritten,
                  (unsigned long)elapsedMs, kbps, shaHex.c_str());

    String doneMsg = "DONE:" + String(bleTx.bytesWritten) + ":" + shaHex + ":" +
                     String(elapsedMs);
    String savedName = bleTx.filename;
    size_t savedBytes = bleTx.bytesWritten;
    bleTx.active = false;
    bleTx.endRequested = false;
    bleNotify(doneMsg);

    if (!startPlayback(savedName)) {
      showStatusScreen("BLE Saved", savedName,
                       String(savedBytes / 1024) + " KB saved", ST77XX_GREEN);
    }
  }
}

// ---------------------------------------------------------------------------
// Serial Console Helpers
// ---------------------------------------------------------------------------
static void printStatus() {
  Serial.println("--- EvaPulse Sync Status ---");
  Serial.printf("Mode:     %s | Chip: %s | Free Heap: %u B\n",
                (radioMode == RADIO_WIFI) ? "WIFI" : "BLE",
                ESP.getChipModel(), (unsigned)ESP.getFreeHeap());
  Serial.printf("LittleFS: %u / %u B used (%u B free)\n",
                (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes(),
                (unsigned)fsFreeBytes());
  Serial.printf("Playing:  %s\n", player.activeName.isEmpty() ? "(none)" : player.activeName.c_str());
  if (radioMode == RADIO_WIFI) {
    if (staConnected) {
      Serial.printf("Wi-Fi STA:\"%s\" @ http://%s (http://%s.local)\n",
                    staSsid.c_str(), WiFi.localIP().toString().c_str(), MDNS_HOST);
    } else {
      Serial.printf("Wi-Fi AP: \"%s\" @ http://%s\n",
                    AP_SSID, WiFi.softAPIP().toString().c_str());
    }
  } else {
    Serial.printf("BLE:      \"%s\" (%s)\n",
                  DEVICE_NAME, bleConnected ? "connected" : "advertising");
  }
  Serial.println("----------------------------");
}

static void handleSerialConsole() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.isEmpty()) return;

  if (line == "status") {
    printStatus();
  } else if (line == "files") {
    ensureMediaDir();
    File dir = LittleFS.open(MEDIA_DIR);
    Serial.println("--- /media files ---");
    File f = dir.openNextFile();
    int n = 0;
    while (f) {
      Serial.printf("  %s (%u B)\n", f.name(), (unsigned)f.size());
      f.close();
      f = dir.openNextFile();
      n++;
    }
    dir.close();
    if (n == 0) Serial.println("  (empty)");
  } else if (line == "clear") {
    clearAllMediaFiles();
    Serial.printf("[FS] Cleared /media (free=%u B)\n", (unsigned)fsFreeBytes());
  } else if (line == "clearwifi") {
    prefs.begin("evapulse", false);
    prefs.remove("wifi_ssid");
    prefs.remove("wifi_pass");
    prefs.end();
    WiFi.disconnect(false);
    staConnected = false;
    Serial.println("[WIFI] Cleared saved STA credentials");
  } else if (line == "mode ble") {
    switchRadioMode(RADIO_BLE);
  } else if (line == "mode wifi") {
    switchRadioMode(RADIO_WIFI);
  } else if (line.startsWith("wifi ")) {
    int sp = line.indexOf(' ', 5);
    if (sp < 0) {
      Serial.println("Usage: wifi <ssid> <password>");
      return;
    }
    String ssid = line.substring(5, sp);
    String pass = line.substring(sp + 1);
    prefs.begin("evapulse", false);
    prefs.putString("wifi_ssid", ssid);
    prefs.putString("wifi_pass", pass);
    prefs.end();
    switchRadioMode(RADIO_WIFI);
  } else {
    Serial.println("Commands: status | files | clear | mode ble | mode wifi | wifi <ssid> <pass> | clearwifi");
  }
}

// ---------------------------------------------------------------------------
// Arduino Entry Points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaPulse Wi-Fi & BLE Sync + TFT Player ===");

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bootLastRaw = (digitalRead(BOOT_BTN_PIN) == LOW);
  bootStable = bootLastRaw;

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  tft.initR(INITR_144GREENTAB);
  tft.clearAllGRAM();
  tft.setRotationKMR(2);
  showStatusScreen("EvaPulse Sync", "Booting...", "Mounting LittleFS");

  if (!LittleFS.begin(true)) {
    Serial.println("[FS] ERROR: LittleFS mount failed!");
    showStatusScreen("EvaPulse Error", "LittleFS failed", "", ST77XX_RED);
  } else {
    ensureMediaDir();
    Serial.printf("[FS] LittleFS mounted: %u KB total, %u KB free\n",
                  (unsigned)(LittleFS.totalBytes() / 1024),
                  (unsigned)(fsFreeBytes() / 1024));
  }

  prefs.begin("evapulse", true);
  String savedMode = prefs.getString("radio_mode", "ble");
  prefs.end();
  radioMode = (savedMode == "wifi") ? RADIO_WIFI : RADIO_BLE;

  if (radioMode == RADIO_WIFI) {
    setupWifi();
    setupHttpServer();
  } else {
    setupBle();
  }
  printStatus();

  if (!startAnyPlayable()) {
    showStatusScreen("EvaPulse Sync", "Ready for media", "Upload .evav or .jpg");
  }
}

void loop() {
  if (pendingReboot && (int32_t)(millis() - rebootAtMs) >= 0) {
    ESP.restart();
  }

  if (radioMode == RADIO_WIFI) {
    server.handleClient();
  } else {
    serviceBleTransfer();
  }
  handleSerialConsole();

  // Pause SPI/LittleFS video decoding while a BLE client is connected or uploading
  if (!wifiUp.active && !bleTx.active && !bleConnected) {
    pollBootButton();
    renderNextFrame();
  }
  delay(1);
}
