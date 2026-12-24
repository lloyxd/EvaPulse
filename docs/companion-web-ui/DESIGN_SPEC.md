# EvaPulse Companion Web Application — UI/UX Design Specification

This document is the written companion to the three visual design boards:

- [`01-journey-and-dashboard.html`](01-journey-and-dashboard.html) — journey map, Page 1 dashboard, Page 2 mode picker
- [`02-framing-and-compression.html`](02-framing-and-compression.html) — Page 3 framing/trim, Page 4 compression budget
- [`03-transfer-and-library.html`](03-transfer-and-library.html) — Page 5 transfer, Page 6 library/mixer/settings

The companion converts media on the phone or PC, then sends ESP32-safe files over the existing `WirelessSync` HTTP REST and BLE GATT contracts. The ESP32 never transcodes `.mp4`, `.m4a`, or camera photos.

Protocol source of truth: `WirelessSync/docs/protocol.md` on branch `feat/wireless-sync`.

---

## 1. Product Intent

EvaPulse is a desk companion with two independent outputs:

| Slot | Hardware | Plays |
| --- | --- | --- |
| **Screen Slot** | SPI TFT (`128×128` `ST7735S` today, `240×320` `ST7789V` on the S3 target) | `.jpg` stills and `.evav` video loops |
| **Speaker Slot** | `MAX98357A` I2S mono amp | stripped-ID3 `.mp3` |

The UI must always answer **what is playing where**. Users can send video with sound, silent video, sound only, a still image, or a mixed visual + separate audio pair.

Design principles:

1. **Convert on the sender.** Every upload is already a baseline `.jpg`, `.evav`, or mono `.mp3`.
2. **Label destinations before, during, and after transfer.** Dropzones, compression cards, progress chips, and the library all show Screen vs Speaker.
3. **One radio at a time.** Wi-Fi and BLE never run together in the companion flow. Dedicated single-radio mode keeps ~130 KB free heap on ESP32 DevKit V1.
4. **Adapt to the connected panel.** Framing and encode size come from `GET /api/info` (`screen_w`, `screen_h`), not from a hardcoded mockup.

---

## 2. End-to-End User Journey

Board 1 shows a compact five-step map. The live product journey expands the last step so transfer and library stay distinct:

```text
1. Connect  →  2. Pick Mode  →  3. Frame & Trim  →  4. Auto-Compress  →  5. Transfer (Wi-Fi / BLE)  →  6. Live Playback & Library
```

| Step | User goal | Success state | Primary page |
| --- | --- | --- | --- |
| **1. Connect** | Reach the device over Wi-Fi or BLE | Device badge, radio pill, storage bar, and Screen/Speaker slots populate | Page 1 |
| **2. Pick Mode** | Choose Video + Sound, Video Only, Sound Only, or Mix / Image + Sound | Dropzones show `GOES TO SCREEN` and/or `GOES TO SPEAKER` | Page 2 |
| **3. Frame & Trim** | Crop or letterbox the visual; trim video/audio | Exact TFT preview matches the chosen framing | Page 3 |
| **4. Auto-Compress** | Produce ESP32-safe files that fit LittleFS | Budget bar is green; destination strip names both output files | Page 4 |
| **5. Transfer** | Send over Wi-Fi or BLE, with optional BLE→Wi-Fi handoff | SHA-256 verify completes; playback resumes | Page 5 |
| **6. Live Playback & Library** | See, remix, and manage what is on Screen and Speaker | Dual-slot mixer + library actions match the physical device | Page 6 |

Wizard chrome on Pages 3–5 uses the four send steps: `1. Upload` · `2. Frame & Fit` · `3. Compress` · `4. Send`. Dashboard and Library sit outside the wizard so the user can return home at any time.

Sound Only skips visual framing. Mix with a still image skips video trim on the Screen Slot and still offers audio trim on the Speaker Slot.

---

## 3. Information Architecture — Six Pages

```text
Companion
├── Page 1  Home / Dashboard          “What is playing where”
├── Page 2  Pick Mode & Upload        four send modes + destination dropzones
├── Page 3  Frame & Trim Studio       crop vs letterbox, TFT preview, trim
├── Page 4  Auto-Compress             LittleFS budget + ESP32-safe outputs
├── Page 5  Transfer                  Wi-Fi vs BLE, progress, verify
└── Page 6  Library, Mixer, Settings  dual-slot live control + radio
```

