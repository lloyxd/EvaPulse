/*
  EvaPulse — Wi-Fi & BLE Media Transfer Testbench
  Target: ESP32 DevKit V1 / ESP32-S3 / ESP32-C3 (modular, no external libraries)

  ARDUINO IDE SETTINGS REQUIRED (ESP32 DevKit V1 — 4MB Flash):
    Tools -> Board            -> ESP32 Dev Module
    Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)

  What this sketch tests:
    1. Wi-Fi HTTP streaming upload -> LittleFS (/media/<name>) with SHA-256 verification
       - Starts SoftAP "EvaPulse-Sync" (pass: evapulse123) at http://192.168.4.1
       - Optional STA mode (home Wi-Fi) + mDNS at http://evapulse.local
       - Built-in web UI at http://192.168.4.1 for phone/PC browser uploads
    2. BLE GATT file transfer -> LittleFS (/media/<name>) with SHA-256 verification
       - Advertises as "EvaPulse-Sync" (BLE 4.2/5.0 — works on ESP32 and ESP32-S3)
       - Uses RAM ring buffer + windowed ACK flow control so flash writes never
         stall the BLE stack
       - Supports BLE Wi-Fi provisioning ("WIFI:<ssid>\t<pass>")

  Serial commands (115200 baud):
    status              Show Wi-Fi, BLE, heap, and LittleFS status
    files               List files in /media with sizes
    wifi <ssid> <pass>  Save & connect to home Wi-Fi (STA + mDNS)
    clearwifi           Forget saved home Wi-Fi credentials
    clear               Delete all files in /media
*/

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <mbedtls/sha256.h>

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
static constexpr char DEVICE_NAME[]   = "EvaPulse-Sync";
static constexpr char AP_SSID[]       = "EvaPulse-Sync";
static constexpr char AP_PASS[]       = "evapulse123";
static constexpr char MDNS_HOST[]     = "evapulse";
static constexpr char MEDIA_DIR[]     = "/media";

// Reserve a small cushion so LittleFS metadata updates never fail mid-write.
static constexpr size_t FS_SAFETY_MARGIN_BYTES = 16384;

// BLE GATT UUIDs (EvaPulse Sync Service)
static constexpr char BLE_SERVICE_UUID[] = "e7a00001-5055-4c53-4500-000000000001";
static constexpr char BLE_CTRL_CHAR_UUID[] = "e7a00002-5055-4c53-4500-000000000001";
static constexpr char BLE_DATA_CHAR_UUID[] = "e7a00003-5055-4c53-4500-000000000001";

// BLE ring buffer + windowed flow control (kept in RAM; drained in loop())
static constexpr size_t BLE_RING_SIZE    = 4096;
static constexpr size_t BLE_WINDOW_BYTES = 2048;
static constexpr size_t BLE_DRAIN_CHUNK  = 512;

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
static WebServer server(80);
static Preferences prefs;

static bool staConnected = false;
static String staSsid;

static BLEServer *bleServer = nullptr;
static BLECharacteristic *bleCtrlChar = nullptr;
static BLECharacteristic *bleDataChar = nullptr;
static volatile bool bleConnected = false;
static bool bleAdvertisingRestart = false;

// ---------------------------------------------------------------------------
// Helpers: SHA-256, filename sanitization, LittleFS accounting
// ---------------------------------------------------------------------------
static String bytesToHex(const uint8_t *buf, size_t len) {
  static const char HEX_CHARS[] = "0123456789abcdef";
  String out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    out += HEX_CHARS[(buf[i] >> 4) & 0x0F];
    out += HEX_CHARS[buf[i] & 0x0F];
  }
  return out;
}

