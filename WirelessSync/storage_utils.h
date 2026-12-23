#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <mbedtls/sha256.h>
#include "sync_config.h"

static inline String bytesToHex(const uint8_t *buf, size_t len) {
  static const char HEX_CHARS[] = "0123456789abcdef";
  String out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    out += HEX_CHARS[(buf[i] >> 4) & 0x0F];
    out += HEX_CHARS[buf[i] & 0x0F];
  }
  return out;
}

static inline String sanitizeFilename(const String &raw) {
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

static inline size_t fsFreeBytes() {
  size_t total = LittleFS.totalBytes();
  size_t used = LittleFS.usedBytes();
  return (total > used) ? (total - used) : 0;
}

static inline size_t fsAvailableForFile(const String &finalPath) {
  (void)finalPath;
  size_t avail = fsFreeBytes();
  return (avail > FS_SAFETY_MARGIN_BYTES) ? (avail - FS_SAFETY_MARGIN_BYTES) : 0;
}

static inline void ensureMediaDir() {
  if (!LittleFS.exists(MEDIA_DIR)) {
    LittleFS.mkdir(MEDIA_DIR);
  }
}

static inline String computeFileSha256(const String &path, size_t *outSize = nullptr) {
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

static inline bool removeAllMediaFilesRaw() {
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
  return true;
}
