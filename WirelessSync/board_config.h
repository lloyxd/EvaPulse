#pragma once
#include <Arduino.h>

// Modular hardware pin definitions for EvaPulse across ESP32 targets.
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  #define EVAPULSE_BOARD_NAME "ESP32-S3-DevKitC-1"
  #define TFT_SCLK     12
  #define TFT_MOSI     11
  #define TFT_CS       10
  #define TFT_DC        9
  #define TFT_RST       8
  #define BOOT_BTN_PIN  0
  #define TFT_SPI_HZ   20000000UL
  #define SCREEN_W     128
  #define SCREEN_H     128
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  #define EVAPULSE_BOARD_NAME "ESP32-C3"
  #define TFT_SCLK      4
  #define TFT_MOSI      6
  #define TFT_CS        7
  #define TFT_DC        2
  #define TFT_RST       3
  #define BOOT_BTN_PIN  9
  #define TFT_SPI_HZ   8000000UL
  #define SCREEN_W     128
  #define SCREEN_H     128
#else
  #define EVAPULSE_BOARD_NAME "ESP32-DevKit-V1"
  #define TFT_SCLK     18
  #define TFT_MOSI     23
  #define TFT_CS        5
  #define TFT_DC        2
  #define TFT_RST       4
  #define BOOT_BTN_PIN  0
  #define TFT_SPI_HZ   8000000UL
  #define SCREEN_W     128
  #define SCREEN_H     128
#endif
