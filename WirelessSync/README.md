# EvaPulse — Wi-Fi & BLE Transfer Testbench (`WirelessSync`)

Minimal standalone firmware + Python test client to verify **Wi-Fi (HTTP)** and **Bluetooth LE (GATT)** file transfers into ESP32 `LittleFS` (`/media/`) with **SHA-256 integrity checks** and speed measurements.

> Uses **BLE** (not Bluetooth Classic) so the exact same transfer protocol works on both the current **ESP32 DevKit V1** prototype and the target **ESP32-S3-DevKitC-1 (`N16R8`)**.

## Arduino IDE Settings (ESP32 DevKit V1 — 4 MB Flash)

- **Board:** `ESP32 Dev Module`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)` *(required so Wi-Fi + BLE fit alongside ~960 KB LittleFS)*

*(On ESP32-S3 `N16R8`, select a 16 MB partition scheme with a larger LittleFS/FATFS partition.)*

## 1. Quick Wi-Fi Test (No Extra Software Needed)

1. Flash `WirelessSync/WirelessSync.ino` and open Serial Monitor at `115200` baud.
2. On your phone or PC, join Wi-Fi **`EvaPulse-Sync`** (password: **`evapulse123`**).
3. Open **`http://192.168.4.1`** in your browser and upload any image, video, or MP3 (up to ~900 KB on the 4 MB DevKit V1).
4. Or run the automated SHA-256 + readback benchmark from PC:
   ```powershell
   python WirelessSync/test_transfer.py --wifi --host 192.168.4.1 --size-kb 256 --clear
   ```

## 2. Quick Bluetooth LE (BLE) Test

1. Install `bleak` once on your PC:
   ```powershell
   pip install bleak
   ```
2. Run a BLE file transfer with SHA-256 verification:
   ```powershell
   python WirelessSync/test_transfer.py --ble --size-kb 64
   ```

## 3. BLE-to-Wi-Fi Provisioning + Side-by-Side Comparison

You can send your home Wi-Fi credentials to the ESP32 over BLE so both your PC and ESP32 stay on the same router (no switching Wi-Fi networks):

```powershell
python WirelessSync/test_transfer.py --provision-wifi "YourSSID" "YourPassword" --both --size-kb 64 --clear
```

Or test a real media file:

```powershell
python WirelessSync/test_transfer.py --both --host evapulse.local --file path/to/sample.jpg --clear
```

## Serial Commands (`115200` baud)

- `status` — show chip, LittleFS free space, Wi-Fi AP/STA IPs, and BLE state
- `files` — list uploaded files in `/media`
- `wifi <ssid> <pass>` — save & connect to home Wi-Fi
- `clearwifi` — forget saved home Wi-Fi
- `clear` — delete all files in `/media`
