//! Pure-Rust core engine for the EvaPulse Android & Desktop mobile companion app.
//!
//! Modules:
//! - [`evav`]: Byte-for-byte compatible `EVAV` v1 MJPEG container packer, inspector, validator, and extractor.
//! - [`audio`]: Pure-Rust MP3 frame parser/trimmer and ID3v2/Xing stripper for ESP32 audio playback.
//! - [`media`]: Image framing (`Fill Screen` crop + pan, `Fit Whole Picture` letterbox), baseline 4:2:0 JPEG encoder,
//!   size-budget EVAV optimizer, and pluggable [`media::VideoDecoder`] trait (Android hardware MediaCodec or desktop FFmpeg).
//! - [`logs`]: Persistent JSON transfer history store with per-radio average throughput and speed-bar percentages.
//! - [`esp32`]: Dedicated Wi-Fi HTTP client for ESP32 `WirelessSync` firmware with SHA-256 verification and progress callbacks.
//! - [`ble`]: ESP32 Bluetooth LE GATT transfer state machine (`EvaPulse-Sync`, 240 B chunks, 8 KB ACK window, fallback, SHA-256 verify)
//!   over a platform-agnostic [`ble::BleTransport`] trait.
//! - [`state`]: App state models, library file pairing (`.evav` + `.mp3` -> `Video + Sound`), playback state, and device status.
//! - [`controller`]: High-level staging, preparation, and transfer orchestration shared by Android and Desktop UIs.

pub mod audio;
pub mod ble;
pub mod controller;
pub mod esp32;
pub mod evav;
pub mod logs;
pub mod media;
pub mod state;
