#pragma once
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <mbedtls/sha256.h>
#include "sync_config.h"
#include "radio_mode.h"
#include "storage_utils.h"
#include "ble_ring_buffer.h"
#include "display_driver.h"
#include "media_player.h"
#include "wifi_sync.h"

static BLEServer *bleServer = nullptr;
static BLECharacteristic *bleCtrlChar = nullptr;
static BLECharacteristic *bleDataChar = nullptr;
volatile bool bleConnected = false;
static bool bleAdvertisingRestart = false;

static volatile bool bleCmdPending = false;
static String blePendingCmd;

struct BleTransferState {
  bool active = false;
  bool endRequested = false;
  String filename;
  String tmpPath;
  String finalPath;
  File file;
  mbedtls_sha256_context shaCtx;
  bool shaInit = false;
  size_t expectedSize = 0;
  size_t bytesWritten = 0;
  size_t lastAckBytes = 0;
  uint32_t startMs = 0;
};

static BleTransferState bleTx;

bool isBleTransferActive() {
  return bleTx.active;
}

static inline void bleNotify(const String &msg) {
  if (!bleCtrlChar || !bleConnected) return;
  bleCtrlChar->setValue((uint8_t *)msg.c_str(), msg.length());
  bleCtrlChar->notify();
}

static inline void bleAbortTransfer(const char *reason, bool sendNotify) {
  if (bleTx.file) bleTx.file.close();
  if (bleTx.shaInit) {
    mbedtls_sha256_free(&bleTx.shaCtx);
    bleTx.shaInit = false;
  }
  if (!bleTx.tmpPath.isEmpty() && LittleFS.exists(bleTx.tmpPath)) {
    LittleFS.remove(bleTx.tmpPath);
  }
  bleTx.active = false;
  bleTx.endRequested = false;
  bleRingReset();
  Serial.printf("[BLE] Transfer aborted: %s\n", reason);
  if (sendNotify) {
    bleNotify(String("ERR:") + reason);
  }
  startAnyPlayable();
}

class SyncServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer) override {
    (void)pServer;
    bleConnected = true;
    Serial.println("[BLE] Client connected");
  }

  void onDisconnect(BLEServer *pServer) override {
    (void)pServer;
    bleConnected = false;
    bleAdvertisingRestart = true;
    Serial.println("[BLE] Client disconnected");
  }
};

class CtrlCharCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChar) override {
    const uint8_t *data = pChar->getData();
    size_t len = pChar->getLength();
    if (!data || len == 0) return;

    String cmd;
    cmd.reserve(len);
    for (size_t i = 0; i < len; i++) {
      cmd += (char)data[i];
    }
    cmd.trim();
    blePendingCmd = cmd;
    bleCmdPending = true;
  }
};

class DataCharCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChar) override {
    if (!bleTx.active) return;
    const uint8_t *data = pChar->getData();
    size_t len = pChar->getLength();
    if (!data || len == 0) return;
    bleRingPush(data, len);
  }
};

static inline void setupBle() {
  BLEDevice::init(DEVICE_NAME);
  BLEDevice::setMTU(517);

  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new SyncServerCallbacks());

  BLEService *service = bleServer->createService(BLE_SERVICE_UUID);

  bleCtrlChar = service->createCharacteristic(
      BLE_CTRL_CHAR_UUID,
      BLECharacteristic::PROPERTY_WRITE |
      BLECharacteristic::PROPERTY_WRITE_NR |
      BLECharacteristic::PROPERTY_NOTIFY);
  bleCtrlChar->addDescriptor(new BLE2902());
  bleCtrlChar->setCallbacks(new CtrlCharCallbacks());

  bleDataChar = service->createCharacteristic(
      BLE_DATA_CHAR_UUID,
      BLECharacteristic::PROPERTY_WRITE |
      BLECharacteristic::PROPERTY_WRITE_NR);
  bleDataChar->setCallbacks(new DataCharCallbacks());

  service->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.printf("[BLE] Advertising as \"%s\" (service %s)\n",
                DEVICE_NAME, BLE_SERVICE_UUID);
}