static String sanitizeFilename(const String &raw) {
  String name = raw;
  int slash = name.lastIndexOf('/');
  if (slash >= 0) name = name.substring(slash + 1);
  int bslash = name.lastIndexOf('\\');
  if (bslash >= 0) name = name.substring(bslash + 1);

  String clean;
  clean.reserve(name.length());
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    bool ok = (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-';
    if (ok) {
      clean += c;
    } else if (c == ' ') {
      clean += '_';
    }
  }

  // Prevent hidden files, empty names, or path tricks
  while (clean.startsWith(".")) clean.remove(0, 1);
  if (clean.length() > 60) {
    int dot = clean.lastIndexOf('.');
    if (dot > 0 && (clean.length() - dot) <= 10) {
      String ext = clean.substring(dot);
      clean = clean.substring(0, 60 - ext.length()) + ext;
    } else {
      clean = clean.substring(0, 60);
    }
  }
  if (clean.isEmpty()) clean = "upload.bin";
  return clean;
}

static size_t fsFreeBytes() {
  size_t total = LittleFS.totalBytes();
  size_t used = LittleFS.usedBytes();
  return (total > used) ? (total - used) : 0;
}

static size_t fsAvailableForFile(const String &finalPath) {
  size_t avail = fsFreeBytes();
  // Replacing an existing file frees its current size after rename (temp still
  // needs room during atomic write unless deleted first; caller handles policy).
  (void)finalPath;
  return (avail > FS_SAFETY_MARGIN_BYTES) ? (avail - FS_SAFETY_MARGIN_BYTES) : 0;
}

static void ensureMediaDir() {
  if (!LittleFS.exists(MEDIA_DIR)) {
    LittleFS.mkdir(MEDIA_DIR);
  }
}

static String computeFileSha256(const String &path, size_t *outSize = nullptr) {
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return "";

  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);

  uint8_t buf[1024];
  size_t total = 0;
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    if (n == 0) break;
    mbedtls_sha256_update(&ctx, buf, n);
    total += n;
  }
  f.close();

  uint8_t hash[32];
  mbedtls_sha256_finish(&ctx, hash);
  mbedtls_sha256_free(&ctx);

  if (outSize) *outSize = total;
  return bytesToHex(hash, sizeof(hash));
}

static bool clearAllMediaFiles() {
  File dir = LittleFS.open(MEDIA_DIR);
  if (!dir || !dir.isDirectory()) return false;

  // Collect paths first so deleting while iterating cannot skip entries
  String paths[32];
  int count = 0;
  File entry = dir.openNextFile();
  while (entry && count < 32) {
    String p = entry.name();
    entry.close();
    if (!p.startsWith("/")) p = String(MEDIA_DIR) + "/" + p;
    paths[count++] = p;
    entry = dir.openNextFile();
  }
  dir.close();

  for (int i = 0; i < count; i++) {
    LittleFS.remove(paths[i]);
  }
  return true;
}

static String activeIpString() {
  if (staConnected && WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();
  }
  return WiFi.softAPIP().toString();
}

// ---------------------------------------------------------------------------
// Wi-Fi HTTP Upload State
// ---------------------------------------------------------------------------
struct WifiUploadState {
  bool active = false;
  bool ok = false;
  String filename;
  String tmpPath;
  String finalPath;
  String error;
  String sha256;
  File file;
  mbedtls_sha256_context shaCtx;
  bool shaInit = false;
  size_t bytesWritten = 0;
  uint32_t startMs = 0;
  uint32_t elapsedMs = 0;
};

static WifiUploadState wifiUp;

// ---------------------------------------------------------------------------
// BLE Transfer State (ISR/callback-safe ring buffer -> loop() writes LittleFS)
// ---------------------------------------------------------------------------
static portMUX_TYPE bleRingMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t bleRing[BLE_RING_SIZE];
static volatile size_t bleRingHead = 0;
static volatile size_t bleRingTail = 0;
static volatile size_t bleRingCount = 0;
static volatile bool bleRingOverflow = false;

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

static void bleRingReset() {
  portENTER_CRITICAL(&bleRingMux);
  bleRingHead = 0;
  bleRingTail = 0;
  bleRingCount = 0;
  bleRingOverflow = false;
  portEXIT_CRITICAL(&bleRingMux);
}

