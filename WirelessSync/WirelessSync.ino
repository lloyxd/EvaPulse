/*
  EvaPulse — Wi-Fi & BLE Media Transfer + Live TFT Playback
  Target: ESP32 DevKit V1 (ST7735S 128x128) / ESP32-S3-DevKitC-1 / ESP32-C3

  ARDUINO IDE SETTINGS (ESP32 DevKit V1 — 4 MB Flash):
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  Controls (BOOT button):
    - Short press: Cycle playable .evav videos / .jpg images in /media
    - Hold >=1.5s: Switch between dedicated BLE Mode and Wi-Fi Mode (saved in NVS)
*/

#include <Arduino.h>
#include <LittleFS.h>

#include "board_config.h"
#include "sync_config.h"
#include "evav_format.h"
#include "radio_mode.h"
#include "storage_utils.h"
#include "ble_ring_buffer.h"
#include "display_driver.h"
#include "media_player.h"
#include "button_input.h"
#include "wifi_sync.h"
#include "ble_sync.h"
#include "serial_console.h"

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaPulse Wi-Fi & BLE Sync + TFT Player ===");

  initBootButton();
  initDisplay();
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

  radioMode = loadRadioMode();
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
  servicePendingReboot();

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