Global chrome (all pages after connect):

- Device identity: `EvaPulse · <board> · <screen_w>×<screen_h>`
- Connection pill: `Wi-Fi Connected` or `BLE Ready`
- Storage: `fs_used / fs_total` with a note that ESP32-S3 `N16R8` targets ~11.75 MB LittleFS
- Primary CTA: `+ Send New Media`

### 3.1 Dual-Slot Playback Model

Every live surface (Page 1 hero, Page 5 destination chips, Page 6 mixer) uses the same two slots:

| Slot | Label | Contents |
| --- | --- | --- |
| Left / first | **Screen (Display)** | Filename, type badge (`VIDEO · 12 fps`, `IMAGE · still`), TFT bezel preview |
| Right / second | **Speaker (Audio)** | Filename, type badge (`SYNCED AUDIO`, `SEPARATE MP3`, `MUTED`), waveform, volume |

A center **link pill** states the relationship. Users must be able to tell these four playback states apart at a glance:

| State | Screen Slot | Speaker Slot | Link pill | Typical cause |
| --- | --- | --- | --- | --- |
| **Synced (Video + Audio)** | `.evav` from the same source | matching `.mp3` with the same stem | `🔗 SYNCED` · Video + Audio together | Video + Sound send, or Library `Play Synced` |
| **Video Only (No Sound)** | `.evav` | unchanged, muted, or empty | `VIDEO ONLY` · Speaker unchanged | Video Only send, or Library `Video Only` |
| **Sound Only** | unchanged visual | `.mp3` | `SOUND ONLY` · Screen unchanged | Sound Only send, or Library `Play on Speaker` |
| **Mixed (Separate Image/Video + Separate Audio)** | independent `.jpg` or `.evav` | independent `.mp3` | `⚡ INDEPENDENT` · Separate Screen + Speaker | Mix send, or unlinking a synced pair |

Rules:

- Never show a single “Now Playing” title that hides which output it belongs to.
- Changing the Screen Slot in Video Only or Mix must not silently replace the Speaker Slot.
- Changing the Speaker Slot in Sound Only must not silently replace the Screen Slot.
- Synced pairs share a stem (`cruel_angels_thesis.evav` + `cruel_angels_thesis.mp3`). Independent pairs may have unrelated names (`beach_sunset.jpg` + `lofi_study.mp3`).
- Empty slots read `Nothing on Screen` / `Speaker idle`, never a blank card.

### 3.2 Page 1 — Device Dashboard

Hero **Playing Right Now** split deck:

- Screen card: realistic TFT bezel, type badge, filename, `Change Visual`, `Pause` / `Resume`
- Center pill toggles the preview between Synced and Independent so the model is obvious
- Speaker card: waveform, badge, title, volume slider (default **15%**, Q24 smooth gain), `Mute`

Storage example on DevKit V1: `540 / 896 KB`. Connection pill can show Wi-Fi or BLE without implying both radios are up.

### 3.3 Page 2 — Pick Mode & Upload

Four mode cards retarget the dropzones immediately:

| Mode | Screen dropzone | Speaker dropzone | Framing | Outputs |
| --- | --- | --- | --- | --- |
| **Video + Sound** | one synced video (`.mp4` `.mov` `.gif`) | audio extracted from the same file | yes | `<stem>.evav` + `<stem>.mp3` |
| **Video Only** | silent video | `SPEAKER UNCHANGED` | yes | `<stem>.evav` only |
| **Sound Only** | `SCREEN UNCHANGED` | music / SFX (`.mp3` `.m4a` `.wav`) | skip visual frame | `<stem>.mp3` only |
| **Mix / Image + Sound** | image or video (`.mp4` `.mov` `.gif` `.jpg` `.png`) | optional separate audio | yes for the visual | visual file + optional `.mp3` |

Each active dropzone shows a destination tag (`📺 GOES TO SCREEN` / `🔊 GOES TO SPEAKER`), accepted formats, and drag-or-browse copy. `Next: Frame & Trim →` stays disabled until required files are present.