static bool bleRingPush(const uint8_t *data, size_t len) {
  portENTER_CRITICAL(&bleRingMux);
  if (len > (BLE_RING_SIZE - bleRingCount)) {
    bleRingOverflow = true;
    portEXIT_CRITICAL(&bleRingMux);
    return false;
  }
  size_t first = min(len, BLE_RING_SIZE - bleRingHead);
  memcpy(bleRing + bleRingHead, data, first);
  if (len > first) {
    memcpy(bleRing, data + first, len - first);
  }
  bleRingHead = (bleRingHead + len) % BLE_RING_SIZE;
  bleRingCount += len;
  portEXIT_CRITICAL(&bleRingMux);
  return true;
}

static size_t bleRingPop(uint8_t *dst, size_t maxLen) {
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

static void bleNotify(const String &msg) {
  if (!bleCtrlChar || !bleConnected) return;
  bleCtrlChar->setValue((uint8_t *)msg.c_str(), msg.length());
  bleCtrlChar->notify();
}

static void bleAbortTransfer(const char *reason, bool sendNotify) {
  if (bleTx.file) {
    bleTx.file.close();
  }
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
}

// ---------------------------------------------------------------------------
// Wi-Fi Setup (AP + optional STA)
// ---------------------------------------------------------------------------
static bool connectSta(const String &ssid, const String &pass, uint32_t timeoutMs = 10000) {
  if (ssid.isEmpty()) return false;
  Serial.printf("[WIFI] Connecting to STA \"%s\"...\n", ssid.c_str());
  WiFi.begin(ssid.c_str(), pass.c_str());

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < timeoutMs) {
    delay(200);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    staConnected = true;
    staSsid = ssid;
    Serial.printf("[WIFI] STA connected! IP: %s\n", WiFi.localIP().toString().c_str());
    MDNS.end();
    if (MDNS.begin(MDNS_HOST)) {
      MDNS.addService("http", "tcp", 80);
      Serial.printf("[WIFI] mDNS active: http://%s.local\n", MDNS_HOST);
    }
    return true;
  }

  staConnected = false;
  Serial.println("[WIFI] STA connect timed out (AP still active).");
  return false;
}

static void setupWifi() {
  WiFi.mode(WIFI_AP_STA);
  // ESP-IDF requires Wi-Fi modem sleep enabled for stable Wi-Fi + BLE radio coexistence
  WiFi.setSleep(true);

  bool apOk = WiFi.softAP(AP_SSID, AP_PASS);
  Serial.printf("[WIFI] SoftAP %s: SSID=\"%s\" PASS=\"%s\" IP=%s\n",
                apOk ? "ready" : "FAILED", AP_SSID, AP_PASS,
                WiFi.softAPIP().toString().c_str());

  prefs.begin("evapulse", true);
  String savedSsid = prefs.getString("wifi_ssid", "");
  String savedPass = prefs.getString("wifi_pass", "");
  prefs.end();

  if (!savedSsid.isEmpty()) {
    connectSta(savedSsid, savedPass, 8000);
  } else {
    if (MDNS.begin(MDNS_HOST)) {
      MDNS.addService("http", "tcp", 80);
      Serial.printf("[WIFI] mDNS active on AP: http://%s.local\n", MDNS_HOST);
    }
  }
}

