"""
EvaPulse — Wi-Fi & BLE Transfer Testbench Client

Tests file transfers to WirelessSync.ino over Wi-Fi (HTTP) and Bluetooth LE (GATT),
verifying exact byte count and SHA-256 integrity on the ESP32 LittleFS filesystem.

Examples:
  # Test Wi-Fi upload (connected to EvaPulse-Sync AP or home Wi-Fi)
  python WirelessSync/test_transfer.py --wifi --host 192.168.4.1 --size-kb 256

  # Test BLE upload (Windows/macOS/Linux Bluetooth; requires: pip install bleak)
  python WirelessSync/test_transfer.py --ble --size-kb 64

  # Provision ESP32 onto your home Wi-Fi over BLE (returns its LAN IP!)
  python WirelessSync/test_transfer.py --provision-wifi "MyWiFi" "MyPassword"

  # Test a real media file over both Wi-Fi and BLE
  python WirelessSync/test_transfer.py --both --host evapulse.local --file sample.jpg
"""

import argparse
import asyncio
import hashlib
import io
import os
import shutil
import struct
import subprocess
import sys
import time

BLE_DEVICE_NAME = "EvaPulse-Sync"
BLE_SERVICE_UUID = "e7a00001-5055-4c53-4500-000000000001"
BLE_CTRL_UUID = "e7a00002-5055-4c53-4500-000000000001"
BLE_DATA_UUID = "e7a00003-5055-4c53-4500-000000000001"


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_test_payload(size_kb: int) -> tuple[str, bytes]:
    size_bytes = max(1, size_kb) * 1024
    # Deterministic pseudo-random pattern (non-compressible, catches corruption)
    chunks = []
    seed = b"EVAPULSE-TEST-BLOCK"
    produced = 0
    idx = 0
    while produced < size_bytes:
        block = hashlib.sha256(seed + idx.to_bytes(4, "little")).digest()
        chunks.append(block)
        produced += len(block)
        idx += 1
    data = b"".join(chunks)[:size_bytes]
    return f"test_{size_kb}kb.bin", data


def load_payload(file_path: str | None, size_kb: int) -> tuple[str, bytes]:
    if file_path:
        if not os.path.isfile(file_path):
            raise SystemExit(f"File not found: {file_path}")
        with open(file_path, "rb") as f:
            data = f.read()
        return os.path.basename(file_path), data
    return make_test_payload(size_kb)


def find_ffmpeg() -> str:
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg

        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError as exc:
        raise SystemExit(
            "ffmpeg not found and imageio-ffmpeg is not installed (pip install imageio-ffmpeg)"
        ) from exc


