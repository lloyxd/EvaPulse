# EvaPulse Mobile

Native Rust + Slint companion for EvaPulse. The same UI runs on a Samsung Galaxy A21s and in a 360×800 desktop preview. Media is converted on the sender, then uploaded as ESP32-safe `.jpg`, `.evav`, and `.mp3` files over Wi-Fi HTTP or Bluetooth LE.

## Architecture

| Crate / folder | Role |
| --- | --- |
| `crates/evapulse-core` | Pure-Rust engine: EVAV packer, MP3 trimmer, Fill Screen / Fit Whole Picture framing, JPEG encoder, Wi-Fi client, BLE state machine, transfer logs, and `AppController`. |
| `crates/evapulse-ui` | Charcoal + mint Slint UI with four tabs: Home, 3-step Send wizard, Library, and Logs. Designed at 360×800 dp. |
| `crates/evapulse-android` | Android `cdylib` entry (`android_main`) plus JNI bridges for SAF picking, hardware `MediaMetadataRetriever` / MediaCodec frames, BLE GATT, and mDNS. |
| `crates/evapulse-desktop` | Windows/desktop preview runner. Opens `MainWindow` at 360×800 logical px, wires Slint to `AppController` on a background worker, and uses `rfd` + FFmpeg. |
| `android/` | Gradle project, Kotlin `NativeActivity` host, permissions, cleartext config, and `build_apk.ps1`. |

The UI thread never waits on HTTP, FFmpeg, or ESP32 I/O. Callbacks post `UiCommand` messages over `std::sync::mpsc`. The worker pushes status, library rows, logs, transfer progress, and `slint::Image` previews back with `slint::invoke_from_event_loop`.

Desktop staging files and transfer logs live in `evapulse-mobile-data` under the user data directory (`%LOCALAPPDATA%` on Windows), falling back to the temp directory.

## Why it runs smoothly on Samsung Galaxy A21s

The A21s is an Exynos 850 phone: eight Cortex-A55 cores, `arm64-v8a`, Mali-G52 MP1, and typically 3–4 GB RAM. The app is built for that budget:

- **No WebView / JS heap.** Slint draws native widgets. There is no Chromium process and no React runtime.
- **OpenGL ES `femtovg` + reactive dirty-region rendering.** Only changed regions are redrawn, which keeps the Mali-G52 MP1 within a 60 fps budget on a 720×1600 panel.
- **Hardware frame decoding.** Android uses `MediaMetadataRetriever` / MediaCodec instead of software FFmpeg on the phone.
- **16 KB LittleFS safety margin.** Transfers refuse to fill the ESP32 filesystem completely (`16384` bytes reserved).
- **Release profile tuned for A55.** `opt-level = "z"`, thin LTO, one codegen unit, abort-on-panic, and stripped symbols keep the `.so` small and cache-friendly.

The desktop runner uses the same 360×800 logical viewport as the A21s (720×1600 at 2.0× density) so layout can be checked on Windows before installing the APK.

## Desktop preview (Windows)

From `MobileApp/`:

```powershell
cargo run -p evapulse-desktop
```

The window opens at 360×800. Put `ffmpeg` on `PATH` if you want to stage videos. Wi-Fi talks to `evapulse.local` or `192.168.4.1`. Bluetooth LE is Android-only; the desktop runner uses `NullBleTransport` and reports that BLE is unavailable. On Windows with the `x86_64-pc-windows-gnu` toolchain, ensure `llvm-mingw` (or MSYS2 MinGW `bin/` containing `dlltool.exe` + `as.exe`) is on `PATH`, or use `x86_64-pc-windows-msvc`.

## Unit tests

```powershell
cargo test -p evapulse-core
```

## Build and install the Android APK

Prerequisites: Rust, `cargo-ndk`, Android SDK + NDK, JDK 17, and Gradle (or the project wrapper). USB debugging must be enabled on the Galaxy A21s.

From `MobileApp/android/`:

```powershell
.\build_apk.ps1
.\build_apk.ps1 -Install
adb install -r .\app\build\outputs\apk\release\app-release.apk
```

`-Install` builds and runs `adb install -r` in one step. The release APK is written to `MobileApp/android/app/build/outputs/apk/release/app-release.apk`.

You can also download the `evapulse-android-a21s-apk` artifact from GitHub Actions workflow `.github/workflows/android-apk.yml`.

The A21s uses the `arm64-v8a` native library. The build also produces `armeabi-v7a` for older 32-bit devices.

## Permissions on Galaxy A21s

Grant these when the app asks:

| Android version | Bluetooth LE scan | Why |
| --- | --- | --- |
| Android 10–11 | Location (`ACCESS_FINE_LOCATION` / `ACCESS_COARSE_LOCATION`) plus legacy Bluetooth permissions | BLE scans are treated as location-capable on these releases. |
| Android 12+ | Nearby Devices (`BLUETOOTH_SCAN`, `BLUETOOTH_CONNECT`) | Scan no longer requires Location when `neverForLocation` is set. |

Wi-Fi uses local cleartext HTTP. `network_security_config.xml` allows `evapulse.local`, `192.168.4.1`, and `.local` hosts so the phone can reach EvaPulse on the LAN or SoftAP. The phone and EvaPulse must share the same 2.4 GHz network, or the phone must join the EvaPulse SoftAP.

## Device connection

- Wi-Fi: default host `evapulse.local` (or the ESP32 STA IP / SoftAP `192.168.4.1`)
- BLE: device name `EvaPulse-Sync` and service `e7a00001-5055-4c53-4500-000000000001`
- EvaPulse uses one radio at a time. Switch Wi-Fi / Bluetooth from the Library tab.
