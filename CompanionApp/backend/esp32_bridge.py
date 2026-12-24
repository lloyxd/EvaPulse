"""ESP32 Wi-Fi HTTP and Bluetooth LE GATT bridge for the EvaPulse companion."""

from __future__ import annotations

import asyncio
import hashlib
import socket
import time
from typing import Any, Callable

ProgressCallback = Callable[[float, float], None]

BLE_DEVICE_NAME = "EvaPulse-Sync"
BLE_SERVICE_UUID = "e7a00001-5055-4c53-4500-000000000001"
BLE_CTRL_UUID = "e7a00002-5055-4c53-4500-000000000001"
BLE_DATA_UUID = "e7a00003-5055-4c53-4500-000000000001"

DEFAULT_WIFI_HOST = "evapulse.local"
WIFI_CANDIDATE_HOSTS = ("evapulse.local", "192.168.4.1")
STATUS_TIMEOUT_S = 2.5
UPLOAD_TIMEOUT_S = 60.0
BLE_CHUNK_BYTES = 240
BLE_PACE_S = 0.002
BLE_WINDOW_BYTES = 8192
BLE_SCAN_TIMEOUT_S = 6.0
BLE_CMD_TIMEOUT_S = 8.0
BLE_ACK_TIMEOUT_S = 15.0


class DeviceOfflineError(RuntimeError):
    """Raised when the ESP32 cannot be reached over the requested transport."""


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def normalize_base_url(host: str) -> str:
    base = (host or DEFAULT_WIFI_HOST).strip()
    if not (base.startswith("http://") or base.startswith("https://")):
        base = f"http://{base}"
    return base.rstrip("/")


def parse_ble_info(reply: str) -> dict[str, Any]:
    """Parse INFO:<fs_free>:<fs_total>:<ip_or_mode>."""
    if not reply.startswith("INFO:"):
        raise ValueError(f"Unexpected INFO reply: {reply}")
    parts = reply.split(":", 3)
    fs_free = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
    fs_total = int(parts[2]) if len(parts) > 2 and parts[2].isdigit() else 0
    ip_or_mode = parts[3] if len(parts) > 3 else "ble"
    return {
        "fs_free": fs_free,
        "fs_total": fs_total,
        "fs_used": max(0, fs_total - fs_free),
        "ip_or_mode": ip_or_mode,
        "mode": "ble" if ip_or_mode in {"ble", "BLE", ""} else "wifi",
        "raw": reply,
    }


def parse_ble_list(reply: str) -> list[dict[str, Any]]:
    """Parse LIST:<name>=<size>,... into [{name, size}, ...]."""
    if not reply.startswith("LIST:"):
        raise ValueError(f"Unexpected LIST reply: {reply}")
    body = reply[5:].strip()
    if not body:
        return []
    files: list[dict[str, Any]] = []
    for item in body.split(","):
        if "=" not in item:
            continue
        name, size_s = item.rsplit("=", 1)
        try:
            size = int(size_s)
        except ValueError:
            size = 0
        files.append({"name": name, "size": size})
    return files


def parse_ble_done(reply: str) -> tuple[int, str, int]:
    """Parse DONE:<size>:<sha256>:<ms>."""
    if not reply.startswith("DONE:"):
        raise ValueError(f"Unexpected DONE reply: {reply}")
    parts = reply.split(":")
    if len(parts) < 4:
        raise ValueError(f"Malformed DONE reply: {reply}")
    return int(parts[1]), parts[2].lower(), int(parts[3])


def iter_chunks(data: bytes, chunk_size: int = BLE_CHUNK_BYTES):
    step = max(1, min(int(chunk_size), BLE_CHUNK_BYTES))
    for offset in range(0, len(data), step):
        yield data[offset : offset + step]


def _device_matches(device: Any, advertisement: Any) -> bool:
    """Match EvaPulse-Sync by name or service UUID (Windows scan-cache safe)."""
    name = getattr(device, "name", None) or ""
    local_name = getattr(advertisement, "local_name", None) or ""
    uuids = [str(u).lower() for u in (getattr(advertisement, "service_uuids", None) or [])]
    name_ok = name == BLE_DEVICE_NAME or local_name == BLE_DEVICE_NAME
    uuid_ok = BLE_SERVICE_UUID.lower() in uuids
    return bool(name_ok or uuid_ok)