def convert_media_for_esp32(
    file_path: str,
    size: int = 128,
    fps: int = 12,
    max_kb: int = 550,
    duration_sec: float | None = None,
) -> tuple[str, bytes]:
    """Convert an image to baseline WxH .jpg or a video to self-contained .evav."""
    from PIL import Image, ImageOps

    ext = os.path.splitext(file_path)[1].lower()
    stem = os.path.splitext(os.path.basename(file_path))[0]
    short_stem = "".join(c if c.isalnum() or c in "_-" else "_" for c in stem).strip("_")[:36] or "media"

    if ext in {".jpg", ".jpeg", ".png", ".webp", ".bmp"}:
        img = ImageOps.fit(Image.open(file_path).convert("RGB"), (size, size), Image.Resampling.LANCZOS)
        buf = io.BytesIO()
        img.save(buf, format="JPEG", quality=80, subsampling="4:2:0", progressive=False, optimize=False)
        data = buf.getvalue()
        print(f"[CONV] Image -> {short_stem}.jpg ({size}x{size}, {len(data) / 1024:.1f} KB)")
        return f"{short_stem}.jpg", data

    if ext in {".evav"}:
        with open(file_path, "rb") as f:
            return os.path.basename(file_path), f.read()

    # Video -> .evav (16-byte header + (N+1) uint32 offsets + concatenated baseline JPEGs)
    ffmpeg_exe = find_ffmpeg()
    vf = f"fps={fps},scale={size}:{size}:force_original_aspect_ratio=increase,crop={size}:{size}"
    cmd = [ffmpeg_exe, "-hide_banner", "-loglevel", "error", "-i", file_path]
    if duration_sec is not None and duration_sec > 0:
        cmd += ["-t", f"{duration_sec:g}"]
    cmd += ["-an", "-vf", vf, "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"]

    res = subprocess.run(cmd, capture_output=True)
    if res.returncode != 0:
        raise RuntimeError(f"ffmpeg decode failed: {res.stderr.decode('utf-8', errors='replace')}")

    frame_bytes = size * size * 3
    raw = res.stdout
    nframes = len(raw) // frame_bytes
    if nframes == 0:
        raise RuntimeError("No video frames decoded")

    pil_frames = [
        Image.frombytes("RGB", (size, size), raw[i * frame_bytes : (i + 1) * frame_bytes])
        for i in range(nframes)
    ]

    chosen_jpegs = None
    chosen_q = 70
    max_bytes = max_kb * 1024
    for q in (75, 65, 55, 45, 35, 25, 18):
        jpegs = []
        for im in pil_frames:
            buf = io.BytesIO()
            im.save(buf, format="JPEG", quality=q, subsampling="4:2:0", progressive=False, optimize=False)
            jpegs.append(buf.getvalue())
        total = 16 + (len(jpegs) + 1) * 4 + sum(len(j) for j in jpegs)
        chosen_jpegs = jpegs
        chosen_q = q
        if total <= max_bytes:
            break

    # If still over budget (very long video), trim frame count cleanly to fit
    header_overhead = 16 + 4
    while len(chosen_jpegs) > 1:
        total = header_overhead + len(chosen_jpegs) * 4 + sum(len(j) for j in chosen_jpegs)
        if total <= max_bytes:
            break
        chosen_jpegs.pop()

    count = len(chosen_jpegs)
    data_start = 16 + (count + 1) * 4
    offsets = []
    cur = data_start
    for j in chosen_jpegs:
        offsets.append(cur)
        cur += len(j)
    offsets.append(cur)

    header = struct.pack("<4sHHHHI", b"EVAV", 1, size, size, fps, count)
    table = struct.pack(f"<{len(offsets)}I", *offsets)
    evav_bytes = header + table + b"".join(chosen_jpegs)

    out_name = f"{short_stem}.evav"
    print(
        f"[CONV] Video -> {out_name} ({size}x{size} @ {fps} fps, {count} frames, Q={chosen_q}, "
        f"{len(evav_bytes) / 1024:.1f} KB)"
    )
    return out_name, evav_bytes


def test_wifi_transfer(host: str, name: str, data: bytes, clear_first: bool, verify_download: bool) -> dict:
    try:
        import requests
    except ImportError as exc:
        raise SystemExit("requests is required for Wi-Fi tests: pip install requests") from exc

    base = host if host.startswith("http://") or host.startswith("https://") else f"http://{host}"
    base = base.rstrip("/")

    print(f"\n[WIFI] Connecting to {base} ...")
    info = requests.get(f"{base}/api/info", timeout=8).json()
    print(
        f"[WIFI] Device: {info.get('chip')} | IP: {info.get('ip')} | "
        f"Free LittleFS: {info.get('fs_free', 0) / 1024:.1f} / {info.get('fs_total', 0) / 1024:.1f} KB"
    )

    if clear_first:
        requests.delete(f"{base}/api/files", params={"all": "1"}, timeout=8).raise_for_status()
        print("[WIFI] Cleared /media")

    local_sha = sha256_hex(data)
    print(f"[WIFI] Uploading {name} ({len(data):,} B, sha256={local_sha[:16]}...) ...")

    t0 = time.perf_counter()
    resp = requests.post(
        f"{base}/api/upload",
        params={"name": name},
        files={"file": (name, data, "application/octet-stream")},
        timeout=60,
    )
    dt = time.perf_counter() - t0
    if resp.status_code != 200:
        raise RuntimeError(f"HTTP {resp.status_code}: {resp.text}")

    res = resp.json()
    if not res.get("ok"):
        raise RuntimeError(f"Upload rejected: {res}")

    remote_sha = res.get("sha256", "")
    remote_size = int(res.get("size", -1))
    kbps = (len(data) / 1024.0) / max(dt, 0.001)
    sha_ok = (remote_sha == local_sha) and (remote_size == len(data))

    print(
        f"[WIFI] Upload DONE: {remote_size:,} B in {dt:.2f}s ({kbps:.1f} KB/s, "
        f"ESP32 measured {res.get('kbps')} KB/s)"
    )
    print(f"[WIFI] SHA-256 upload check:   {'PASS' if sha_ok else 'FAIL'} ({remote_sha[:16]}...)")

    dl_ok = True
    if verify_download:
        dl = requests.get(f"{base}/api/download", params={"name": res["name"]}, timeout=60)
        dl.raise_for_status()
        dl_sha = sha256_hex(dl.content)
        dl_ok = (dl_sha == local_sha) and (len(dl.content) == len(data))
        print(f"[WIFI] SHA-256 readback check: {'PASS' if dl_ok else 'FAIL'} ({dl_sha[:16]}...)")

    passed = sha_ok and dl_ok
    return {
        "transport": "Wi-Fi HTTP",
        "name": res["name"],
        "bytes": len(data),
        "seconds": dt,
        "kbps": kbps,
        "passed": passed,
    }


