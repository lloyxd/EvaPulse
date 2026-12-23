#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include "board_config.h"
#include "sync_config.h"
#include "radio_mode.h"
#include "storage_utils.h"
#include "media_player.h"
#include "wifi_sync.h"
#include "ble_sync.h"

static inline void printStatus() {
  Serial.println("--- EvaPulse Sync Status ---");
  Serial.printf("Board:    %s (%s) | Mode: %s\n",
                EVAPULSE_BOARD_NAME, ESP.getChipModel(),
                (radioMode == RADIO_WIFI) ? "WIFI" : "BLE");
  Serial.printf("Heap:     %u B free (max block: %u B)\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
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

static inline void handleSerialConsole() {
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
    clearWifiCredentials();
    if (radioMode == RADIO_WIFI) {
      WiFi.disconnect(false);
    }
    staConnected = false;
    Serial.println("[WIFI] Cleared saved STA credentials");
  } else if (line == "mode ble") {
    switchRadioMode(RADIO_BLE);
  } else if (line == "mode wifi") {
    switchRadioMode(RADIO_WIFI);
  } else if (line.startsWith("play ")) {
    String target = sanitizeFilename(line.substring(5));
    if (!startPlayback(target)) {
      Serial.printf("[PLAY] Could not play %s\n", target.c_str());
    }
  } else if (line.startsWith("wifi ")) {
    int sp = line.indexOf(' ', 5);
    if (sp < 0) {
      Serial.println("Usage: wifi <ssid> <password>");
      return;
    }
    String ssid = line.substring(5, sp);
    String pass = line.substring(sp + 1);
    saveWifiCredentials(ssid, pass);
    switchRadioMode(RADIO_WIFI);
  } else {
    Serial.println("Commands: status | files | play <name> | clear | mode ble | mode wifi | wifi <ssid> <pass> | clearwifi");
  }
}