static inline void bleSendFileList() {
  ensureMediaDir();
  File dir = LittleFS.open(MEDIA_DIR);
  String out = "LIST:";
  bool first = true;
  if (dir && dir.isDirectory()) {
    File entry = dir.openNextFile();
    while (entry) {
      String raw = entry.name();
      size_t sz = entry.size();
      entry.close();
      int slash = raw.lastIndexOf('/');
      String shortName = (slash >= 0) ? raw.substring(slash + 1) : raw;
      if (!shortName.endsWith(".tmp")) {
        String item = shortName + "=" + String(sz);
        if (out.length() + item.length() + 2 > 450) break;
        if (!first) out += ",";
        first = false;
        out += item;
      }
      entry = dir.openNextFile();
    }
    dir.close();
  }
  bleNotify(out);
}

static inline void processBleCommand(const String &cmd) {
  Serial.printf("[BLE] CMD: %s\n", cmd.c_str());

  if (cmd == "INFO") {
    String resp = "INFO:" + String(fsFreeBytes()) + ":" +
                  String(LittleFS.totalBytes()) + ":" + activeIpString();
    bleNotify(resp);
    return;
  }

  if (cmd == "LIST") {
    bleSendFileList();
    return;
  }

  if (cmd == "CLEAR") {
    clearAllMediaFiles();
    bleNotify("CLEARED:" + String(fsFreeBytes()));
    return;
  }

  if (cmd.startsWith("DEL:")) {
    String name = sanitizeFilename(cmd.substring(4));
    if (player.activeName == name) stopPlayback();
    String path = String(MEDIA_DIR) + "/" + name;
    if (LittleFS.exists(path) && LittleFS.remove(path)) {
      bleNotify("DEL_OK:" + name);
    } else {
      bleNotify("ERR:NOT_FOUND");
    }
    return;
  }

  if (cmd.startsWith("PLAY:")) {
    String name = sanitizeFilename(cmd.substring(5));
    if (startPlayback(name)) {
      bleNotify("PLAY_OK:" + name);
    } else {
      bleNotify("ERR:PLAY_FAILED");
    }
    return;
  }

  if (cmd == "ABORT") {
    if (bleTx.active) {
      bleAbortTransfer("CLIENT_ABORT", false);
    }
    bleNotify("ABORTED");
    return;
  }

  if (cmd == "END") {
    if (!bleTx.active) {
      bleNotify("ERR:NOT_ACTIVE");
      return;
    }
    bleTx.endRequested = true;
    return;
  }

  if (cmd.startsWith("START:")) {
    if (wifiUp.active) {
      bleNotify("ERR:WIFI_BUSY");
      return;
    }
    if (bleTx.active) {
      bleAbortTransfer("RESTARTED", false);
    }

    int sep = cmd.lastIndexOf(':');
    if (sep <= 6) {
      bleNotify("ERR:BAD_START_FORMAT");
      return;
    }
    String rawName = cmd.substring(6, sep);
    size_t expectedSize = (size_t)cmd.substring(sep + 1).toInt();

    stopPlayback();
    ensureMediaDir();
    bleTx.filename = sanitizeFilename(rawName);
    bleTx.finalPath = String(MEDIA_DIR) + "/" + bleTx.filename;
    bleTx.tmpPath = bleTx.finalPath + ".tmp";

    if (LittleFS.exists(bleTx.tmpPath)) LittleFS.remove(bleTx.tmpPath);
    if (LittleFS.exists(bleTx.finalPath)) LittleFS.remove(bleTx.finalPath);

    size_t avail = fsAvailableForFile(bleTx.finalPath);
    if (expectedSize > 0 && expectedSize > avail) {
      bleNotify("ERR:NO_SPACE:" + String(avail));
      Serial.printf("[BLE] Rejected %s (%u B > %u B avail)\n",
                    bleTx.filename.c_str(), (unsigned)expectedSize, (unsigned)avail);
      startAnyPlayable();
      return;
    }

    bleTx.file = LittleFS.open(bleTx.tmpPath, FILE_WRITE);
    if (!bleTx.file) {
      bleNotify("ERR:OPEN_FAILED");
      startAnyPlayable();
      return;
    }

    mbedtls_sha256_init(&bleTx.shaCtx);
    mbedtls_sha256_starts(&bleTx.shaCtx, 0);
    bleTx.shaInit = true;

    bleRingReset();
    bleTx.expectedSize = expectedSize;
    bleTx.bytesWritten = 0;
    bleTx.lastAckBytes = 0;
    bleTx.endRequested = false;
    bleTx.startMs = millis();
    bleTx.active = true;

    showStatusScreen("BLE Upload", bleTx.filename, "Receiving...", ST77XX_MAGENTA);
    Serial.printf("[BLE] Transfer START: %s (%u B)\n",
                  bleTx.filename.c_str(), (unsigned)expectedSize);
    bleNotify("READY:" + String(BLE_WINDOW_BYTES) + ":" + String(avail));
    return;
  }

  if (cmd == "MODE:WIFI") {
    bleNotify("MODE_OK:WIFI");
    switchRadioMode(RADIO_WIFI);
    return;
  }

  if (cmd.startsWith("WIFI:")) {
    int tab = cmd.indexOf('\t', 5);
    if (tab < 0) {
      bleNotify("WIFI_ERR:BAD_FORMAT");
      return;
    }
    String ssid = cmd.substring(5, tab);
    String pass = cmd.substring(tab + 1);
    saveWifiCredentials(ssid, pass);

    bleNotify("WIFI_SAVED:REBOOTING");
    switchRadioMode(RADIO_WIFI);
    return;
  }

  bleNotify("ERR:UNKNOWN_CMD");
}