async def find_ble_device(device_name: str, timeout: float = 10.0):
    try:
        from bleak import BleakScanner
    except ImportError as exc:
        raise SystemExit("bleak is required for BLE tests: pip install bleak") from exc

    print(f"\n[BLE] Scanning for \"{device_name}\" ({timeout:.0f}s)...")
    dev = await BleakScanner.find_device_by_filter(
        lambda d, adv: (d.name == device_name)
        or (BLE_SERVICE_UUID.lower() in [u.lower() for u in (adv.service_uuids or [])]),
        timeout=timeout,
    )
    if not dev:
        raise RuntimeError(
            f"BLE device \"{device_name}\" not found. Make sure ESP32 is powered and Bluetooth is enabled."
        )
    print(f"[BLE] Found: {dev.name} ({dev.address})")
    return dev


async def ble_provision_wifi(device_name: str, ssid: str, password: str) -> str:
    from bleak import BleakClient

    dev = await find_ble_device(device_name)
    reply_q: asyncio.Queue[str] = asyncio.Queue()

    def on_notify(_sender, payload: bytearray):
        msg = payload.decode("utf-8", errors="replace")
        reply_q.put_nowait(msg)

    async with BleakClient(dev) as client:
        await client.start_notify(BLE_CTRL_UUID, on_notify)
        cmd = f"WIFI:{ssid}\t{password}".encode("utf-8")
        print(f"[BLE] Sending Wi-Fi credentials for SSID \"{ssid}\"...")
        await client.write_gatt_char(BLE_CTRL_UUID, cmd, response=True)
        resp = await asyncio.wait_for(reply_q.get(), timeout=15.0)
        await client.stop_notify(BLE_CTRL_UUID)
        print(f"[BLE] Provisioning reply: {resp}")
        if not resp.startswith("WIFI_OK:"):
            raise RuntimeError(f"Wi-Fi provisioning failed: {resp}")
        return resp.split(":", 1)[1]