// ---------------------------------------------------------------------------
// Built-in Web UI (served at GET / for zero-install phone/PC upload testing)
// ---------------------------------------------------------------------------
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>EvaPulse Sync Test</title>
<style>
  body { font-family: system-ui, sans-serif; background: #0f1115; color: #e6e9ef; max-width: 640px; margin: 24px auto; padding: 0 16px; }
  h1 { font-size: 1.4rem; margin-bottom: 4px; }
  .card { background: #181c24; border: 1px solid #2a3140; border-radius: 10px; padding: 16px; margin: 14px 0; }
  .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  button { background: #4c8bf5; color: #fff; border: 0; border-radius: 7px; padding: 9px 14px; cursor: pointer; font-weight: 600; }
  button.danger { background: #d9534f; }
  button:disabled { opacity: 0.5; cursor: not-allowed; }
  progress { width: 100%; height: 14px; margin-top: 10px; }
  pre { background: #0b0d11; padding: 10px; border-radius: 7px; overflow-x: auto; font-size: 0.82rem; }
  table { width: 100%; border-collapse: collapse; font-size: 0.88rem; }
  td, th { text-align: left; padding: 6px 4px; border-bottom: 1px solid #262c38; }
  .muted { color: #9aa3b2; font-size: 0.86rem; }
</style>
</head>
<body>
  <h1>EvaPulse Wi-Fi Transfer Test</h1>
  <div id="info" class="muted">Loading device info...</div>

  <div class="card">
    <div class="row">
      <input type="file" id="fileInput">
      <button id="uploadBtn" onclick="uploadFile()">Upload via Wi-Fi</button>
    </div>
    <progress id="prog" value="0" max="100"></progress>
    <pre id="log">Pick any image, video, or audio file (fits within free LittleFS space).</pre>
  </div>

  <div class="card">
    <div class="row" style="justify-content:space-between;">
      <strong>Stored Files (/media)</strong>
      <div>
        <button onclick="refreshAll()">Refresh</button>
        <button class="danger" onclick="clearAll()">Clear All</button>
      </div>
    </div>
    <table>
      <thead><tr><th>Name</th><th>Size</th><th>Actions</th></tr></thead>
      <tbody id="files"></tbody>
    </table>
  </div>

<script>
const $ = id => document.getElementById(id);

async function refreshAll() {
  const info = await fetch('/api/info').then(r => r.json());
  $('info').textContent =
    `${info.chip} | IP: ${info.ip} | Free: ${(info.fs_free/1024).toFixed(1)} / ${(info.fs_total/1024).toFixed(1)} KB | BLE: ${info.ble_connected ? 'connected' : 'advertising'}`;

  const data = await fetch('/api/files').then(r => r.json());
  const tb = $('files');
  tb.innerHTML = '';
  if (!data.files.length) {
    tb.innerHTML = '<tr><td colspan="3" class="muted">No files yet</td></tr>';
    return;
  }
  for (const f of data.files) {
    const tr = document.createElement('tr');
    tr.innerHTML = `<td>${f.name}</td><td>${(f.size/1024).toFixed(1)} KB</td>
      <td>
        <a href="/api/download?name=${encodeURIComponent(f.name)}" style="color:#7ab0ff;margin-right:10px;">Download</a>
        <a href="#" onclick="delFile('${encodeURIComponent(f.name)}');return false;" style="color:#ff7b7b;">Delete</a>
      </td>`;
    tb.appendChild(tr);
  }
}

function uploadFile() {
  const file = $('fileInput').files[0];
  if (!file) return alert('Choose a file first');
  $('uploadBtn').disabled = true;
  $('prog').value = 0;
  $('log').textContent = `Uploading ${file.name} (${file.size} bytes)...`;

  const t0 = performance.now();
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/upload?name=' + encodeURIComponent(file.name));
  xhr.upload.onprogress = e => {
    if (e.lengthComputable) $('prog').value = (e.loaded / e.total) * 100;
  };
  xhr.onload = () => {
    $('uploadBtn').disabled = false;
    const dt = (performance.now() - t0) / 1000;
    const kbps = (file.size / 1024) / Math.max(dt, 0.001);
    $('log').textContent = `HTTP ${xhr.status} (${dt.toFixed(2)}s, ${kbps.toFixed(1)} KB/s)\n${xhr.responseText}`;
    refreshAll();
  };
  xhr.onerror = () => {
    $('uploadBtn').disabled = false;
    $('log').textContent = 'Upload failed (network error)';
  };
  const fd = new FormData();
  fd.append('file', file, file.name);
  xhr.send(fd);
}

async function delFile(encName) {
  await fetch('/api/files?name=' + encName, { method: 'DELETE' });
  refreshAll();
}

async function clearAll() {
  await fetch('/api/files?all=1', { method: 'DELETE' });
  refreshAll();
}

refreshAll();
</script>
</body>
</html>)HTML";

// ---------------------------------------------------------------------------
// HTTP Handlers
// ---------------------------------------------------------------------------
static void sendCorsHeaders() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET,POST,DELETE,OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

static void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

static void handleApiInfo() {
  sendCorsHeaders();
  String json = "{";
  json += "\"device\":\"" + String(DEVICE_NAME) + "\",";
  json += "\"chip\":\"" + String(ESP.getChipModel()) + "\",";
  json += "\"flash_bytes\":" + String(ESP.getFlashChipSize()) + ",";
  json += "\"free_heap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"fs_total\":" + String(LittleFS.totalBytes()) + ",";
  json += "\"fs_used\":" + String(LittleFS.usedBytes()) + ",";
  json += "\"fs_free\":" + String(fsFreeBytes()) + ",";
  json += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"sta_connected\":" + String(staConnected ? "true" : "false") + ",";
  json += "\"sta_ip\":\"" + (staConnected ? WiFi.localIP().toString() : String("")) + "\",";
  json += "\"ip\":\"" + activeIpString() + "\",";
  json += "\"ble_connected\":" + String(bleConnected ? "true" : "false") + ",";
  json += "\"ble_window\":" + String(BLE_WINDOW_BYTES);
  json += "}";
  server.send(200, "application/json", json);
}

static void handleApiFilesGet() {
  sendCorsHeaders();
  ensureMediaDir();
  bool includeHash = server.hasArg("hash") && server.arg("hash") == "1";

  String json = "{\"files\":[";
  File dir = LittleFS.open(MEDIA_DIR);
  bool first = true;
  if (dir && dir.isDirectory()) {
    File entry = dir.openNextFile();
    while (entry) {
      String rawName = entry.name();
      size_t sz = entry.size();
      entry.close();

      int slash = rawName.lastIndexOf('/');
      String shortName = (slash >= 0) ? rawName.substring(slash + 1) : rawName;
      if (!shortName.endsWith(".tmp")) {
        if (!first) json += ",";
        first = false;
        json += "{\"name\":\"" + shortName + "\",\"size\":" + String(sz);
        if (includeHash) {
          String h = computeFileSha256(String(MEDIA_DIR) + "/" + shortName);
          json += ",\"sha256\":\"" + h + "\"";
        }
        json += "}";
      }
      entry = dir.openNextFile();
    }
    dir.close();
  }
  json += "],\"fs_free\":" + String(fsFreeBytes()) + "}";
  server.send(200, "application/json", json);
}

static void handleApiFilesDelete() {
  sendCorsHeaders();
  if (server.hasArg("all") && server.arg("all") == "1") {
    clearAllMediaFiles();
    server.send(200, "application/json", "{\"ok\":true,\"cleared\":true}");
    return;
  }
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing name\"}");
    return;
  }
  String name = sanitizeFilename(server.arg("name"));
  String path = String(MEDIA_DIR) + "/" + name;
  if (!LittleFS.exists(path)) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  bool removed = LittleFS.remove(path);
  server.send(removed ? 200 : 500, "application/json",
              removed ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"remove failed\"}");
}

static void handleApiDownload() {
  sendCorsHeaders();
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing name\"}");
    return;
  }
  String name = sanitizeFilename(server.arg("name"));
  String path = String(MEDIA_DIR) + "/" + name;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
  server.streamFile(f, "application/octet-stream");
  f.close();
}

static void handleApiUploadData() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    if (bleTx.active) {
      wifiUp.active = false;
      wifiUp.ok = false;
      wifiUp.error = "BLE transfer currently in progress";
      return;
    }

    ensureMediaDir();
    String requestedName = server.hasArg("name") ? server.arg("name") : upload.filename;
    wifiUp.filename = sanitizeFilename(requestedName);
    wifiUp.finalPath = String(MEDIA_DIR) + "/" + wifiUp.filename;
    wifiUp.tmpPath = wifiUp.finalPath + ".tmp";
    wifiUp.bytesWritten = 0;
    wifiUp.elapsedMs = 0;
    wifiUp.sha256 = "";
    wifiUp.error = "";
    wifiUp.ok = false;
    wifiUp.active = true;
    wifiUp.startMs = millis();

    // Remove any existing copy first so re-uploading the same file doesn't require 2x flash
    if (LittleFS.exists(wifiUp.tmpPath)) LittleFS.remove(wifiUp.tmpPath);
    if (LittleFS.exists(wifiUp.finalPath)) LittleFS.remove(wifiUp.finalPath);

    // Quick pre-check using Content-Length if present
    if (server.hasHeader("Content-Length")) {
      size_t clen = (size_t)server.header("Content-Length").toInt();
      if (clen > fsAvailableForFile(wifiUp.finalPath) + 4096) {
        wifiUp.active = false;
        wifiUp.error = "File too large for LittleFS free space (" + String(fsFreeBytes()) + " bytes free)";
        Serial.printf("[WIFI] Rejected %s: %s\n", wifiUp.filename.c_str(), wifiUp.error.c_str());
        return;
      }
    }

    wifiUp.file = LittleFS.open(wifiUp.tmpPath, FILE_WRITE);
    if (!wifiUp.file) {
      wifiUp.active = false;
      wifiUp.error = "Failed to open LittleFS temp file";
      return;
    }

    mbedtls_sha256_init(&wifiUp.shaCtx);
    mbedtls_sha256_starts(&wifiUp.shaCtx, 0);
    wifiUp.shaInit = true;

    Serial.printf("[WIFI] Upload START: %s (free=%u B)\n",
                  wifiUp.filename.c_str(), (unsigned)fsFreeBytes());
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!wifiUp.active || !wifiUp.file) return;

    if (upload.currentSize > 0) {
      size_t written = wifiUp.file.write(upload.buf, upload.currentSize);
      if (written != upload.currentSize) {
        wifiUp.error = "LittleFS write failed (disk full?)";
        wifiUp.file.close();
        LittleFS.remove(wifiUp.tmpPath);
        if (wifiUp.shaInit) {
          mbedtls_sha256_free(&wifiUp.shaCtx);
          wifiUp.shaInit = false;
        }
        wifiUp.active = false;
        Serial.printf("[WIFI] Upload ERROR: %s\n", wifiUp.error.c_str());
        return;
      }
      mbedtls_sha256_update(&wifiUp.shaCtx, upload.buf, written);
      wifiUp.bytesWritten += written;
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (!wifiUp.active) return;

    wifiUp.file.close();
    uint8_t hash[32];
    if (wifiUp.shaInit) {
      mbedtls_sha256_finish(&wifiUp.shaCtx, hash);
      mbedtls_sha256_free(&wifiUp.shaCtx);
      wifiUp.shaInit = false;
      wifiUp.sha256 = bytesToHex(hash, sizeof(hash));
    }

    if (!LittleFS.rename(wifiUp.tmpPath, wifiUp.finalPath)) {
      LittleFS.remove(wifiUp.tmpPath);
      wifiUp.error = "Atomic rename failed";
      wifiUp.active = false;
      return;
    }

    wifiUp.elapsedMs = millis() - wifiUp.startMs;
    wifiUp.ok = true;
    wifiUp.active = false;

    float secs = max(wifiUp.elapsedMs / 1000.0f, 0.001f);
    float kbps = (wifiUp.bytesWritten / 1024.0f) / secs;
    Serial.printf("[WIFI] Upload DONE: %s (%u B in %lu ms = %.1f KB/s) sha256=%s\n",
                  wifiUp.filename.c_str(), (unsigned)wifiUp.bytesWritten,
                  (unsigned long)wifiUp.elapsedMs, kbps, wifiUp.sha256.c_str());
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (wifiUp.file) wifiUp.file.close();
    if (wifiUp.shaInit) {
      mbedtls_sha256_free(&wifiUp.shaCtx);
      wifiUp.shaInit = false;
    }
    if (!wifiUp.tmpPath.isEmpty()) LittleFS.remove(wifiUp.tmpPath);
    wifiUp.active = false;
    wifiUp.ok = false;
    wifiUp.error = "Upload aborted";
    Serial.println("[WIFI] Upload ABORTED");
  }
}

