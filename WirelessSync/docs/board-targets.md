# Board Targets & Partition Schemes

`WirelessSync/board_config.h` selects pins automatically at compile time via `CONFIG_IDF_TARGET_*`.

## Pin Matrix

| Signal | ESP32 DevKit V1 (`ST7735S`) | ESP32-S3-DevKitC-1 (`N16R8`) | ESP32-C3 |
| --- | --- | --- | --- |
| `TFT_SCLK` | `GPIO 18` | `GPIO 12` | `GPIO 4` |
| `TFT_MOSI` | `GPIO 23` | `GPIO 11` | `GPIO 6` |
| `TFT_CS` | `GPIO 5` | `GPIO 10` | `GPIO 7` |
| `TFT_DC` | `GPIO 2` | `GPIO 9` | `GPIO 2` |
| `TFT_RST` | `GPIO 4` | `GPIO 8` | `GPIO 3` |
| `BOOT_BTN` | `GPIO 0` | `GPIO 0` | `GPIO 9` |
| `TFT_SPI_HZ` | `8 MHz` | `20–40 MHz` | `8 MHz` |

## Flash Partition Schemes

- **ESP32 DevKit V1 (4 MB Flash):** Select `Huge APP (3MB No OTA/1MB SPIFFS)` (`PartitionScheme=huge_app`) — provides **~896 KB usable LittleFS**.
- **ESP32-S3-DevKitC-1 `N16R8` (16 MB Flash, 8 MB PSRAM):** Use `WirelessSync/partitions_s3_16mb.csv` — provides dual 2 MB OTA slots + **11.75 MB LittleFS** for dozens of images, video loops, and full mono MP3 tracks.