async def test_ble_transfer(
    device_name: str,
    name: str,
    data: bytes,
    chunk_limit: int = 240,
    delay_ms: float = 10.0,
    fast_wnr: bool = False,
) -> dict:
    from bleak import BleakClient

    dev = await find_ble_device(device_name)
    reply_q: asyncio.Queue[str] = asyncio.Queue()

    def on_notify(_sender, payload: bytearray):
        msg = payload.decode("utf-8", errors="replace")
        reply_q.put_nowait(msg)

    local_sha = sha256_hex(data)

    async with BleakClient(dev) as client:
        mtu = getattr(client, "mtu_size", 23) or 23
        data_char = client.services.get_characteristic(BLE_DATA_UUID)
        max_payload = getattr(data_char, "max_write_without_response_size", mtu - 3) or (mtu - 3)
        chunk_size = min(max(max_payload, 20), max(20, chunk_limit))
        mode_str = "write-no-resp" if fast_wnr else "write-with-resp"
        print(f"[BLE] Connected (MTU={mtu}, chunk={chunk_size} B, mode={mode_str}, pace={delay_ms:g} ms)")

        await client.start_notify(BLE_CTRL_UUID, on_notify)

        # Query info first
        await client.write_gatt_char(BLE_CTRL_UUID, b"INFO", response=True)
        info_msg = await asyncio.wait_for(reply_q.get(), timeout=5.0)
        print(f"[BLE] Device info: {info_msg}")

        # Start transfer
        start_cmd = f"START:{name}:{len(data)}".encode("utf-8")
        await client.write_gatt_char(BLE_CTRL_UUID, start_cmd, response=True)
        ready_msg = await asyncio.wait_for(reply_q.get(), timeout=5.0)
        if not ready_msg.startswith("READY:"):
            raise RuntimeError(f"ESP32 rejected BLE transfer: {ready_msg}")

        parts = ready_msg.split(":")
        window_bytes = int(parts[1]) if len(parts) > 1 else 8192
        print(
            f"[BLE] Uploading {name} ({len(data):,} B, window={window_bytes} B, "
            f"sha256={local_sha[:16]}...) ..."
        )

        t0 = time.perf_counter()
        sent = 0
        acked = 0
        last_print = t0
        delay_s = max(0.0, delay_ms / 1000.0)

        while sent < len(data):
            # Drain any pending ACKs/errors without blocking in reliable mode
            while not reply_q.empty():
                msg = reply_q.get_nowait()
                if msg.startswith("ACK:"):
                    acked = int(msg.split(":", 1)[1])
                elif msg.startswith("ERR:"):
                    raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")

            # Honor windowed flow control in unacknowledged (write-without-response) mode
            if fast_wnr and (sent - acked) >= window_bytes:
                while acked < sent:
                    msg = await asyncio.wait_for(reply_q.get(), timeout=15.0)
                    if msg.startswith("ACK:"):
                        acked = int(msg.split(":", 1)[1])
                        if (sent - acked) < window_bytes:
                            break
                    elif msg.startswith("ERR:"):
                        raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")

            end_idx = min(sent + chunk_size, len(data))
            chunk = data[sent:end_idx]
            await client.write_gatt_char(BLE_DATA_UUID, chunk, response=not fast_wnr)
            sent = end_idx
            if delay_s > 0:
                await asyncio.sleep(delay_s)

            now = time.perf_counter()
            if (now - last_print) >= 1.5 or sent == len(data):
                pct = (sent * 100.0) / max(len(data), 1)
                rate = (sent / 1024.0) / max(now - t0, 0.001)
                print(f"  [BLE] {sent:,}/{len(data):,} B ({pct:5.1f}%) @ {rate:.1f} KB/s")
                last_print = now

        # Signal end and wait for final DONE:<size>:<sha256>:<ms>
        await client.write_gatt_char(BLE_CTRL_UUID, b"END", response=True)
        done_msg = ""
        while True:
            msg = await asyncio.wait_for(reply_q.get(), timeout=15.0)
            if msg.startswith("ACK:"):
                continue
            if msg.startswith("DONE:"):
                done_msg = msg
                break
            if msg.startswith("ERR:"):
                raise RuntimeError(f"ESP32 BLE error on finish: {msg}")

        dt = time.perf_counter() - t0
        await client.stop_notify(BLE_CTRL_UUID)

    _, remote_size_s, remote_sha, esp_ms_s = done_msg.split(":")
    remote_size = int(remote_size_s)
    esp_ms = int(esp_ms_s)
    kbps = (len(data) / 1024.0) / max(dt, 0.001)
    passed = (remote_size == len(data)) and (remote_sha == local_sha)

    print(f"[BLE] Upload DONE: {remote_size:,} B in {dt:.2f}s ({kbps:.1f} KB/s, ESP32 {esp_ms} ms)")
    print(f"[BLE] SHA-256 check: {'PASS' if passed else 'FAIL'} ({remote_sha[:16]}...)")

    return {
        "transport": "Bluetooth LE",
        "name": name,
        "bytes": len(data),
        "seconds": dt,
        "kbps": kbps,
        "passed": passed,
    }


