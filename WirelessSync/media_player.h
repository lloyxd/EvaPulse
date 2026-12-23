#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <JPEGDEC.h>
#include "board_config.h"
#include "sync_config.h"
#include "evav_format.h"
#include "display_driver.h"
#include "storage_utils.h"

// Static JPEGDEC avoids 17.5 KB contiguous heap fragmentation aborts on 0-PSRAM ESP32.
static JPEGDEC jpeg;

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

static inline bool isPlayableName(const String &name) {
  String lower = name;
  lower.toLowerCase();
  return lower.endsWith(".evav") || lower.endsWith(".jpg") || lower.endsWith(".jpeg");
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

static inline void stopPlayback() {
  if (player.file) {
    player.file.close();
  }
  player.mode = PLAY_NONE;
  player.activeName = "";
  player.frameCount = 0;
  player.currentFrame = 0;
  player.stillDrawn = false;
}

static inline bool clearAllMediaFiles() {
  stopPlayback();
  bool ok = removeAllMediaFilesRaw();
  showStatusScreen("EvaPulse Sync", "Storage cleared", "Upload .evav or .jpg");
  return ok;
}

static inline bool startPlayback(const String &shortName) {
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
    uint8_t hdrBytes[EVAV_HEADER_SIZE];
    EvavHeader hdr{};
    if (f.read(hdrBytes, sizeof(hdrBytes)) != sizeof(hdrBytes) ||
        !parseEvavHeader(hdrBytes, sizeof(hdrBytes), hdr)) {
      Serial.printf("[PLAY] Invalid EVAV header in %s\n", shortName.c_str());
      f.close();
      return false;
    }

    player.file = f;
    player.mode = PLAY_EVAV;
    player.activeName = shortName;
    player.width = hdr.width;
    player.height = hdr.height;
    player.fps = (hdr.fps > 0) ? hdr.fps : 12;
    player.frameCount = hdr.frameCount;
    player.currentFrame = 0;
    player.frameIntervalMs = 1000UL / player.fps;
    player.nextFrameMs = millis();

    tft.fillScreen(ST77XX_BLACK);
    Serial.printf("[PLAY] EVAV started: %s (%ux%u @ %u fps, %lu frames)\n",
                  shortName.c_str(), (unsigned)hdr.width, (unsigned)hdr.height,
                  (unsigned)player.fps, (unsigned long)hdr.frameCount);
    return true;
  }

  player.file = f;
  player.mode = PLAY_JPG;
  player.activeName = shortName;
  player.stillDrawn = false;
  tft.fillScreen(ST77XX_BLACK);
  Serial.printf("[PLAY] JPEG started: %s (%u B)\n", shortName.c_str(), (unsigned)f.size());
  return true;
}

static inline bool startAnyPlayable(const String &afterName = "") {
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

static inline void renderNextFrame() {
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

    uint32_t tablePos = (uint32_t)EVAV_HEADER_SIZE + player.currentFrame * 4UL;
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