static void handleApiUploadComplete() {
  sendCorsHeaders();
  if (!wifiUp.ok) {
    String err = wifiUp.error.isEmpty() ? "Upload failed" : wifiUp.error;
    server.send(500, "application/json",
                "{\"ok\":false,\"error\":\"" + err + "\"}");
    return;
  }

  float secs = max(wifiUp.elapsedMs / 1000.0f, 0.001f);
  float kbps = (wifiUp.bytesWritten / 1024.0f) / secs;
  String json = "{";
  json += "\"ok\":true,";
  json += "\"transport\":\"wifi\",";
  json += "\"name\":\"" + wifiUp.filename + "\",";
  json += "\"size\":" + String(wifiUp.bytesWritten) + ",";
  json += "\"ms\":" + String(wifiUp.elapsedMs) + ",";
  json += "\"kbps\":" + String(kbps, 1) + ",";
  json += "\"sha256\":\"" + wifiUp.sha256 + "\",";
  json += "\"fs_free\":" + String(fsFreeBytes());
  json += "}";
  server.send(200, "application/json", json);
}

static void setupHttpServer() {
  static const char *HEADER_KEYS[] = {"Content-Length"};
  server.collectHeaders(HEADER_KEYS, 1);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/info", HTTP_GET, handleApiInfo);
  server.on("/api/files", HTTP_GET, handleApiFilesGet);
  server.on("/api/files", HTTP_DELETE, handleApiFilesDelete);
  server.on("/api/download", HTTP_GET, handleApiDownload);
  server.on("/api/upload", HTTP_POST, handleApiUploadComplete, handleApiUploadData);
  server.onNotFound([]() {
    if (server.method() == HTTP_OPTIONS) {
      sendCorsHeaders();
      server.send(204);
      return;
    }
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"not found\"}");
  });

  server.begin();
  Serial.println("[WIFI] HTTP server listening on port 80");
}

