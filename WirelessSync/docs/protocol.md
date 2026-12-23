# EvaPulse Wireless Sync Wire Protocol

Defines the HTTP REST and Bluetooth LE GATT protocols exposed by `WirelessSync` so browser UIs, PC tools, and future mobile companion apps (`feat/companion-app`) share one contract.

## 1. Wi-Fi HTTP REST API (Port `80`, mDNS `evapulse.local`)

All endpoints return JSON (except `/` and `/api/download`) with CORS enabled (`Access-Control-Allow-Origin: *`).

| Method & Path | Query / Body | Description |
| --- | --- | --- |
| `GET /` | — | Embedded zero-install browser companion page (`PROGMEM`) |
| `GET /api/info` | — | Returns `device`, `board`, `chip`, `mode`, `screen_w`, `screen_h`, `playing`, `flash_bytes`, `free_heap`, `max_alloc_heap`, `fs_total`, `fs_used`, `fs_free`, `ip`, `sta_connected` |
| `GET /api/files` | `?hash=1` *(opt)* | Lists stored `/media` files with sizes and optional SHA-256 |
| `POST /api/upload` | `?name=<filename>` + `multipart/form-data` (`file`) | Streams file to `<name>.tmp`, verifies LittleFS capacity, computes SHA-256, atomically renames, and auto-plays `.evav`/`.jpg` |
| `GET /api/download` | `?name=<filename>` | Streams raw file bytes back for integrity readback |
| `DELETE /api/files` | `?name=<filename>` or `?all=1` | Deletes one file or wipes `/media` |
| `POST /api/play` | `?name=<filename>` | Immediately starts playing a stored `.evav` or `.jpg` |
| `POST /api/mode` | `?m=ble\|wifi` | Persists target radio mode in NVS and reboots cleanly |
| `POST /api/wifi` | `?ssid=<ssid>&pass=<pass>` | Saves 2.4 GHz Wi-Fi credentials to NVS and reboots into STA mode |

## 2. Bluetooth LE GATT Service (`EvaPulse-Sync`)

- **Service UUID:** `e7a00001-5055-4c53-4500-000000000001`
- **Control Characteristic (`Write`, `WriteNR`, `Notify`):** `e7a00002-5055-4c53-4500-000000000001`
- **Data Characteristic (`Write`, `WriteNR`):** `e7a00003-5055-4c53-4500-000000000001`

### Control Commands & Replies
| Client Write (`Ctrl`) | ESP32 Notify (`Ctrl`) | Purpose |
| --- | --- | --- |
| `INFO` | `INFO:<fs_free>:<fs_total>:<ip_or_mode>` | Query storage and active mode |
| `LIST` | `LIST:<name>=<size>,...` | List stored `/media` files |
| `PLAY:<name>` | `PLAY_OK:<name>` / `ERR:PLAY_FAILED` | Switch active media on TFT |
| `DEL:<name>` | `DEL_OK:<name>` / `ERR:NOT_FOUND` | Delete one stored file |
| `CLEAR` | `CLEARED:<fs_free>` | Wipe `/media` |
| `START:<name>:<size>` | `READY:<window_bytes>:<avail_bytes>` | Start atomic upload to `<name>.tmp` |
| *(binary chunks on `Data`)* | `ACK:<bytes_written>` *(every window)* | Windowed flow control (cap chunks at 240 B) |
| `END` | `DONE:<size>:<sha256>:<ms>` / `ERR:...` | Finalize, verify size, atomic rename, auto-play |
| `ABORT` | `ABORTED` | Cancel active transfer and remove `.tmp` |
| `MODE:WIFI` | `MODE_OK:WIFI` | Save Wi-Fi mode in NVS and reboot |
| `WIFI:<ssid>\t<pass>` | `WIFI_SAVED:REBOOTING` | Save 2.4 GHz credentials and reboot into Wi-Fi mode |
