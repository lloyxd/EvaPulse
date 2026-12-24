/*
  EvaPulse AVPlayer — modular pin map and playback constants.
  Keep hardware pins here so the same firmware can move between
  ESP32 DevKit V1, ESP32-C3, and ESP32-S3 targets.
*/
#pragma once

#include <Arduino.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)
// ESP32-S3-DevKitC-1: FSPI TFT + I2S, avoiding USB/PSRAM/strapping pins.
#define TFT_SCLK 12
#define TFT_MOSI 11
#define TFT_CS   10
#define TFT_DC    9
#define TFT_RST   8
#define I2S_BCLK 15
#define I2S_LRC  16
#define I2S_DIN  17
#define BOOT_BTN_PIN 0
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
// ESP32-C3 SuperMini-style map. BOOT is GPIO 9 on C3.
#define TFT_SCLK  4
#define TFT_MOSI  6
#define TFT_CS    7
#define TFT_DC    5
#define TFT_RST  10
#define I2S_BCLK  2
#define I2S_LRC   3
#define I2S_DIN   8
#define BOOT_BTN_PIN 9
#else
// ESP32 DevKit V1 — verified on feat/video-display and feat/audio-playback.
#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define I2S_BCLK 26
#define I2S_LRC  27
#define I2S_DIN  25
#define BOOT_BTN_PIN 0
#endif

// Match the proven 8 MHz clock for clean ST7735S signal integrity over jumper wires.
#define TFT_SPI_HZ 8000000UL

static constexpr int VOLUME_INIT_PCT  = 15;
static constexpr int VOLUME_RESET_PCT = 0;
static constexpr int VOLUME_STEP_PCT  = 5;
static constexpr int VOLUME_MAX_PCT   = 100;

static constexpr uint32_t BTN_DEBOUNCE_MS   = 35;
static constexpr uint32_t BTN_HOLD_RESET_MS = 3000;
static constexpr uint32_t RAMP_UP_MS        = 250;
static constexpr uint32_t RAMP_RESET_MS     = 400;

static constexpr uint32_t AUDIO_TASK_STACK    = 8192;
static constexpr UBaseType_t AUDIO_TASK_PRIO  = 2;
static constexpr BaseType_t AUDIO_TASK_CORE   = 0;
static constexpr uint32_t SYNC_LOG_INTERVAL_MS = 5000;
