# EvaPulse — Wi-Fi & BLE Transfer + Live TFT Playback (`WirelessSync`)

Standalone firmware + Python client to verify **Wi-Fi (HTTP)** and **Bluetooth LE (GATT)** media transfers into ESP32 `LittleFS` (`/media/`) with **SHA-256 verification** and **live 1.44" `ST7735S` (`128×128`) playback**.

> Uses **BLE** (not Bluetooth Classic) and **dedicated single-radio mode** (Wi-Fi or BLE active at a time) so the 0-PSRAM ESP32 DevKit V1 keeps ~130+ KB free heap alongside `JPEGDEC` + `LittleFS`, while scaling cleanly to **ESP32-S3 (`N16R8`)**.

## Arduino IDE Settings (ESP32 DevKit V1 — 4 MB Flash)

- **Board:** `ESP32 Dev Module`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`

## Controls (`BOOT` Button — `GPIO 0`)

- **Short press:** Cycle through playable `.evav` videos / `.jpg` images in `/media`
- **Hold ≥ 1.5 s:** Toggle between **BLE Mode** and **Wi-Fi Mode** (saved in NVS)

## 1. Transfer & Play a Video over Bluetooth LE

```powershell
pip install bleak
python WirelessSync/test_transfer.py --ble --ble-fast --ble-delay-ms 2 --convert --fps 12 --duration 4 --max-kb 180 --file "VideoFile/clip.mp4"
```

## 2. Transfer & Play a Video over Wi-Fi

Switch to Wi-Fi mode (hold `BOOT` 1.5 s, type `mode wifi` in Serial, or provision via BLE):

```powershell
python WirelessSync/test_transfer.py --wifi --host evapulse.local --convert --fps 12 --duration 6 --max-kb 450 --file "VideoFile/clip.mp4"
```

Or open **`http://evapulse.local`** (or **`http://192.168.4.1`** in SoftAP mode) in any phone/PC browser to upload, play, download, or delete files.

## Serial Commands (`115200` baud)

- `status` — show active mode, free heap, LittleFS space, IP/BLE state, and active video
- `files` — list files in `/media`
- `mode ble` / `mode wifi` — switch active radio mode and reboot
- `wifi <ssid> <pass>` — save home Wi-Fi credentials and reboot into Wi-Fi mode
- `clearwifi` — forget saved home Wi-Fi
- `clear` — delete all files in `/media`
