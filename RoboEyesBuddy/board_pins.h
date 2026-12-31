/*
  EvaPulse RoboEyesBuddy — modular multi-board pin map.
  Verified 3-peripheral wiring on ESP32 DevKit V1:
    1) 2.0" 240x320 ST7789V SPI TFT: CS=5, DC=2, RST=4, MOSI=23, SCLK=18, VCC=VIN(5V)
    2) MAX98357A I2S Amp + Speaker:  BCLK=26, LRC=27, DIN=25, VIN=5V
    3) MPU-6050 / MPU-6500 (GY-521): SDA=21, SCL=22, VCC=3V3 or VIN(5V), AD0=GND (0x68)
    4) Onboard BOOT Button:          GPIO 0
*/
#pragma once

#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define TFT_SCLK         12
#define TFT_MOSI         11
#define TFT_CS           10
#define TFT_DC            9
#define TFT_RST           8

#define I2S_BCLK         15
#define I2S_LRC          16
#define I2S_DIN          17
#define AMP_SD_PIN       18

#define MPU_SDA_PIN      21
#define MPU_SCL_PIN      47
#define BOOT_BTN_PIN      0

#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define TFT_SCLK          4
#define TFT_MOSI          6
#define TFT_CS            7
#define TFT_DC            5
#define TFT_RST          10

#define I2S_BCLK          2
#define I2S_LRC           3
#define I2S_DIN           8
#define AMP_SD_PIN       -1

#define MPU_SDA_PIN       0
#define MPU_SCL_PIN       1
#define BOOT_BTN_PIN      9

#else
// ESP32 DevKit V1 — verified active 3-peripheral wiring
#define TFT_SCLK         18
#define TFT_MOSI         23
#define TFT_CS            5
#define TFT_DC            2
#define TFT_RST           4

#define I2S_BCLK         26
#define I2S_LRC          27
#define I2S_DIN          25
#define AMP_SD_PIN       -1

#define MPU_SDA_PIN      21
#define MPU_SCL_PIN      22
#define BOOT_BTN_PIN      0
#endif

// Display geometry: 2.0" ST7789V rotated to 320x240 landscape
#define TFT_PANEL_W      240
#define TFT_PANEL_H      320
#define SCREEN_W         320
#define SCREEN_H         240
#define TFT_INIT_ROT     1
#define TFT_INIT_INV     true
#define TFT_SPI_HZ       27000000UL

// Breadboard-safe 100 kHz I2C (polled in Core-1 SPI-quiet inter-frame window)
#define MPU_I2C_HZ       100000UL
#define MPU_ADDR_PRIMARY 0x68
#define MPU_ADDR_ALT     0x69

// MAX98357A I2S audio defaults
#define AUDIO_SAMPLE_HZ  22050UL
#define AUDIO_INIT_VOL   42
#define AUDIO_MAX_VOL    100
