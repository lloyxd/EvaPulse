"""Wi-Fi HTTP client for EvaPulse WirelessSync REST API."""

import time
from typing import Any

from .checksum import sha256_hex


def normalize_base_url(host: str) -> str:
    base = host.strip()
    if not (base.startswith("http://") or base.startswith("https://")):
        base = f"http://{base}"
    return base.rstrip("/")


class EvaPulseWifiClient:
    """Client wrapper for EvaPulse HTTP endpoints."""

    def __init__(self, host: str, session: Any = None, timeout: float = 8.0):
        self.base_url = normalize_base_url(host)
        self.timeout = timeout
        if session is not None:
            self._http = session
        else:
            try:
                import requests
            except ImportError as exc:
                raise RuntimeError("requests is required: pip install requests") from exc
            self._http = requests

    def get_info(self) -> dict:
        resp = self._http.get(f"{self.base_url}/api/info", timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def list_files(self, include_hash: bool = False) -> dict:
        params = {"hash": "1"} if include_hash else {}
        resp = self._http.get(f"{self.base_url}/api/files", params=params, timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def delete_file(self, name: str) -> dict:
        resp = self._http.delete(f"{self.base_url}/api/files", params={"name": name}, timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def clear_media(self) -> dict:
        resp = self._http.delete(f"{self.base_url}/api/files", params={"all": "1"}, timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def play_file(self, name: str) -> dict:
        resp = self._http.post(f"{self.base_url}/api/play", params={"name": name}, timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def set_mode(self, mode: str) -> dict:
        resp = self._http.post(f"{self.base_url}/api/mode", params={"m": mode}, timeout=self.timeout)
        resp.raise_for_status()
        return resp.json()

    def configure_wifi(self, ssid: str, password: str) -> dict:
        resp = self._http.post(
            f"{self.base_url}/api/wifi",
            params={"ssid": ssid, "pass": password},
            timeout=self.timeout,
        )
        resp.raise_for_status()
        return resp.json()

    def download_bytes(self, name: str, timeout: float = 60.0) -> bytes:
        resp = self._http.get(f"{self.base_url}/api/download", params={"name": name}, timeout=timeout)
        resp.raise_for_status()
        return resp.content

    def upload_bytes(
        self,
        name: str,
        data: bytes,
        clear_first: bool = False,
        verify_download: bool = True,
        timeout: float = 60.0,
    ) -> dict:
        info = self.get_info()
        print(
            f"[WIFI] Device: {info.get('chip')} | IP: {info.get('ip')} | "
            f"Free LittleFS: {info.get('fs_free', 0) / 1024:.1f} / {info.get('fs_total', 0) / 1024:.1f} KB"
        )

        if clear_first:
            self.clear_media()
            print("[WIFI] Cleared /media")

        local_sha = sha256_hex(data)
        print(f"[WIFI] Uploading {name} ({len(data):,} B, sha256={local_sha[:16]}...) ...")

        t0 = time.perf_counter()
        resp = self._http.post(
            f"{self.base_url}/api/upload",
            params={"name": name},
            files={"file": (name, data, "application/octet-stream")},
            timeout=timeout,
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
            dl_bytes = self.download_bytes(res["name"], timeout=timeout)
            dl_sha = sha256_hex(dl_bytes)
            dl_ok = (dl_sha == local_sha) and (len(dl_bytes) == len(data))
            print(f"[WIFI] SHA-256 readback check: {'PASS' if dl_ok else 'FAIL'} ({dl_sha[:16]}...)")

        return {
            "transport": "Wi-Fi HTTP",
            "name": res["name"],
            "bytes": len(data),
            "seconds": dt,
            "kbps": kbps,
            "passed": sha_ok and dl_ok,
        }
