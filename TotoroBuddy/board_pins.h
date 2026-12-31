/*
  EvaPulse TotoroBuddy — modular multi-board hardware pin configuration.
  Supports ESP32 DevKit V1 (verified 3-peripheral wiring), ESP32-S3, and ESP32-C3.

  ESP32 DevKit V1 Verified Wiring:
    1) 2.0" 240x320 ST7789V SPI TFT (Unvision M200T-RGB-7-V1.0):
         CS=5, DC=2, RST=4, MOSI(SDA)=23, SCLK(SCL)=18, VCC=VIN(5V), GND=GND
    2) MAX98357A I2S Class-D Amplifier + Speaker:
         BCLK=26, LRC=27, DIN=25, SD=32 (optional mute), VIN=5V, GND=GND
    3) MPU-6050 (GY-521) 6-Axis Accelerometer + Gyroscope (I2C):
         SDA=21, SCL=22, INT=33 (optional), VCC=3V3 or VIN(5V), GND=GND
    4) Onboard BOOT Button:
         BOOT=0 (volume/demo interaction)
*/
#pragma once

#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)
// ESP32-S3-DevKitC-1 (FSPI + I2S + I2C, avoiding USB/PSRAM/strapping pins)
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
#define MPU_INT_PIN      14

#define BOOT_BTN_PIN      0

#elif defined(CONFIG_IDF_TARGET_ESP32C3)
// ESP32-C3 SuperMini-style map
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
#define MPU_INT_PIN      -1

#define BOOT_BTN_PIN      9

#else
// ESP32 DevKit V1 — verified active 3-peripheral hardware wiring
#define TFT_SCLK         18
#define TFT_MOSI         23
#define TFT_CS            5
#define TFT_DC            2
#define TFT_RST           4

#define I2S_BCLK         26
#define I2S_LRC          27
#define I2S_DIN          25
#define AMP_SD_PIN       -1   // Set to 32 if MAX98357A SD pin is wired

#define MPU_SDA_PIN      21
#define MPU_SCL_PIN      22
#define MPU_INT_PIN      33   // Optional hardware interrupt pin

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

// I2C & Audio defaults
#define MPU_I2C_HZ       100000UL
#define MPU_ADDR_PRIMARY 0x68
#define MPU_ADDR_ALT     0x69

#define AUDIO_SAMPLE_HZ  22050UL
#define AUDIO_INIT_VOL   42    // Clear loud desk verification without USB brownout
#define AUDIO_MAX_VOL    100