### 3.4 Page 3 — Frame & Trim Studio

See [Section 4](#4-framing--crop-rules-video--image).

### 3.5 Page 4 — Auto-Compress

See [Section 5](#5-sender-side-compression-guardrails).

### 3.6 Page 5 — Transfer & Live Progress

Two method cards:

- **Wi-Fi Transfer** — `FAST · ~30–200 KB/s`, target `http://evapulse.local` or `EvaPulse-Sync` hotspot, recommended for videos, music, and multi-file sync
- **Bluetooth LE Transfer** — `DIRECT · ~12 KB/s`, target `EvaPulse-Sync (BLE GATT)`, good for images, short clips, and setup

Selecting BLE for a payload **> 300 KB** shows: *Your file is N KB. You can still send via Bluetooth, or tap **Switch ESP32 to Wi-Fi via BLE** to send 3–10× faster.*

Progress pipeline:

1. Compressed (size ready)
2. Space Checked (LittleFS has room after the 16 KB margin)
3. Sending via Wi-Fi or BLE (`%` · `KB/s`)
4. SHA-256 Verify & Auto-Play

Status note: *ESP32 paused playback while writing LittleFS flash — your video & music will start automatically when complete.* Destination chips repeat Screen and Speaker filenames.

### 3.7 Page 6 — Library, Mixer & Settings

- Compact **Now Playing Where** strip with Screen slot, Speaker slot, Play/Pause, volume, and Sync / Unlink
- Library filters: `All` · `Videos` · `Images` · `Audio`
- Row actions by type:
  - Synced pair: `Play Synced`, `Video Only`, delete
  - Video only: `Play on Screen`, delete
  - Image: `ON SCREEN` badge when active, delete
  - Audio: `ON SPEAKER` badge when active, `Play on Speaker`, delete
- Settings footer: dedicated **Wi-Fi Mode** / **BLE Mode** switch, 2.4 GHz SSID + password, `Save & Connect`, `Clear All Storage` (confirm)

---

## 4. Framing & Crop Rules (Video & Image)

Framing runs for every Screen Slot visual (video **and** still image). The studio always shows:

1. Original source canvas (example `1280×720` 16:9) with overlay
2. **Exact ESP32 screen preview** in a TFT bezel
3. Display target taken from the device: `128×128` `ST7735S` or `240×320` `ST7789V`

`GET /api/info` supplies `screen_w` and `screen_h`. The companion must encode to those dimensions. Board 2 includes a display toggle only as a design preview; the live app locks the toggle to the connected hardware.

### 4.1 Auto Fill Screen (Crop)

- Default for casual clips and photos
- Scale the source so it **covers** the panel, then crop overflow
- Interactive **focus box** with the panel aspect ratio:
  - `128×128` → square `1:1`
  - `240×320` → portrait `3:4`
- User can drag the box, **Center**, **Pan**, and **Zoom**
- Dim the discarded region so it is obvious what will be cut
- Result: every TFT pixel is picture; no bars

### 4.2 Fit Whole Frame (Letterbox)

- Use when the whole shot must remain visible (titles, group photos, UI recordings)
- Scale the source so it **fits inside** the panel; nothing is cropped
- Fill unused bars with one of:
  - **Pure Black** (default, cheapest to encode)
  - **Soft Blur** (scaled/blurred source behind the fitted frame)
  - **Match Color** (solid fill sampled from the source edge/average)
- Result: full composition visible; bars are part of the encoded frame (the ESP32 still receives a full-size `.jpg` / `.evav` frame)

### 4.3 Trim

Visible for video and audio:

- Timeline with start/end handles
- Presets: `Full <duration>`, `90s Opening`, `15s Loop`, `Custom`
- Copy: *Shorter clips = higher FPS & sharper picture on 4 MB ESP32*
- Synced Video + Sound uses **one** trim range for both the `.evav` and the extracted `.mp3` so they stay aligned

Image framing has no trim bar.

---

## 5. Sender-Side Compression Guardrails

The companion guarantees ESP32-compatible outputs. Raw `.mp4`, progressive JPEG, stereo MP3, and files with ID3/Xing headers are rejected or rewritten before transfer.

### 5.1 Budget

```text
usable_bytes = fs_free - 16384     # 16 KB LittleFS safety margin
```

- Read `fs_free` from `GET /api/info` (Wi-Fi) or `INFO` (BLE)
- Multi-file sends (synced `.evav` + `.mp3`) must fit **sum of outputs** in `usable_bytes`
- If a same-name file already exists, the device deletes it before writing `.tmp`; the UI still budgets against current `fs_free` and warns on replace
- Budget card: `Estimated Output` vs `Free on ESP32`, green `Fits cleanly — N KB spare`, or a blocking `Too large` state
- **Auto-Fit to ESP32** walks the ladders below until the payload fits or the floor is reached

DevKit V1 usable LittleFS is ~896 KB. S3 `N16R8` is ~11.75 MB. The UI always uses live `fs_total` / `fs_free`.

### 5.2 Images → `.jpg`

| Rule | Value |
| --- | --- |
| Codec | Baseline JPEG, **`4:2:0`**, **non-progressive**, `optimize=False` |
| Color | RGB |
| Size | Exactly `screen_w × screen_h` after crop or letterbox |
| Default quality | `Q=80`, then step down if needed to fit |
| Filename | sanitized stem + `.jpg` |

### 5.3 Videos → `.evav`

Self-contained container (magic `EVAV`, version `1`):

- Header: width, height, fps, frame_count
- Offset table + concatenated baseline `4:2:0` non-progressive JPEG frames
- Encode size = connected `screen_w × screen_h`
- FPS range **4–15** (UI default near 10–12; long clips on 4 MB flash may land at 4 fps)
- JPEG quality ladder: **Q = 75, 65, 55, 45, 35, 25, 18** (UI may also expose 18–80)
- Auto-fit order: lower Q first; if still too large, drop FPS; if still too large, shorten duration / drop trailing frames
- Video Only strips audio (`-an` equivalent) and can spend the saved budget on higher FPS / Q

### 5.4 Audio → `.mp3`

| Rule | Value |
| --- | --- |
| Channels | **Mono** |
| Sample rate | **22.05 kHz** or **44.1 kHz** |
| Bitrate | **32–96 kbps** (ladder also includes 40 / 48 / 56 / 64 / 80) |
| Container hygiene | `-write_xing 0 -id3v2_version 0` (stripped ID3) |
| Default preference | 44.1 kHz when the budget allows; 22.05 kHz when fitting long tracks on DevKit V1 |

Video Only greys the audio card with **Muted / Speaker Unchanged**.

### 5.5 Quality presets

| Preset | Bias |
| --- | --- |
| **Auto Balanced (Recommended)** | mid FPS, mid Q, mid bitrate, auto-fit on |
| **Smoother Motion (Higher FPS)** | raise FPS first, spend less on Q |
| **Sharper Image (Higher Q)** | raise JPEG Q first, spend less on FPS |
| **Best Audio** | prefer 44.1 kHz and higher kbps; visual takes the remaining budget |

### 5.6 Synced pairing metadata / naming

LittleFS stores a flat `/media` directory. Pairing is a **filename convention**, not a sidecar file (the current protocol has no metadata object).

| Item | Rule |
| --- | --- |
| Stem | `[A-Za-z0-9_-]`, max 36 characters, from the source name |
| Synced video | `<stem>.evav` |
| Synced audio | `<stem>.mp3` |
| Silent video | `<stem>.evav` with **no** matching `.mp3` |
| Independent mix | visual stem and audio stem may differ |
| Collision | if `<stem>.mp3` already exists as unrelated audio, append `_av` to the synced pair |

Companion-side pairing record (kept in the browser session, not uploaded):

```text
{ stem, screen: "<stem>.evav", speaker: "<stem>.mp3", mode: "synced", trim_start_ms, trim_end_ms, fps, jpeg_q, audio_kbps, sample_rate }
```

Library grouping: if both `<stem>.evav` and `<stem>.mp3` exist, show one **Video + Synced Audio** row. `Play Synced` starts the Screen file; combined AV firmware then locks video frames to the I2S sample clock.

**Upload order for multi-file sends:** Speaker file first, Screen file last. Current firmware auto-plays `.evav` / `.jpg` after rename; sending the visual last leaves the TFT on the intended Screen Slot.

---

## 6. Transport & Device API Mapping

### 6.1 Discovery & connect (Page 1)

| UI action | Wi-Fi | BLE |
| --- | --- | --- |
| Open companion on LAN | `http://evapulse.local` or STA IP, port 80 | — |
| SoftAP fallback | SSID `EvaPulse-Sync`, password `evapulse123`, `http://192.168.4.1` | — |
| Scan / pair | — | Name `EvaPulse-Sync` **and** service `e7a00001-5055-4c53-4500-000000000001` |
| Load dashboard | `GET /api/info` | Write `INFO` → `INFO:<fs_free>:<fs_total>:<ip_or_mode>` |
| Load library | `GET /api/files` (`?hash=1` optional) | Write `LIST` → `LIST:<name>=<size>,...` |

`GET /api/info` fields used by the UI: `device`, `board`, `chip`, `mode`, `screen_w`, `screen_h`, `playing`, `fs_total`, `fs_used`, `fs_free`, `ip`, `sta_connected`, `free_heap`.

BLE `INFO` does **not** return screen size. On a BLE-only session the companion uses the last known `screen_w`/`screen_h` (default `128×128`) until a Wi-Fi `GET /api/info` refresh.

Current `playing` reports the Screen Slot filename (`.evav` / `.jpg`). Speaker Slot state is inferred from the pairing convention plus the last Speaker action until firmware reports audio separately.

### 6.2 Single-radio mode UX

ESP32 DevKit V1 cannot keep Wi-Fi + BLE + JPEG decode healthy at once. The companion therefore:

1. Shows the active radio only (`Wi-Fi Connected` **or** `BLE Ready`)
2. Treats a mode switch as a reboot (~4 s) and a reconnect, not a live toggle
3. Explains the heap reason in Settings: *Single-radio mode keeps ~130 KB free heap on DevKit V1*
4. Hardware shortcut: hold `BOOT` ≥ 1.5 s to flip BLE ↔ Wi-Fi (NVS)

| UI action | Wi-Fi | BLE |
| --- | --- | --- |
| Switch to BLE | `POST /api/mode?m=ble` then reboot | already in BLE |
| Switch to Wi-Fi | already in Wi-Fi | `MODE:WIFI` → `MODE_OK:WIFI` then reboot |
| Save 2.4 GHz home Wi-Fi | `POST /api/wifi?ssid=<ssid>&pass=<pass>` then reboot into STA | `WIFI:<ssid>\t<pass>` → `WIFI_SAVED:REBOOTING` |

5 GHz SSIDs are rejected in the form with: *EvaPulse joins 2.4 GHz Wi-Fi only.*

### 6.3 BLE → Wi-Fi handoff for large files

When the user is on BLE and the compressed payload is large (tip threshold **> 300 KB**, always offered for synced video + audio):

1. If credentials are already on the device: send `MODE:WIFI`
2. If not: collect 2.4 GHz SSID/password, send `WIFI:<ssid>\t<pass>`
3. Wait for reboot, then poll `http://evapulse.local` / STA IP (`GET /api/info`)
4. Continue the same send job over `POST /api/upload`
5. If STA join fails, device falls back to SoftAP `EvaPulse-Sync` @ `192.168.4.1`; UI offers *Join EvaPulse-Sync hotspot* without forcing the phone off its internet network unless the user chooses SoftAP

The user may still send the large file over BLE; the handoff is recommended, not forced.

### 6.4 Transfer (Page 5)

Wi-Fi upload, one file at a time:

```text
POST /api/upload?name=<filename>
Content-Type: multipart/form-data   field name: file
```

Device writes `/media/<name>.tmp`, checks capacity, SHA-256, atomically renames, then auto-plays `.evav` / `.jpg`. Success JSON includes `ok`, `name`, `size`, `ms`, `kbps`, `sha256`, `playing`, `fs_free`.

Optional integrity readback: `GET /api/download?name=<filename>`.

BLE upload:

```text
START:<name>:<size>     → READY:<window_bytes>:<avail_bytes>
DATA chunks ≤ 240 B     → ACK:<bytes_written> every window
END                     → DONE:<size>:<sha256>:<ms>
ABORT                   → ABORTED
```

Characteristics:

- Control (`Write`, `WriteNR`, `Notify`): `e7a00002-5055-4c53-4500-000000000001`
- Data (`Write`, `WriteNR`): `e7a00003-5055-4c53-4500-000000000001`

UI mapping:

| Pipeline stage | Wi-Fi | BLE |
| --- | --- | --- |
| Space check | compare payload to `fs_free - 16384` from `/api/info` | compare to `INFO` free bytes minus 16 KB; honor `READY` `avail_bytes` |
| Send | XHR/fetch progress on `/api/upload` | windowed `DATA` + `ACK` |
| Verify | response `sha256` (+ optional `/api/download`) | `DONE` sha256 |
| Cancel | abort the HTTP request | `ABORT` |
| Auto-play | firmware after rename | firmware after `END` |

Playback pauses for the whole transfer. The progress card must say so.

### 6.5 Playback, library, delete (Pages 1 & 6)

| UI action | Wi-Fi | BLE | Notes |
| --- | --- | --- | --- |
| Play on Screen / Play Synced / Video Only | `POST /api/play?name=<file.evav\|file.jpg>` | `PLAY:<name>` → `PLAY_OK` / `ERR:PLAY_FAILED` | Current firmware `PLAY` starts Screen Slot media only |
| Play on Speaker | upload already stored the `.mp3`; Screen `PLAY` of the paired `.evav` is the synced path | same | Dedicated speaker-only start is a firmware follow-on; UI still labels the Speaker Slot and must not claim the TFT changed |
| Refresh now playing | `GET /api/info` → `playing` | `LIST` + last `PLAY_OK` | |
| Download / inspect | `GET /api/download?name=` | re-`LIST` sizes; no BLE download stream | |
| Delete one | `DELETE /api/files?name=` | `DEL:<name>` → `DEL_OK` / `ERR:NOT_FOUND` | If the active Screen file is deleted, firmware starts any remaining playable visual |
| Clear all | `DELETE /api/files?all=1` | `CLEAR` → `CLEARED:<fs_free>` | Confirm dialog |
| Pause / volume / mute | shown in the mixer | shown in the mixer | No REST/GATT command in the current protocol. On-device `BOOT` short-press raises volume +5% from 15%; UI volume is a planned control and must not invent endpoints |

Zero-install fallback: `GET /` still serves the small PROGMEM page in `WirelessSync/web_ui.h`. The six-page companion is the designed experience; it speaks the same APIs.

### 6.6 Error copy (plain language)

| Condition | UI message |
| --- | --- |
| Payload > usable LittleFS | `This send needs N KB. Only M KB is free after the 16 KB safety margin. Trim, lower quality, or delete files.` |
| Wi-Fi unreachable | `Can't reach EvaPulse. Check 2.4 GHz Wi-Fi, or switch the device to BLE.` |
| BLE not found | `No EvaPulse-Sync nearby. Hold BOOT 1.5 s if the device is in Wi-Fi mode.` |
| SHA-256 mismatch | `Transfer finished but the file check failed. Nothing was played. Try again.` |
| Mode switch | `EvaPulse is rebooting into Wi-Fi / BLE. Reconnecting…` |
| `.mp3` PLAY on current WirelessSync | `Saved to the speaker library. Screen playback is unchanged.` |

---

## 7. Layout, Copy, and Accessibility

- Dark companion theme matching the boards: card `#161a23`, primary `#4c8bf5`, success `#22c55e`, warning `#f59e0b`
- Design width **728 px**, fluid down to **360 px**
- Destination tags always include both an icon and words (`GOES TO SCREEN`, `GOES TO SPEAKER`)
- Do not rely on color alone for Synced vs Independent
- Confirm destructive actions (`Clear All Storage`, delete of an `ON SCREEN` / `ON SPEAKER` file)
- Keep technical terms in secondary text (`LittleFS`, `.evav`, SHA-256); primary copy stays task language (`Fits on your ESP32`, `Play Synced`)

---

## 8. Out of Scope for This Spec

- Firmware changes, pin maps, and partition tables
- Native mobile apps (same journey and APIs later)
- Serving the six-page UI from ESP32 `PROGMEM` (the current `GET /` page stays the tiny fallback)
- Inventing HTTP or GATT commands that `WirelessSync` does not already expose