class Esp32Bridge:
    """Talks to EvaPulse over dedicated Wi-Fi HTTP or BLE GATT without crashing offline."""

    def __init__(self, host: str = DEFAULT_WIFI_HOST):
        self.host = host or DEFAULT_WIFI_HOST
        self.last_screen_w = 128
        self.last_screen_h = 128
        self.last_info: dict[str, Any] | None = None
        self._ble_lock = asyncio.Lock()

    def set_host(self, host: str) -> str:
        cleaned = (host or "").strip()
        if cleaned.startswith("http://"):
            cleaned = cleaned[7:]
        elif cleaned.startswith("https://"):
            cleaned = cleaned[8:]
        self.host = cleaned.rstrip("/") or DEFAULT_WIFI_HOST
        return self.host

    def _base_url(self) -> str:
        return normalize_base_url(self.host)

    def _http(self):
        try:
            import requests
        except ImportError as exc:
            raise RuntimeError("requests is required: pip install requests") from exc
        return requests

    def _wifi_request(
        self,
        method: str,
        path: str,
        *,
        timeout: float = STATUS_TIMEOUT_S,
        params: dict[str, Any] | None = None,
        files: Any = None,
        expect_json: bool = True,
    ) -> Any:
        requests = self._http()
        url = f"{self._base_url()}{path}"
        try:
            resp = requests.request(
                method,
                url,
                params=params,
                files=files,
                timeout=timeout,
            )
        except (requests.RequestException, OSError, socket.timeout) as exc:
            raise DeviceOfflineError(f"Wi-Fi unreachable at {self.host}: {exc}") from exc
        if resp.status_code >= 400:
            raise DeviceOfflineError(f"Wi-Fi HTTP {resp.status_code} from {path}: {resp.text[:200]}")
        if not expect_json:
            return resp
        try:
            return resp.json()
        except ValueError as exc:
            raise DeviceOfflineError(f"Wi-Fi returned non-JSON from {path}") from exc

    def wifi_reachable(self) -> bool:
        try:
            self.get_info()
            return True
        except Exception:
            return False

    def get_info(self) -> dict[str, Any]:
        info = self._wifi_request("GET", "/api/info", timeout=STATUS_TIMEOUT_S)
        if not isinstance(info, dict):
            raise DeviceOfflineError("Wi-Fi /api/info did not return an object")
        screen_w = int(info.get("screen_w") or self.last_screen_w)
        screen_h = int(info.get("screen_h") or self.last_screen_h)
        self.last_screen_w = screen_w
        self.last_screen_h = screen_h
        self.last_info = info
        return info

    def list_files(self, include_hash: bool = False) -> list[dict[str, Any]]:
        params = {"hash": "1"} if include_hash else None
        payload = self._wifi_request("GET", "/api/files", timeout=STATUS_TIMEOUT_S, params=params)
        if isinstance(payload, dict):
            files = payload.get("files") or []
        elif isinstance(payload, list):
            files = payload
        else:
            files = []
        out: list[dict[str, Any]] = []
        for item in files:
            if isinstance(item, dict) and item.get("name"):
                out.append(
                    {
                        "name": str(item["name"]),
                        "size": int(item.get("size") or 0),
                        **({"sha256": item["sha256"]} if item.get("sha256") else {}),
                    }
                )
        return out

    def upload_file(
        self,
        name: str,
        data: bytes,
        on_progress: ProgressCallback | None = None,
    ) -> dict[str, Any]:
        if on_progress:
            on_progress(0.0, 0.0)
        t0 = time.perf_counter()
        local_sha = sha256_hex(data)
        result = self._wifi_request(
            "POST",
            "/api/upload",
            timeout=UPLOAD_TIMEOUT_S,
            params={"name": name},
            files={"file": (name, data, "application/octet-stream")},
        )
        elapsed = max(time.perf_counter() - t0, 0.001)
        kbps = (len(data) / 1024.0) / elapsed
        if on_progress:
            on_progress(100.0, kbps)
        if not isinstance(result, dict) or not result.get("ok", True):
            raise RuntimeError(f"Wi-Fi upload rejected: {result}")
        remote_sha = str(result.get("sha256") or "").lower()
        remote_size = int(result.get("size") or len(data))
        passed = (not remote_sha or remote_sha == local_sha) and remote_size == len(data)
        if remote_sha and remote_sha != local_sha:
            raise RuntimeError("Wi-Fi SHA-256 mismatch after upload")
        return {
            "ok": True,
            "transport": "wifi",
            "name": result.get("name") or name,
            "bytes": len(data),
            "seconds": elapsed,
            "kbps": kbps,
            "sha256": local_sha,
            "passed": passed,
            "playing": result.get("playing"),
            "raw": result,
        }

    def delete_file(self, name: str) -> dict[str, Any]:
        return self._wifi_request(
            "DELETE",
            "/api/files",
            timeout=STATUS_TIMEOUT_S,
            params={"name": name},
        )

    def clear_all(self) -> dict[str, Any]:
        return self._wifi_request(
            "DELETE",
            "/api/files",
            timeout=STATUS_TIMEOUT_S,
            params={"all": "1"},
        )

    def play_file(self, name: str) -> dict[str, Any]:
        return self._wifi_request(
            "POST",
            "/api/play",
            timeout=STATUS_TIMEOUT_S,
            params={"name": name},
        )

    def set_mode(self, mode: str) -> dict[str, Any]:
        mode = (mode or "").strip().lower()
        if mode not in {"wifi", "ble"}:
            raise ValueError("mode must be wifi or ble")
        try:
            return self._wifi_request(
                "POST",
                "/api/mode",
                timeout=STATUS_TIMEOUT_S,
                params={"m": mode},
            )
        except DeviceOfflineError:
            # Device reboots immediately after accepting the mode switch.
            return {"ok": True, "mode": mode, "rebooting": True}

    def configure_wifi(self, ssid: str, password: str) -> dict[str, Any]:
        try:
            return self._wifi_request(
                "POST",
                "/api/wifi",
                timeout=STATUS_TIMEOUT_S,
                params={"ssid": ssid, "pass": password},
            )
        except DeviceOfflineError:
            return {"ok": True, "ssid": ssid, "rebooting": True}

    def safe_get_info(self) -> dict[str, Any] | None:
        try:
            return self.get_info()
        except Exception:
            return None

    def safe_list_files(self) -> list[dict[str, Any]]:
        try:
            return self.list_files()
        except Exception:
            return []

    async def _find_ble_device(self, timeout: float = BLE_SCAN_TIMEOUT_S):
        try:
            from bleak import BleakScanner
        except ImportError as exc:
            raise RuntimeError("bleak is required for BLE: pip install bleak") from exc
        try:
            device = await BleakScanner.find_device_by_filter(
                _device_matches,
                timeout=timeout,
            )
        except Exception as exc:
            raise DeviceOfflineError(f"BLE scan failed: {exc}") from exc
        if device is None:
            raise DeviceOfflineError(
                f'BLE device "{BLE_DEVICE_NAME}" not found. Ensure ESP32 is in BLE mode.'
            )
        return device

    async def ble_reachable(self, timeout: float = 4.0) -> bool:
        try:
            await self._find_ble_device(timeout=timeout)
            return True
        except Exception:
            return False

    async def _ble_session(self, timeout: float = BLE_SCAN_TIMEOUT_S):
        from bleak import BleakClient

        device = await self._find_ble_device(timeout=timeout)
        client = BleakClient(device)
        try:
            await client.connect()
        except Exception as exc:
            raise DeviceOfflineError(f"BLE connect failed: {exc}") from exc
        return client

    async def _ble_command(
        self,
        command: bytes | str,
        *,
        timeout: float = BLE_CMD_TIMEOUT_S,
        scan_timeout: float = BLE_SCAN_TIMEOUT_S,
    ) -> str:
        payload = command.encode("utf-8") if isinstance(command, str) else command
        async with self._ble_lock:
            client = await self._ble_session(timeout=scan_timeout)
            reply_q: asyncio.Queue[str] = asyncio.Queue()

            def on_notify(_sender, data: bytearray):
                reply_q.put_nowait(data.decode("utf-8", errors="replace"))

            try:
                await client.start_notify(BLE_CTRL_UUID, on_notify)
                await client.write_gatt_char(BLE_CTRL_UUID, payload, response=True)
                reply = await asyncio.wait_for(reply_q.get(), timeout=timeout)
                try:
                    await client.stop_notify(BLE_CTRL_UUID)
                except Exception:
                    pass
                return reply
            except DeviceOfflineError:
                raise
            except Exception as exc:
                raise DeviceOfflineError(f"BLE command failed: {exc}") from exc
            finally:
                try:
                    await client.disconnect()
                except Exception:
                    pass

    async def ble_get_info(self, scan_timeout: float = BLE_SCAN_TIMEOUT_S) -> dict[str, Any]:
        reply = await self._ble_command(b"INFO", scan_timeout=scan_timeout)
        info = parse_ble_info(reply)
        info["screen_w"] = self.last_screen_w
        info["screen_h"] = self.last_screen_h
        info["device"] = BLE_DEVICE_NAME
        info["mode"] = "ble"
        return info

    async def ble_list_files(self) -> list[dict[str, Any]]:
        reply = await self._ble_command(b"LIST")
        return parse_ble_list(reply)

    async def ble_play_file(self, name: str) -> str:
        reply = await self._ble_command(f"PLAY:{name}")
        if reply.startswith("ERR:"):
            raise RuntimeError(reply)
        return reply

    async def ble_delete_file(self, name: str) -> str:
        reply = await self._ble_command(f"DEL:{name}")
        if reply.startswith("ERR:"):
            raise RuntimeError(reply)
        return reply

    async def ble_clear_all(self) -> str:
        return await self._ble_command(b"CLEAR")

    async def ble_set_mode(self, mode: str) -> str:
        mode = (mode or "").strip().lower()
        if mode == "wifi":
            try:
                return await self._ble_command(b"MODE:WIFI", timeout=6.0)
            except DeviceOfflineError:
                return "MODE_OK:WIFI"
        if mode == "ble":
            return "MODE_OK:BLE"
        raise ValueError("mode must be wifi or ble")

    async def ble_configure_wifi(self, ssid: str, password: str) -> str:
        try:
            reply = await self._ble_command(f"WIFI:{ssid}\t{password}", timeout=12.0)
        except DeviceOfflineError:
            return "WIFI_SAVED:REBOOTING"
        if reply.startswith("ERR:"):
            raise RuntimeError(reply)
        return reply

    async def ble_upload_file(
        self,
        name: str,
        data: bytes,
        on_progress: ProgressCallback | None = None,
        *,
        fast_wnr: bool = True,
    ) -> dict[str, Any]:
        from bleak import BleakClient

        local_sha = sha256_hex(data)
        if on_progress:
            on_progress(0.0, 0.0)

        async with self._ble_lock:
            device = await self._find_ble_device()
            reply_q: asyncio.Queue[str] = asyncio.Queue()

            def on_notify(_sender, payload: bytearray):
                reply_q.put_nowait(payload.decode("utf-8", errors="replace"))

            client = BleakClient(device)
            used_fallback = False
            try:
                await client.connect()
                await client.start_notify(BLE_CTRL_UUID, on_notify)

                await client.write_gatt_char(BLE_CTRL_UUID, b"INFO", response=True)
                await asyncio.wait_for(reply_q.get(), timeout=BLE_CMD_TIMEOUT_S)

                start_cmd = f"START:{name}:{len(data)}".encode("utf-8")
                await client.write_gatt_char(BLE_CTRL_UUID, start_cmd, response=True)
                ready_msg = await asyncio.wait_for(reply_q.get(), timeout=BLE_CMD_TIMEOUT_S)
                if not ready_msg.startswith("READY:"):
                    raise RuntimeError(f"ESP32 rejected BLE transfer: {ready_msg}")

                parts = ready_msg.split(":")
                window_bytes = BLE_WINDOW_BYTES
                if len(parts) > 1:
                    try:
                        window_bytes = max(BLE_CHUNK_BYTES, int(parts[1]))
                    except ValueError:
                        window_bytes = BLE_WINDOW_BYTES
                window_bytes = min(window_bytes, BLE_WINDOW_BYTES)

                t0 = time.perf_counter()
                sent = 0
                acked = 0
                use_wnr = bool(fast_wnr)

                async def drain_acks(until_caught_up: bool) -> None:
                    nonlocal acked
                    while True:
                        try:
                            msg = reply_q.get_nowait()
                        except asyncio.QueueEmpty:
                            break
                        if msg.startswith("ACK:"):
                            acked = int(msg.split(":", 1)[1])
                        elif msg.startswith("ERR:"):
                            raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")
                    if until_caught_up:
                        while acked < sent:
                            msg = await asyncio.wait_for(reply_q.get(), timeout=BLE_ACK_TIMEOUT_S)
                            if msg.startswith("ACK:"):
                                acked = int(msg.split(":", 1)[1])
                                if (sent - acked) < window_bytes:
                                    break
                            elif msg.startswith("ERR:"):
                                raise RuntimeError(f"ESP32 BLE error mid-transfer: {msg}")

                async def write_chunk(chunk: bytes, with_response: bool) -> None:
                    await client.write_gatt_char(
                        BLE_DATA_UUID,
                        chunk,
                        response=with_response,
                    )

                try:
                    for chunk in iter_chunks(data, BLE_CHUNK_BYTES):
                        await drain_acks(until_caught_up=False)
                        if use_wnr and (sent - acked) >= window_bytes:
                            await drain_acks(until_caught_up=True)
                        await write_chunk(chunk, with_response=not use_wnr)
                        sent += len(chunk)
                        if use_wnr and BLE_PACE_S > 0:
                            await asyncio.sleep(BLE_PACE_S)
                        now = time.perf_counter()
                        if on_progress:
                            pct = (sent * 100.0) / max(len(data), 1)
                            kbps = (sent / 1024.0) / max(now - t0, 0.001)
                            on_progress(pct, kbps)
                except Exception as fast_exc:
                    if not use_wnr:
                        raise
                    used_fallback = True
                    try:
                        await client.write_gatt_char(BLE_CTRL_UUID, b"ABORT", response=True)
                        await asyncio.wait_for(reply_q.get(), timeout=4.0)
                    except Exception:
                        pass
                    while not reply_q.empty():
                        reply_q.get_nowait()
                    await client.write_gatt_char(BLE_CTRL_UUID, start_cmd, response=True)
                    ready_msg = await asyncio.wait_for(reply_q.get(), timeout=BLE_CMD_TIMEOUT_S)
                    if not ready_msg.startswith("READY:"):
                        raise RuntimeError(
                            f"BLE fast transfer failed ({fast_exc}); reliable retry rejected: {ready_msg}"
                        ) from fast_exc
                    t0 = time.perf_counter()
                    sent = 0
                    acked = 0
                    use_wnr = False
                    for chunk in iter_chunks(data, BLE_CHUNK_BYTES):
                        await write_chunk(chunk, with_response=True)
                        sent += len(chunk)
                        now = time.perf_counter()
                        if on_progress:
                            pct = (sent * 100.0) / max(len(data), 1)
                            kbps = (sent / 1024.0) / max(now - t0, 0.001)
                            on_progress(pct, kbps)

                await client.write_gatt_char(BLE_CTRL_UUID, b"END", response=True)
                done_msg = ""
                while True:
                    msg = await asyncio.wait_for(reply_q.get(), timeout=BLE_ACK_TIMEOUT_S)
                    if msg.startswith("ACK:"):
                        continue
                    if msg.startswith("DONE:"):
                        done_msg = msg
                        break
                    if msg.startswith("ERR:"):
                        raise RuntimeError(f"ESP32 BLE error on finish: {msg}")

                elapsed = max(time.perf_counter() - t0, 0.001)
                remote_size, remote_sha, esp_ms = parse_ble_done(done_msg)
                passed = remote_size == len(data) and remote_sha == local_sha
                if not passed:
                    raise RuntimeError(
                        f"BLE SHA-256 mismatch: local {local_sha[:16]} vs remote {remote_sha[:16]}"
                    )
                kbps = (len(data) / 1024.0) / elapsed
                if on_progress:
                    on_progress(100.0, kbps)
                try:
                    await client.stop_notify(BLE_CTRL_UUID)
                except Exception:
                    pass
                return {
                    "ok": True,
                    "transport": "ble",
                    "name": name,
                    "bytes": len(data),
                    "seconds": elapsed,
                    "kbps": kbps,
                    "sha256": local_sha,
                    "passed": True,
                    "esp_ms": esp_ms,
                    "fallback": used_fallback,
                    "done": done_msg,
                }
            except DeviceOfflineError:
                raise
            except Exception as exc:
                try:
                    await client.write_gatt_char(BLE_CTRL_UUID, b"ABORT", response=True)
                except Exception:
                    pass
                raise RuntimeError(f"BLE upload failed: {exc}") from exc
            finally:
                try:
                    await client.disconnect()
                except Exception:
                    pass

    async def detect_transport(self) -> str | None:
        if await asyncio.to_thread(self.wifi_reachable):
            return "wifi"
        if await self.ble_reachable(timeout=4.0):
            return "ble"
        return None
