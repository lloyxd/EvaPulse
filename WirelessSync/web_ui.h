#pragma once
#include <Arduino.h>

// Zero-install browser companion page served directly from ESP32 PROGMEM.
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>EvaPulse Sync & Play</title>
<style>
  body { font-family: system-ui, sans-serif; background: #0f1115; color: #e6e9ef; max-width: 640px; margin: 24px auto; padding: 0 16px; }
  h1 { font-size: 1.4rem; margin-bottom: 4px; }
  .card { background: #181c24; border: 1px solid #2a3140; border-radius: 10px; padding: 16px; margin: 14px 0; }
  .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  input[type=text], input[type=password] { background: #0b0d11; color: #e6e9ef; border: 1px solid #2e3646; border-radius: 6px; padding: 8px 10px; }
  button { background: #4c8bf5; color: #fff; border: 0; border-radius: 7px; padding: 9px 14px; cursor: pointer; font-weight: 600; }
  button.secondary { background: #364154; }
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
  <h1>EvaPulse Wi-Fi Sync &amp; Display</h1>
  <div id="info" class="muted">Loading device info...</div>

  <div class="card">
    <div class="row">
      <input type="file" id="fileInput">
      <button id="uploadBtn" onclick="uploadFile()">Upload via Wi-Fi</button>
      <button class="secondary" onclick="switchToBle()">Switch to BLE</button>
    </div>
    <progress id="prog" value="0" max="100"></progress>
    <pre id="log">Upload .evav videos, 128x128 .jpg images, or .mp3 audio files.</pre>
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

  <div class="card">
    <strong>Configure Home Wi-Fi (2.4 GHz)</strong>
    <div class="row" style="margin-top:8px;">
      <input type="text" id="wifiSsid" placeholder="SSID">
      <input type="password" id="wifiPass" placeholder="Password">
      <button onclick="saveWifi()">Save &amp; Reboot</button>
    </div>
  </div>

<script>
const $ = id => document.getElementById(id);

async function refreshAll() {
  const info = await fetch('/api/info').then(r => r.json());
  $('info').textContent =
    `${info.chip} | ${info.screen_w}x${info.screen_h} | IP: ${info.ip} | Free: ${(info.fs_free/1024).toFixed(1)}/${(info.fs_total/1024).toFixed(1)} KB | Heap: ${(info.free_heap/1024).toFixed(1)} KB | Playing: ${info.playing || 'none'}`;

  const data = await fetch('/api/files').then(r => r.json());
  const tb = $('files');
  tb.innerHTML = '';
  if (!data.files.length) {
    tb.innerHTML = '<tr><td colspan="3" class="muted">No files yet</td></tr>';
    return;
  }
  for (const f of data.files) {
    const playable = /\.(evav|jpe?g)$/i.test(f.name);
    const tr = document.createElement('tr');
    tr.innerHTML = `<td>${f.name}</td><td>${(f.size/1024).toFixed(1)} KB</td>
      <td>
        ${playable ? `<a href="#" onclick="playFile('${encodeURIComponent(f.name)}');return false;" style="color:#6ee7b7;margin-right:10px;">Play</a>` : ''}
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

async function playFile(encName) {
  await fetch('/api/play?name=' + encName, { method: 'POST' });
  refreshAll();
}

async function delFile(encName) {
  await fetch('/api/files?name=' + encName, { method: 'DELETE' });
  refreshAll();
}

async function clearAll() {
  await fetch('/api/files?all=1', { method: 'DELETE' });
  refreshAll();
}

async function switchToBle() {
  await fetch('/api/mode?m=ble', { method: 'POST' });
  $('log').textContent = 'Switching to BLE mode (rebooting)...';
}

async function saveWifi() {
  const ssid = $('wifiSsid').value.trim();
  const pass = $('wifiPass').value;
  if (!ssid) return alert('Enter a 2.4 GHz SSID');
  const res = await fetch('/api/wifi?ssid=' + encodeURIComponent(ssid) + '&pass=' + encodeURIComponent(pass), { method: 'POST' });
  $('log').textContent = await res.text();
}

refreshAll();
</script>
</body>
</html>)HTML";
