#pragma once
#include <Arduino.h>
#include "board_config.h"
#include "sync_config.h"
#include "radio_mode.h"
#include "display_driver.h"
#include "media_player.h"

static bool bootLastRaw = false;
static bool bootStable = false;
static uint32_t bootDebounceMs = 0;
static uint32_t bootPressMs = 0;
static bool bootHoldHandled = false;

static inline void initBootButton() {
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  bootLastRaw = (digitalRead(BOOT_BTN_PIN) == LOW);
  bootStable = bootLastRaw;
}

static inline void pollBootButton() {
  uint32_t now = millis();
  bool raw = (digitalRead(BOOT_BTN_PIN) == LOW);
  if (raw != bootLastRaw) {
    bootLastRaw = raw;
    bootDebounceMs = now;
  }
  if ((now - bootDebounceMs) >= BTN_DEBOUNCE_MS && raw != bootStable) {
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
  if (bootStable && !bootHoldHandled && (now - bootPressMs) >= BTN_MODE_HOLD_MS) {
    bootHoldHandled = true;
    RadioMode nextMode = (radioMode == RADIO_WIFI) ? RADIO_BLE : RADIO_WIFI;
    showStatusScreen("Switching Mode",
                     (nextMode == RADIO_WIFI) ? "Starting Wi-Fi..." : "Starting BLE...",
                     "", ST77XX_YELLOW);
    switchRadioMode(nextMode);
  }
}
