#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <mbedtls/sha256.h>
#include "board_config.h"
#include "sync_config.h"
#include "radio_mode.h"
#include "storage_utils.h"
#include "display_driver.h"
#include "media_player.h"
#include "web_ui.h"

static WebServer server(80);
static bool staConnected = false;
static String staSsid;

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

// Forward declaration from ble_sync.h
extern bool isBleTransferActive();

static String activeIpString() {
  if (radioMode != RADIO_WIFI) return "BLE-mode";
  if (staConnected && WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();
  }
  return WiFi.softAPIP().toString();
}

static inline bool connectSta(const String &ssid, const String &pass, uint32_t timeoutMs = 10000) {
  if (ssid.isEmpty()) return false;
  WiFi.mode(WIFI_STA);
  // Dedicated Wi-Fi mode (BLE off) -> full Wi-Fi throughput with modem sleep disabled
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

static inline void setupWifi() {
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

static inline void sendCorsHeaders() {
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
  json += "\"board\":\"" + String(EVAPULSE_BOARD_NAME) + "\",";
  json += "\"chip\":\"" + String(ESP.getChipModel()) + "\",";
  json += "\"mode\":\"wifi\",";
  json += "\"screen_w\":" + String(SCREEN_W) + ",";
  json += "\"screen_h\":" + String(SCREEN_H) + ",";
  json += "\"playing\":\"" + player.activeName + "\",";
  json += "\"flash_bytes\":" + String(ESP.getFlashChipSize()) + ",";
  json += "\"free_heap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"max_alloc_heap\":" + String(ESP.getMaxAllocHeap()) + ",";
  json += "\"fs_total\":" + String(LittleFS.totalBytes()) + ",";
  json += "\"fs_used\":" + String(LittleFS.usedBytes()) + ",";
  json += "\"fs_free\":" + String(fsFreeBytes()) + ",";
  json += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"sta_connected\":" + String(staConnected ? "true" : "false") + ",";
  json += "\"sta_ip\":\"" + (staConnected ? WiFi.localIP().toString() : String("")) + "\",";
  json += "\"ip\":\"" + activeIpString() + "\",";
  json += "\"ble_connected\":false,";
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

static void handleApiWifiConfig() {
  sendCorsHeaders();
  if (!server.hasArg("ssid") || server.arg("ssid").isEmpty()) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing ssid\"}");
    return;
  }
  String ssid = server.arg("ssid");
  String pass = server.hasArg("pass") ? server.arg("pass") : String("");
  saveWifiCredentials(ssid, pass);
  server.send(200, "application/json",
              "{\"ok\":true,\"ssid\":\"" + ssid + "\",\"rebooting\":true}");
  switchRadioMode(RADIO_WIFI);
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
    if (isBleTransferActive()) {
      wifiUp.active = false;
      wifiUp.ok = false;
      wifiUp.error = "BLE transfer currently in progress";
      return;
    }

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
    server.send(500, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}");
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

static inline void setupHttpServer() {
  static const char *HEADER_KEYS[] = {"Content-Length"};
  server.collectHeaders(HEADER_KEYS, 1);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/info", HTTP_GET, handleApiInfo);
  server.on("/api/play", HTTP_POST, handleApiPlay);
  server.on("/api/mode", HTTP_POST, handleApiMode);
  server.on("/api/wifi", HTTP_POST, handleApiWifiConfig);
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
