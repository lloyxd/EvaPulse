#pragma once
#include <Arduino.h>
#include "sync_config.h"

// Thread-safe RAM ring buffer separating BLE GATT callbacks from LittleFS flash writes.
static portMUX_TYPE bleRingMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t bleRing[BLE_RING_SIZE];
static volatile size_t bleRingHead = 0;
static volatile size_t bleRingTail = 0;
static volatile size_t bleRingCount = 0;
static volatile bool bleRingOverflow = false;

static inline void bleRingReset() {
  portENTER_CRITICAL(&bleRingMux);
  bleRingHead = 0;
  bleRingTail = 0;
  bleRingCount = 0;
  bleRingOverflow = false;
  portEXIT_CRITICAL(&bleRingMux);
}

static inline bool bleRingPush(const uint8_t *data, size_t len) {
  portENTER_CRITICAL(&bleRingMux);
  size_t curCount = bleRingCount;
  if (len > (BLE_RING_SIZE - curCount)) {
    bleRingOverflow = true;
    portEXIT_CRITICAL(&bleRingMux);
    return false;
  }
  size_t head = bleRingHead;
  size_t first = min(len, BLE_RING_SIZE - head);
  memcpy(bleRing + head, data, first);
  if (len > first) {
    memcpy(bleRing, data + first, len - first);
  }
  bleRingHead = (head + len) % BLE_RING_SIZE;
  bleRingCount = curCount + len;
  portEXIT_CRITICAL(&bleRingMux);
  return true;
}

static inline size_t bleRingPop(uint8_t *dst, size_t maxLen) {
  portENTER_CRITICAL(&bleRingMux);
  size_t avail = bleRingCount;
  size_t n = min(maxLen, avail);
  if (n > 0) {
    size_t tail = bleRingTail;
    size_t first = min(n, BLE_RING_SIZE - tail);
    memcpy(dst, bleRing + tail, first);
    if (n > first) {
      memcpy(dst + first, bleRing, n - first);
    }
    bleRingTail = (tail + n) % BLE_RING_SIZE;
    bleRingCount = avail - n;
  }
  portEXIT_CRITICAL(&bleRingMux);
  return n;
}
