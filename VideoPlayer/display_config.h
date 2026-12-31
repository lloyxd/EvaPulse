/*
  EvaPulse VideoPlayer — modular display and board pin configuration.
  Keep hardware pins and display panel selection here so the same sketch
  moves cleanly between ESP32 DevKit V1, ESP32-C3, and ESP32-S3 targets,
  and between the 2.0" 240x320 ST7789V and 1.44" 128x128 ST7735S displays.
*/
#pragma once

#include <Arduino.h>

// Select exactly one display target:
#define DISPLAY_ST7789_240X320   // 2.0" Unvision M200T-RGB-7-V1.0 (240x320 ST7789V SPI)
// #define DISPLAY_ST7735_128X128 // 1.44" KMR1441_SPI V2 (128x128 ST7735S SPI)

#if defined(CONFIG_IDF_TARGET_ESP32S3)
// ESP32-S3-DevKitC-1 (FSPI, avoiding USB/PSRAM/strapping pins)
#define TFT_SCLK     12
#define TFT_MOSI     11
#define TFT_CS       10
#define TFT_DC        9
#define TFT_RST       8
#define BOOT_BTN_PIN  0
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
// ESP32-C3 SuperMini-style map
#define TFT_SCLK      4
#define TFT_MOSI      6
#define TFT_CS        7
#define TFT_DC        5
#define TFT_RST      10
#define BOOT_BTN_PIN  9
#else
// ESP32 DevKit V1 (VSPI)
#define TFT_SCLK     18
#define TFT_MOSI     23
#define TFT_CS        5
#define TFT_DC        2
#define TFT_RST       4
#define BOOT_BTN_PIN  0
#endif

#if defined(DISPLAY_ST7789_240X320)
#define TFT_PANEL_W   240
#define TFT_PANEL_H   320
// Start at 8 MHz for guaranteed signal integrity through the M200T-RGB-7-V1.0
// onboard D1-D5 + 10k pull-up level shifters over jumper wires.
// Can be raised live over Serial with `spi 16`, `spi 20`, `spi 27`, etc.
#define TFT_SPI_HZ    8000000UL
#define TFT_INIT_INV  true
#else
#define TFT_PANEL_W   128
#define TFT_PANEL_H   128
#define TFT_SPI_HZ    8000000UL
#define TFT_INIT_INV  false
#endif
