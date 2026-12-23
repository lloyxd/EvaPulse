# WirelessSync Troubleshooting Guide

| Issue | Likely Cause | Fix |
| --- | --- | --- |
| White screen on 1.44" display | Display not initialized or raw `.mp4` uploaded instead of `.evav`/`.jpg` | Flash latest `WirelessSync.ino` and pass `--convert` when uploading `.mp4`/images |
| `BleakError: Unreachable` on Windows | ESP32 is in Wi-Fi mode, or BLE chunk > 240 B | Hold `BOOT` 1.5 s (or `POST /api/mode?m=ble`) to enter BLE mode; keep `--ble-chunk 240` |
| BLE scanner shows `dev.name = None` | Windows BLE cache drops name on fast reconnects | Handled automatically by matching Service UUID `e7a00001-5055-4c53-4500-000000000001` |
| ESP32 cannot connect to router Wi-Fi | 5 GHz SSID used | ESP32 / ESP32-S3 only supports **2.4 GHz** Wi-Fi networks |
| `Upload rejected: File too large` | Exceeded ~880 KB usable LittleFS on 4 MB DevKit V1 | Pass `--clear`, shorten `--duration`, or lower `--max-kb` |
| `http://evapulse.local` not found | ESP32 is in BLE mode or SoftAP mode | Check Serial `status`, use direct IP (`192.168.1.x` or `192.168.4.1`), or switch to Wi-Fi mode |