// ---------------------------------------------------------------------------
// BLE Callbacks & Main-Loop Transfer Engine
// ---------------------------------------------------------------------------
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

    // Defer execution to loop() so LittleFS/Wi-Fi never run inside BTC task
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

static void setupBle() {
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
  adv->setMinPreferred(0x06);  // Helps iOS / Windows negotiate fast 7.5ms intervals
  adv->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.printf("[BLE] Advertising as \"%s\" (service %s)\n",
                DEVICE_NAME, BLE_SERVICE_UUID);
}

static void processBleCommand(const String &cmd) {
  Serial.printf("[BLE] CMD: %s\n", cmd.c_str());

  if (cmd == "INFO") {
    String resp = "INFO:" + String(fsFreeBytes()) + ":" +
                  String(LittleFS.totalBytes()) + ":" + activeIpString();
    bleNotify(resp);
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
      return;
    }

    bleTx.file = LittleFS.open(bleTx.tmpPath, FILE_WRITE);
    if (!bleTx.file) {
      bleNotify("ERR:OPEN_FAILED");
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

    Serial.printf("[BLE] Transfer START: %s (%u B)\n",
                  bleTx.filename.c_str(), (unsigned)expectedSize);
    bleNotify("READY:" + String(BLE_WINDOW_BYTES) + ":" + String(avail));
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
    prefs.begin("evapulse", false);
    prefs.putString("wifi_ssid", ssid);
    prefs.putString("wifi_pass", pass);
    prefs.end();

    if (connectSta(ssid, pass, 10000)) {
      bleNotify("WIFI_OK:" + WiFi.localIP().toString());
    } else {
      bleNotify("WIFI_ERR:CONNECT_FAILED");
    }
    return;
  }

  bleNotify("ERR:UNKNOWN_CMD");
}

