# EvaPulse Companion

PC/phone web app that converts media on the sender, then uploads ESP32-safe `.jpg`, `.evav`, and `.mp3` files over Wi-Fi HTTP or Bluetooth LE.

## Setup

From the repository root:

```powershell
python -m pip install -r CompanionApp/backend/requirements.txt
```

Python 3.10+ is required. `ffmpeg` is used when available; otherwise the bundled `imageio-ffmpeg` binary is used.

## One-command run

```powershell
python CompanionApp/run.py
```

Optional bind flags:

```powershell
python CompanionApp/run.py --host 0.0.0.0 --port 8000
```

The launcher prints local and LAN URLs so you can open the app from this PC or a phone on the same network.

If `CompanionApp/frontend/dist/` exists, FastAPI serves the built React UI at `/`. During frontend development, run the API and Vite separately.

## Dev mode

Terminal 1 — API:

```powershell
python CompanionApp/run.py --host 127.0.0.1 --port 8000
```

Terminal 2 — Vite UI (proxies `/api` to port 8000):

```powershell
cd CompanionApp/frontend
npm install
npm run dev
```

Open `http://localhost:5173`.

## Production build

```powershell
cd CompanionApp/frontend
npm install
npm run build
python ../run.py
```

Then open `http://127.0.0.1:8000`.

## Device connection

- Wi-Fi: default host `evapulse.local` (or the ESP32 STA IP / SoftAP `192.168.4.1`)
- BLE: device name `EvaPulse-Sync` and service `e7a00001-5055-4c53-4500-000000000001`
- The ESP32 uses one radio at a time. Switch modes from the Library page.

Staging files and transfer logs live under `CompanionApp/data/` and are gitignored.
