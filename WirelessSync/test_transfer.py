"""
EvaPulse — Wi-Fi & BLE Transfer Testbench CLI

Thin CLI wrapper over the `evapulse_sync` package for transferring images (.jpg),
videos (.evav), and music (.mp3) over Wi-Fi HTTP or Bluetooth LE GATT, plus
remote control (list, play, clear, radio mode switching, BLE Wi-Fi provisioning).
"""

import argparse
import asyncio
import os
import sys

# Ensure sibling `evapulse_sync` package is importable regardless of working directory
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from evapulse_sync.ble_client import EvaPulseBleClient
from evapulse_sync.checksum import load_raw_file, make_test_payload
from evapulse_sync.constants import (
    BLE_DEVICE_NAME,
    DEFAULT_BLE_CHUNK_BYTES,
    DEFAULT_BLE_DELAY_MS,
    DEFAULT_WIFI_HOST,
)
from evapulse_sync.converter import convert_media_for_esp32
from evapulse_sync.evav import inspect_evav
from evapulse_sync.wifi_client import EvaPulseWifiClient


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="EvaPulse Wi-Fi and BLE media transfer CLI")
    ap.add_argument("--wifi", action="store_true", help="Use Wi-Fi HTTP transport")
    ap.add_argument("--ble", action="store_true", help="Use Bluetooth LE GATT transport")
    ap.add_argument("--both", action="store_true", help="Run both Wi-Fi and BLE transfers")
    ap.add_argument("--host", default=DEFAULT_WIFI_HOST,
                    help=f"ESP32 IP or mDNS host (default: {DEFAULT_WIFI_HOST})")
    ap.add_argument("--ble-name", default=BLE_DEVICE_NAME,
                    help=f"BLE device name (default: {BLE_DEVICE_NAME})")
    ap.add_argument("--ble-chunk", type=int, default=DEFAULT_BLE_CHUNK_BYTES,
                    help=f"Max BLE chunk size in bytes (default: {DEFAULT_BLE_CHUNK_BYTES})")
    ap.add_argument("--ble-delay-ms", type=float, default=DEFAULT_BLE_DELAY_MS,
                    help=f"BLE inter-chunk pacing delay in ms (default: {DEFAULT_BLE_DELAY_MS:g})")
    ap.add_argument("--ble-fast", action="store_true",
                    help="Use windowed Write-Without-Response over BLE")
    ap.add_argument("--file", default=None,
                    help="Local image, video, audio, or binary file to transfer")
    ap.add_argument("--convert", action="store_true",
                    help="Convert image->.jpg, video->.evav, or audio->.mp3 before upload")
    ap.add_argument("--size", type=int, default=128, help="Target square display size (default: 128)")
    ap.add_argument("--fps", type=int, default=12, help="Target video FPS (default: 12)")
    ap.add_argument("--max-kb", type=int, default=550, help="Target max size in KB (default: 550)")
    ap.add_argument("--duration", type=float, default=None, help="Optional clip trim duration in seconds")
    ap.add_argument("--size-kb", type=int, default=64,
                    help="Synthetic test payload size in KB when --file is omitted (default: 64)")
    ap.add_argument("--clear", action="store_true", help="Clear /media on ESP32 before upload")
    ap.add_argument("--no-readback", action="store_true", help="Skip Wi-Fi HTTP readback SHA-256 check")
    ap.add_argument("--provision-wifi", nargs=2, metavar=("SSID", "PASSWORD"),
                    help="Provision 2.4 GHz Wi-Fi credentials over BLE")
    ap.add_argument("--inspect", metavar="EVAV_FILE",
                    help="Inspect and validate a local .evav file without connecting")
    ap.add_argument("--list", action="store_true", help="List files stored in ESP32 /media")
    ap.add_argument("--play", metavar="FILENAME", help="Start playing a stored .evav/.jpg on ESP32")
    ap.add_argument("--mode", choices=["ble", "wifi"],
                    help="Switch ESP32 radio mode (requires --wifi or --ble)")
    return ap


def main():
    ap = build_parser()
    args = ap.parse_args()

    if args.inspect:
        _, raw = load_raw_file(args.inspect)
        info = inspect_evav(raw)
        print(
            f"EVAV v{info.version}: {info.width}x{info.height} @ {info.fps} fps | "
            f"{info.frame_count} frames | {info.total_bytes / 1024:.1f} KB "
            f"(avg {info.avg_frame_bytes:.0f} B/frame)"
        )
        return

    wifi_client = EvaPulseWifiClient(args.host)
    ble_client = EvaPulseBleClient(args.ble_name)

    if args.provision_wifi:
        ssid, pwd = args.provision_wifi
        reply = asyncio.run(ble_client.provision_wifi(ssid, pwd))
        print(f"[BLE] Provisioning reply: {reply}")
        if not (args.wifi or args.ble or args.both):
            return

    if args.mode:
        if args.wifi:
            print("[WIFI] Mode switch:", wifi_client.set_mode(args.mode))
        elif args.ble and args.mode == "wifi":
            print("[BLE] Mode switch:", asyncio.run(ble_client.switch_to_wifi()))
        else:
            ap.error("Specify --wifi (for ble/wifi) or --ble --mode wifi")
        return

    if args.list:
        if args.ble:
            for fname, sz in asyncio.run(ble_client.list_files()):
                print(f"  {fname} ({sz / 1024:.1f} KB)")
        else:
            res = wifi_client.list_files()
            for item in res.get("files", []):
                print(f"  {item['name']} ({item['size'] / 1024:.1f} KB)")
        return

    if args.play:
        if args.ble:
            print("[BLE]", asyncio.run(ble_client.play_file(args.play)))
        else:
            print("[WIFI]", wifi_client.play_file(args.play))
        return

    run_wifi = args.wifi or args.both
    run_ble = args.ble or args.both
    if not run_wifi and not run_ble:
        ap.error("Specify --wifi, --ble, --both, --provision-wifi, --list, --play, --mode, or --inspect")

    if args.file and args.convert:
        name, data = convert_media_for_esp32(
            args.file,
            size=args.size,
            fps=args.fps,
            max_kb=args.max_kb,
            duration_sec=args.duration,
        )
    elif args.file:
        name, data = load_raw_file(args.file)
    else:
        name, data = make_test_payload(args.size_kb)

    results = []
    if run_wifi:
        results.append(
            wifi_client.upload_bytes(
                name,
                data,
                clear_first=args.clear,
                verify_download=not args.no_readback,
            )
        )

    if run_ble:
        if args.clear and not run_wifi:
            print("[BLE]", asyncio.run(ble_client.clear_media()))
        results.append(
            asyncio.run(
                ble_client.upload_bytes(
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