static void serviceBleTransfer() {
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

  // Finalize only after END was requested AND ring buffer is completely empty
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
      return;
    }

    if (!LittleFS.rename(bleTx.tmpPath, bleTx.finalPath)) {
      LittleFS.remove(bleTx.tmpPath);
      bleTx.active = false;
      bleTx.endRequested = false;
      bleNotify("ERR:RENAME_FAILED");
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
    bleTx.active = false;
    bleTx.endRequested = false;
    bleNotify(doneMsg);
  }
}

// ---------------------------------------------------------------------------
// Serial Console Helpers
// ---------------------------------------------------------------------------
static void printStatus() {
  Serial.println("--- EvaPulse Sync Status ---");
  Serial.printf("Chip:     %s | Flash: %u KB | Free Heap: %u B\n",
                ESP.getChipModel(), (unsigned)(ESP.getFlashChipSize() / 1024),
                (unsigned)ESP.getFreeHeap());
  Serial.printf("LittleFS: %u / %u B used (%u B free)\n",
                (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes(),
                (unsigned)fsFreeBytes());
  Serial.printf("Wi-Fi AP: \"%s\" @ http://%s\n",
                AP_SSID, WiFi.softAPIP().toString().c_str());
  if (staConnected) {
    Serial.printf("Wi-Fi STA:\"%s\" @ http://%s (http://%s.local)\n",
                  staSsid.c_str(), WiFi.localIP().toString().c_str(), MDNS_HOST);
  } else {
    Serial.println("Wi-Fi STA: not connected");
  }
  Serial.printf("BLE:      \"%s\" (%s)\n",
                DEVICE_NAME, bleConnected ? "connected" : "advertising");
  Serial.println("----------------------------");
}

static void handleSerialConsole() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.isEmpty()) return;

  if (line == "status") {
    printStatus();
  } else if (line == "files") {
    ensureMediaDir();
    File dir = LittleFS.open(MEDIA_DIR);
    Serial.println("--- /media files ---");
    File f = dir.openNextFile();
    int n = 0;
    while (f) {
      Serial.printf("  %s (%u B)\n", f.name(), (unsigned)f.size());
      f.close();
      f = dir.openNextFile();
      n++;
    }
    dir.close();
    if (n == 0) Serial.println("  (empty)");
  } else if (line == "clear") {
    clearAllMediaFiles();
    Serial.printf("[FS] Cleared /media (free=%u B)\n", (unsigned)fsFreeBytes());
  } else if (line == "clearwifi") {
    prefs.begin("evapulse", false);
    prefs.remove("wifi_ssid");
    prefs.remove("wifi_pass");
    prefs.end();
    WiFi.disconnect(false);
    staConnected = false;
    Serial.println("[WIFI] Cleared saved STA credentials");
  } else if (line.startsWith("wifi ")) {
    int sp = line.indexOf(' ', 5);
    if (sp < 0) {
      Serial.println("Usage: wifi <ssid> <password>");
      return;
    }
    String ssid = line.substring(5, sp);
    String pass = line.substring(sp + 1);
    prefs.begin("evapulse", false);
    prefs.putString("wifi_ssid", ssid);
    prefs.putString("wifi_pass", pass);
    prefs.end();
    connectSta(ssid, pass, 10000);
  } else {
    Serial.println("Commands: status | files | clear | wifi <ssid> <pass> | clearwifi");
  }
}

// ---------------------------------------------------------------------------
// Arduino Entry Points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("=== EvaPulse Wi-Fi & BLE Transfer Testbench ===");

  if (!LittleFS.begin(true)) {
    Serial.println("[FS] ERROR: LittleFS mount failed!");
  } else {
    ensureMediaDir();
    Serial.printf("[FS] LittleFS mounted: %u KB total, %u KB free\n",
                  (unsigned)(LittleFS.totalBytes() / 1024),
                  (unsigned)(fsFreeBytes() / 1024));
  }

  setupWifi();
  setupHttpServer();
  setupBle();
  printStatus();
}

void loop() {
  server.handleClient();
  serviceBleTransfer();
  handleSerialConsole();
  delay(1);
}