static inline void serviceBleTransfer() {
  if (bleAdvertisingRestart) {
    bleAdvertisingRestart = false;
    if (bleTx.active) {
      bleAbortTransfer("DISCONNECTED", false);
    }
    delay(100);
    BLEDevice::startAdvertising();
    Serial.println("[BLE] Restarted advertising");
  }

  if (bleCmdPending) {
    String cmd = blePendingCmd;
    bleCmdPending = false;
    processBleCommand(cmd);
  }

  if (!bleTx.active) return;

  if (bleRingOverflow) {
    bleAbortTransfer("RING_OVERFLOW", true);
    return;
  }

  uint8_t buf[BLE_DRAIN_CHUNK];
  size_t n = bleRingPop(buf, sizeof(buf));
  if (n > 0) {
    size_t written = bleTx.file.write(buf, n);
    if (written != n) {
      bleAbortTransfer("FS_WRITE_FAILED", true);
      return;
    }
    mbedtls_sha256_update(&bleTx.shaCtx, buf, written);
    bleTx.bytesWritten += written;

    if ((bleTx.bytesWritten - bleTx.lastAckBytes) >= BLE_WINDOW_BYTES) {
      bleTx.lastAckBytes = bleTx.bytesWritten;
      bleNotify("ACK:" + String(bleTx.bytesWritten));
    }
  }

  if (bleTx.endRequested && bleRingCount == 0) {
    bleTx.file.close();

    uint8_t hash[32];
    mbedtls_sha256_finish(&bleTx.shaCtx, hash);
    mbedtls_sha256_free(&bleTx.shaCtx);
    bleTx.shaInit = false;
    String shaHex = bytesToHex(hash, sizeof(hash));

    if (bleTx.expectedSize > 0 && bleTx.bytesWritten != bleTx.expectedSize) {
      LittleFS.remove(bleTx.tmpPath);
      bleTx.active = false;
      bleTx.endRequested = false;
      String err = "SIZE_MISMATCH:" + String(bleTx.bytesWritten) + "/" +
                   String(bleTx.expectedSize);
      Serial.printf("[BLE] %s\n", err.c_str());
      bleNotify("ERR:" + err);
      startAnyPlayable();
      return;
    }

    if (!LittleFS.rename(bleTx.tmpPath, bleTx.finalPath)) {
      LittleFS.remove(bleTx.tmpPath);
      bleTx.active = false;
      bleTx.endRequested = false;
      bleNotify("ERR:RENAME_FAILED");
      startAnyPlayable();
      return;
    }

    uint32_t elapsedMs = millis() - bleTx.startMs;
    float secs = max(elapsedMs / 1000.0f, 0.001f);
    float kbps = (bleTx.bytesWritten / 1024.0f) / secs;

    Serial.printf("[BLE] Transfer DONE: %s (%u B in %lu ms = %.1f KB/s) sha256=%s\n",
                  bleTx.filename.c_str(), (unsigned)bleTx.bytesWritten,
                  (unsigned long)elapsedMs, kbps, shaHex.c_str());

    String doneMsg = "DONE:" + String(bleTx.bytesWritten) + ":" + shaHex + ":" +
                     String(elapsedMs);
    String savedName = bleTx.filename;
    size_t savedBytes = bleTx.bytesWritten;
    bleTx.active = false;
    bleTx.endRequested = false;
    bleNotify(doneMsg);

    if (!startPlayback(savedName)) {
      showStatusScreen("BLE Saved", savedName,
                       String(savedBytes / 1024) + " KB saved", ST77XX_GREEN);
    }
  }
}
