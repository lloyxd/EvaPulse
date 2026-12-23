#pragma once
#include <stddef.h>
#include <stdint.h>

// Device identity and network defaults
static constexpr char DEVICE_NAME[]   = "EvaPulse-Sync";
static constexpr char AP_SSID[]       = "EvaPulse-Sync";
static constexpr char AP_PASS[]       = "evapulse123";
static constexpr char MDNS_HOST[]     = "evapulse";
static constexpr char MEDIA_DIR[]     = "/media";

// Reserve headroom so LittleFS metadata updates never fail mid-upload
static constexpr size_t FS_SAFETY_MARGIN_BYTES = 16384;

// EvaPulse BLE GATT Sync Service UUIDs
static constexpr char BLE_SERVICE_UUID[]   = "e7a00001-5055-4c53-4500-000000000001";
static constexpr char BLE_CTRL_CHAR_UUID[] = "e7a00002-5055-4c53-4500-000000000001";
static constexpr char BLE_DATA_CHAR_UUID[] = "e7a00003-5055-4c53-4500-000000000001";

// Dedicated BLE-mode RAM ring buffer and windowed ACK settings
static constexpr size_t BLE_RING_SIZE    = 16384;
static constexpr size_t BLE_WINDOW_BYTES = 8192;
static constexpr size_t BLE_DRAIN_CHUNK  = 2048;

// Button gesture timings
static constexpr uint32_t BTN_DEBOUNCE_MS      = 35;
static constexpr uint32_t BTN_MODE_HOLD_MS     = 1500;
