"""Bluetooth LE GATT client for EvaPulse WirelessSync."""

import asyncio
import time

from .checksum import sha256_hex
from .constants import (
    BLE_CTRL_UUID,
    BLE_DATA_UUID,
    BLE_DEVICE_NAME,
    BLE_SERVICE_UUID,
    DEFAULT_BLE_CHUNK_BYTES,
    DEFAULT_BLE_DELAY_MS,
)


def build_start_command(name: str, size_bytes: int) -> bytes:
    return f"START:{name}:{size_bytes}".encode("utf-8")


def build_wifi_command(ssid: str, password: str) -> bytes:
    return f"WIFI:{ssid}\t{password}".encode("utf-8")


def parse_file_list_reply(reply: str) -> list[tuple[str, int]]:
    """Parse 'LIST:a.evav=1234,b.jpg=567' into [(name, size), ...]."""
    if not reply.startswith("LIST:"):
        raise ValueError(f"Unexpected LIST reply: {reply}")
    body = reply[5:].strip()
    if not body:
        return []
    out: list[tuple[str, int]] = []
    for item in body.split(","):
        if "=" in item:
            fname, sz = item.rsplit("=", 1)
            out.append((fname, int(sz)))
    return out


def iter_chunks(data: bytes, chunk_size: int):
    step = max(1, int(chunk_size))
    for i in range(0, len(data), step):
        yield data[i : i + step]


class EvaPulseBleClient:
    """Async BLE GATT client for control commands and verified media transfers."""

    def __init__(self, device_name: str = BLE_DEVICE_NAME, scan_timeout: float = 10.0):
        self.device_name = device_name
        self.scan_timeout = scan_timeout

    async def find_device(self):
        try:
            from bleak import BleakScanner
        except ImportError as exc:
            raise RuntimeError("bleak is required for BLE: pip install bleak") from exc

        print(f"\n[BLE] Scanning for \"{self.device_name}\" ({self.scan_timeout:.0f}s)...")
        dev = await BleakScanner.find_device_by_filter(
            lambda d, adv: (d.name == self.device_name)
            or (BLE_SERVICE_UUID.lower() in [u.lower() for u in (adv.service_uuids or [])]),
            timeout=self.scan_timeout,
        )
        if not dev:
            raise RuntimeError(
                f"BLE device \"{self.device_name}\" not found. Ensure ESP32 is in BLE mode."
            )
        print(f"[BLE] Found: {dev.name} ({dev.address})")
        return dev

    async def _send_simple_cmd(self, cmd: bytes, timeout: float = 10.0) -> str:
        from bleak import BleakClient

        dev = await self.find_device()
        reply_q: asyncio.Queue[str] = asyncio.Queue()

        def on_notify(_sender, payload: bytearray):
            reply_q.put_nowait(payload.decode("utf-8", errors="replace"))

        async with BleakClient(dev) as client:
            await client.start_notify(BLE_CTRL_UUID, on_notify)
            await client.write_gatt_char(BLE_CTRL_UUID, cmd, response=True)
            resp = await asyncio.wait_for(reply_q.get(), timeout=timeout)
            await client.stop_notify(BLE_CTRL_UUID)
            return resp

    async def get_info(self) -> str:
        return await self._send_simple_cmd(b"INFO")

    async def list_files(self) -> list[tuple[str, int]]:
        resp = await self._send_simple_cmd(b"LIST")
        return parse_file_list_reply(resp)

    async def clear_media(self) -> str:
        return await self._send_simple_cmd(b"CLEAR")

    async def delete_file(self, name: str) -> str:
        return await self._send_simple_cmd(f"DEL:{name}".encode("utf-8"))

    async def play_file(self, name: str) -> str:
        return await self._send_simple_cmd(f"PLAY:{name}".encode("utf-8"))

    async def switch_to_wifi(self) -> str:
        return await self._send_simple_cmd(b"MODE:WIFI")

    async def provision_wifi(self, ssid: str, password: str) -> str:
        resp = await self._send_simple_cmd(build_wifi_command(ssid, password), timeout=15.0)
        if not (resp.startswith("WIFI_OK:") or resp.startswith("WIFI_SAVED:")):
            raise RuntimeError(f"Wi-Fi provisioning failed: {resp}")
        return resp

    async def upload_bytes(
        self,
        name: str,
        data: bytes,
        chunk_limit: int = DEFAULT_BLE_CHUNK_BYTES,
        delay_ms: float = DEFAULT_BLE_DELAY_MS,
        fast_wnr: bool = False,
    ) -> dict:
        from bleak import BleakClient

        dev = await self.find_device()
        reply_q: asyncio.Queue[str] = asyncio.Queue()

        def on_notify(_sender, payload: bytearray):
            reply_q.put_nowait(payload.decode("utf-8", errors="replace"))

        local_sha = sha256_hex(data)

        async with BleakClient(dev) as client:
            mtu = getattr(client, "mtu_size", 23) or 23
            data_char = client.services.get_characteristic(BLE_DATA_UUID)
            max_payload = getattr(data_char, "max_write_without_response_size", mtu - 3) or (mtu - 3)
            chunk_size = min(max(max_payload, 20), max(20, chunk_limit))
            mode_str = "write-no-resp" if fast_wnr else "write-with-resp"
            print(f"[BLE] Connected (MTU={mtu}, chunk={chunk_size} B, mode={mode_str}, pace={delay_ms:g} ms)")

            await client.start_notify(BLE_CTRL_UUID, on_notify)

            await client.write_gatt_char(BLE_CTRL_UUID, b"INFO", response=True)
            info_msg = await asyncio.wait_for(reply_q.get(), timeout=5.0)
            print(f"[BLE] Device info: {info_msg}")

            await client.write_gatt_char(BLE_CTRL_UUID, build_start_command(name, len(data)), response=True)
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

            for chunk in iter_chunks(data, chunk_size):
                while not reply_q.empty():
                    msg = reply_q.get_nowait()
                    if msg.startswith("ACK:"):
                        acked = int(msg.split(":", 1)[1])
                    elif msg.startswith("ERR:"):
                        raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")

                if fast_wnr and (sent - acked) >= window_bytes:
                    while acked < sent:
                        msg = await asyncio.wait_for(reply_q.get(), timeout=15.0)
                        if msg.startswith("ACK:"):
                            acked = int(msg.split(":", 1)[1])
                            if (sent - acked) < window_bytes:
                                break
                        elif msg.startswith("ERR:"):
                            raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")

                await client.write_gatt_char(BLE_DATA_UUID, chunk, response=not fast_wnr)
                sent += len(chunk)
                if delay_s > 0:
                    await asyncio.sleep(delay_s)

                now = time.perf_counter()
                if (now - last_print) >= 1.5 or sent == len(data):
                    pct = (sent * 100.0) / max(len(data), 1)
                    rate = (sent / 1024.0) / max(now - t0, 0.001)
                    print(f"  [BLE] {sent:,}/{len(data):,} B ({pct:5.1f}%) @ {rate:.1f} KB/s")
                    last_print = now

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