def main():
    ap = argparse.ArgumentParser(description="Test Wi-Fi and BLE file transfers to EvaPulse ESP32")
    ap.add_argument("--wifi", action="store_true", help="Run Wi-Fi HTTP transfer test")
    ap.add_argument("--ble", action="store_true", help="Run Bluetooth LE GATT transfer test")
    ap.add_argument("--both", action="store_true", help="Run both Wi-Fi and BLE transfer tests")
    ap.add_argument("--host", default="192.168.4.1",
                    help="ESP32 IP or mDNS host for Wi-Fi test (default: 192.168.4.1)")
    ap.add_argument("--ble-name", default=BLE_DEVICE_NAME,
                    help=f"BLE advertised device name (default: {BLE_DEVICE_NAME})")
    ap.add_argument("--ble-chunk", type=int, default=240,
                    help="Max BLE chunk size in bytes (default: 240)")
    ap.add_argument("--ble-delay-ms", type=float, default=10.0,
                    help="Inter-chunk pacing delay in ms for BLE/Wi-Fi coexistence (default: 10)")
    ap.add_argument("--ble-fast", action="store_true",
                    help="Use unacknowledged Write-Without-Response for BLE (faster, less tolerant of Wi-Fi coexistence)")
    ap.add_argument("--file", default=None,
                    help="Real file (image/video/mp3) to upload instead of synthetic test data")
    ap.add_argument("--convert", action="store_true",
                    help="Auto-convert input image/video into ESP32-playable 128x128 .jpg / .evav before upload")
    ap.add_argument("--size", type=int, default=128, help="Converted display size in px (default: 128)")
    ap.add_argument("--fps", type=int, default=12, help="Converted video FPS (default: 12)")
    ap.add_argument("--max-kb", type=int, default=550, help="Max converted .evav size in KB (default: 550)")
    ap.add_argument("--duration", type=float, default=None, help="Optional video clip duration in seconds")
    ap.add_argument("--size-kb", type=int, default=64,
                    help="Synthetic test payload size in KB when --file is omitted (default: 64)")
    ap.add_argument("--clear", action="store_true",
                    help="Clear /media on ESP32 before Wi-Fi upload")
    ap.add_argument("--no-readback", action="store_true",
                    help="Skip HTTP download readback verification")
    ap.add_argument("--provision-wifi", nargs=2, metavar=("SSID", "PASSWORD"),
                    help="Send home Wi-Fi credentials to ESP32 over BLE")
    args = ap.parse_args()

    if args.provision_wifi:
        ssid, pwd = args.provision_wifi
        ip = asyncio.run(ble_provision_wifi(args.ble_name, ssid, pwd))
        print(f"\nESP32 joined \"{ssid}\" at http://{ip} (and http://evapulse.local)")
        if not (args.wifi or args.ble or args.both):
            return
        args.host = ip

    run_wifi = args.wifi or args.both
    run_ble = args.ble or args.both
    if not run_wifi and not run_ble:
        ap.error("Specify --wifi, --ble, --both, or --provision-wifi")

    if args.file and args.convert:
        name, data = convert_media_for_esp32(
            args.file,
            size=args.size,
            fps=args.fps,
            max_kb=args.max_kb,
            duration_sec=args.duration,
        )
    else:
        name, data = load_payload(args.file, args.size_kb)
    results = []

    if run_wifi:
        results.append(
            test_wifi_transfer(
                args.host,
                name,
                data,
                clear_first=args.clear,
                verify_download=not args.no_readback,
            )
        )

    if run_ble:
        results.append(
            asyncio.run(
                test_ble_transfer(
                    args.ble_name,
                    name,
                    data,
                    chunk_limit=args.ble_chunk,
                    delay_ms=args.ble_delay_ms,
                    fast_wnr=args.ble_fast,
                )
            )
        )

    print("\n=== Transfer Summary ===")
    all_ok = True
    for r in results:
        status = "PASS" if r["passed"] else "FAIL"
        all_ok = all_ok and r["passed"]
        print(
            f"  {r['transport']:13s} | {r['name']} ({r['bytes']:,} B) | "
            f"{r['seconds']:.2f}s | {r['kbps']:6.1f} KB/s | {status}"
        )

    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
