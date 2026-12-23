#pragma once
#include <Arduino.h>
#include <Preferences.h>

enum RadioMode {
  RADIO_BLE = 0,
  RADIO_WIFI = 1
};

static Preferences prefs;
static RadioMode radioMode = RADIO_BLE;
static bool pendingReboot = false;
static uint32_t rebootAtMs = 0;

static inline RadioMode loadRadioMode() {
  prefs.begin("evapulse", true);
  String savedMode = prefs.getString("radio_mode", "ble");
  prefs.end();
  return (savedMode == "wifi") ? RADIO_WIFI : RADIO_BLE;
}

static inline void saveWifiCredentials(const String &ssid, const String &pass) {
  prefs.begin("evapulse", false);
  prefs.putString("wifi_ssid", ssid);
  prefs.putString("wifi_pass", pass);
  prefs.end();
}

static inline void clearWifiCredentials() {
  prefs.begin("evapulse", false);
  prefs.remove("wifi_ssid");
  prefs.remove("wifi_pass");
  prefs.end();
}

static inline void switchRadioMode(RadioMode nextMode) {
  prefs.begin("evapulse", false);
  prefs.putString("radio_mode", (nextMode == RADIO_WIFI) ? "wifi" : "ble");
  prefs.end();
  Serial.printf("[SYS] Switching radio mode -> %s (rebooting...)\n",
                (nextMode == RADIO_WIFI) ? "WIFI" : "BLE");
  pendingReboot = true;
  rebootAtMs = millis() + 350;
}

static inline void servicePendingReboot() {
  if (pendingReboot && (int32_t)(millis() - rebootAtMs) >= 0) {
    ESP.restart();
  }
}
