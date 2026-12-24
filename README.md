# EvaPulse

A tiny companion for your desk with a little more going on inside than meets the eye.

## Branch Structure

Each subsystem is developed on its own branch before merging into `main`:

| Branch | Focus |
| --- | --- |
| `main` | Stable project baseline, documentation, and merged milestones |
| `docs/design-plan` | Product roadmap, feature specs, UI/UX concepts, and system design docs |
| `feat/video-display` | 1.44" `128×128` SPI TFT (`ST7735S`) video player, MJPEG converter, and display diagnostics |
| `feat/audio-playback` | `MAX98357A` I2S audio amplifier and MP3 playback |
| `feat/av-integration` | *(Planned)* Combined audio + video firmware with modular board config |
| `feat/controls-input` | *(Planned)* Physical buttons and small touchpad gestures |
| `feat/buddy-ui` | *(Planned)* Interactive buddy faces, moods, visualizer, clock, and focus modes |
| `feat/power-management` | *(Planned)* LiPo + 24/7 USB-C load sharing, battery sensing, brightness dimming |
| `feat/wireless-sync` | *(Planned)* On-demand Wi-Fi/BLE media upload and control protocol |
| `feat/companion-app` | React + TypeScript + FastAPI web companion (`CompanionApp/`) for media framing, auto-compression, Wi-Fi/BLE transfer, playback control, and transfer logs |
| `feat/mobile-app` | Native Rust + Slint Android mobile companion (`MobileApp/`) matching the companion UI, tuned for Samsung Galaxy A21s (`arm64-v8a`, hardware video decoding, BLE GATT, Wi-Fi HTTP, and 360×800 desktop preview) |
| `hardware/wiring-case` | *(Planned)* Pinout schematics, load-sharing circuit, and 3D enclosure files |

## Note on Media Assets

Large raw videos, MP3s, and generated headers (`*.mp4`, `*.mjpeg`, `music.h`, `video_blob.S`) are excluded via `.gitignore`. See each branch's README for quick-start instructions on generating local media assets.
