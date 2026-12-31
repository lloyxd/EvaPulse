# EvaPulse

A tiny companion for your desk with a little more going on inside than meets the eye.

## Branch Structure

Each subsystem is developed on its own branch before merging into `main`:

| Branch | Focus |
| --- | --- |
| `main` | Stable project baseline, documentation, and merged milestones |
| `docs/design-plan` | Product roadmap, feature specs, UI/UX concepts, and system design docs |
| `feat/video-display` | 1.44" `128×128` SPI TFT (`ST7735S`) video player, MJPEG converter, and display diagnostics |
| `feat/display-st7789-2inch` | 2.0" `240×320` SPI TFT (`ST7789V`) TotoroBuddy trio with `MPU-6050` motion and `MAX98357A` synth audio |
| `feat/robo-eyes-motion` | FluxGarage RoboEyes-inspired animated robot eyes (`RoboEyesBuddy`) reacting live to `MPU-6050` pickup/shake/tilt + `MAX98357A` robot voice |
| `feat/audio-playback` | `MAX98357A` I2S audio amplifier and MP3 playback |
| `feat/av-integration` | *(Planned)* Combined audio + video firmware with modular board config |
| `feat/controls-input` | *(Planned)* Physical buttons and small touchpad gestures |
| `feat/buddy-ui` | *(Planned)* Interactive buddy faces, moods, visualizer, clock, and focus modes |
| `feat/power-management` | *(Planned)* LiPo + 24/7 USB-C load sharing, battery sensing, brightness dimming |
| `feat/wireless-sync` | *(Planned)* On-demand Wi-Fi/BLE media upload and control protocol |
| `feat/companion-app` | *(Planned)* Companion app for wireless media uploads and live control |
| `hardware/wiring-case` | *(Planned)* Pinout schematics, load-sharing circuit, and 3D enclosure files |

## Note on Media Assets

Large raw videos, MP3s, and generated headers (`*.mp4`, `*.mjpeg`, `music.h`, `video_blob.S`) are excluded via `.gitignore`. See each branch's README for quick-start instructions on generating local media assets.
