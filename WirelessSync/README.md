# EvaPulse — Wi-Fi & BLE Transfer + Live TFT Playback (`WirelessSync`)

Modular ESP32 firmware + Python sync library/CLI to transfer **images (`.jpg`)**, **videos (`.evav`)**, and **music (`.mp3`)** over **Wi-Fi (HTTP)** or **Bluetooth LE (GATT)** into `LittleFS` (`/media/`) with **SHA-256 verification** and live `ST7735S` playback.

## Documentation

- [Wire Protocol (HTTP REST & BLE GATT)](docs/protocol.md)
- [`.evav` Binary Video Container Spec](docs/evav-format.md)
- [Board Targets, Pinouts & S3 16 MB Partition Table](docs/board-targets.md)
- [Troubleshooting Guide](docs/troubleshooting.md)

## Arduino IDE Settings (ESP32 DevKit V1 — 4 MB Flash)

- **Board:** `ESP32 Dev Module`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)` *(~896 KB usable LittleFS)*
- *(For ESP32-S3 `N16R8`, use `partitions_s3_16mb.csv` for 11.75 MB LittleFS + OTA.)*

## Python Setup & Unit Tests

```powershell
pip install -r WirelessSync/requirements.txt
$env:PYTHONPATH = "WirelessSync"
python -m unittest discover -s WirelessSync/tests -v
```

## Quick Commands

### Controls on Board (`BOOT` Button)
- **Short press:** Cycle playable `.evav` videos / `.jpg` images in `/media`
- **Hold ≥ 1.5 s:** Toggle between dedicated **BLE Mode** and **Wi-Fi Mode** (persisted in NVS)

### Transfer & Play over Bluetooth LE
```powershell
python WirelessSync/test_transfer.py --ble --ble-fast --ble-delay-ms 2 --convert --fps 12 --duration 4 --max-kb 180 --file "VideoFile/clip.mp4"
```

### Transfer & Play over Wi-Fi
```powershell
python WirelessSync/test_transfer.py --wifi --host evapulse.local --convert --fps 12 --duration 6 --max-kb 450 --file "VideoFile/clip.mp4"
```

### Remote Control & Inspection
```powershell
python WirelessSync/test_transfer.py --wifi --host evapulse.local --list
python WirelessSync/test_transfer.py --wifi --host evapulse.local --play clip.evav
python WirelessSync/test_transfer.py --wifi --host evapulse.local --mode ble
python WirelessSync/test_transfer.py --ble --provision-wifi "Your24GHzSSID" "YourPassword"
python WirelessSync/test_transfer.py --inspect path/to/video.evav
```
