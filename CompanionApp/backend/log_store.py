"""Thread-safe persistent JSON store for companion Wi-Fi and BLE transfer logs."""

from __future__ import annotations

from datetime import datetime, timezone
from pathlib import Path
from threading import Lock
from typing import Any
import json
import uuid

_BACKEND_DIR = Path(__file__).resolve().parent
_COMPANION_DIR = _BACKEND_DIR.parent
DEFAULT_LOG_PATH = _COMPANION_DIR / "data" / "transfer_logs.json"

_SUCCESS_STATUSES = {"success", "ok", "sent", "done", "verified"}
_WIFI_NAMES = {"wifi", "wi-fi", "wlan", "http"}
_BLE_NAMES = {"ble", "bluetooth", "bt"}


def _utc_now() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")


def _normalize_transport(value: Any) -> str:
    text = str(value or "").strip().lower()
    if text in _WIFI_NAMES:
        return "wifi"
    if text in _BLE_NAMES:
        return "ble"
    return text or "unknown"


def _normalize_status(value: Any) -> str:
    text = str(value or "").strip().lower()
    if text in _SUCCESS_STATUSES:
        return "success"
    if text in {"fail", "failed", "error", "dropped"}:
        return "failed"
    return text or "failed"


def _as_float(value: Any) -> float | None:
    if value is None or value == "":
        return None
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def _as_int(value: Any) -> int | None:
    if value is None or value == "":
        return None
    try:
        return int(value)
    except (TypeError, ValueError):
        return None


class LogStore:
    """JSON-backed transfer log with process-wide locking."""

    def __init__(self, path: str | Path | None = None) -> None:
        self.path = Path(path) if path else DEFAULT_LOG_PATH
        self._lock = Lock()
        self.path.parent.mkdir(parents=True, exist_ok=True)
        if not self.path.exists():
            self._write_unlocked([])

    def add_log(self, entry: dict[str, Any] | None = None, **kwargs: Any) -> dict[str, Any]:
        payload = dict(entry or {})
        payload.update({k: v for k, v in kwargs.items() if v is not None or k not in payload})

        size_bytes = _as_int(
            payload.get("size_bytes", payload.get("sizeBytes", payload.get("size", 0)))
        ) or 0
        duration_ms = _as_int(
            payload.get("duration_ms", payload.get("durationMs", payload.get("ms")))
        )
        kbps = _as_float(payload.get("kbps", payload.get("speed_kbps", payload.get("speedKbps"))))
        if kbps is None and duration_ms and duration_ms > 0 and size_bytes > 0:
            kbps = (size_bytes / 1024.0) / (duration_ms / 1000.0)

        record = {
            "id": str(payload.get("id") or uuid.uuid4()),
            "timestamp": str(payload.get("timestamp") or _utc_now()),
            "title": payload.get("title") or payload.get("filename") or payload.get("name"),
            "filename": payload.get("filename") or payload.get("name") or payload.get("title"),
            "size_bytes": size_bytes,
            "sizeBytes": size_bytes,
            "transport": _normalize_transport(payload.get("transport") or payload.get("radio")),
            "status": _normalize_status(payload.get("status") or payload.get("result")),
            "kbps": kbps,
            "duration_ms": duration_ms,
            "durationMs": duration_ms,
            "sha256": payload.get("sha256"),
            "note": payload.get("note") or payload.get("detail") or payload.get("message"),
        }

        with self._lock:
            logs = self._read_unlocked()
            logs.append(record)
            self._write_unlocked(logs)
        return record

    def get_logs(self, transport: str | None = None) -> list[dict[str, Any]]:
        with self._lock:
            logs = self._read_unlocked()
        if transport:
            wanted = _normalize_transport(transport)
            logs = [item for item in logs if _normalize_transport(item.get("transport")) == wanted]
        return logs

    def clear_logs(self) -> None:
        with self._lock:
            self._write_unlocked([])

    def get_connection_stats(self) -> dict[str, Any]:
        with self._lock:
            logs = self._read_unlocked()

        wifi_speeds: list[float] = []
        ble_speeds: list[float] = []
        for item in logs:
            if _normalize_status(item.get("status")) != "success":
                continue
            kbps = _as_float(item.get("kbps"))
            if kbps is None:
                size_bytes = _as_int(item.get("size_bytes", item.get("sizeBytes"))) or 0
                duration_ms = _as_int(item.get("duration_ms", item.get("durationMs")))
                if duration_ms and duration_ms > 0 and size_bytes > 0:
                    kbps = (size_bytes / 1024.0) / (duration_ms / 1000.0)
            if kbps is None:
                continue
            transport = _normalize_transport(item.get("transport"))
            if transport == "wifi":
                wifi_speeds.append(kbps)
            elif transport == "ble":
                ble_speeds.append(kbps)

        wifi_avg = sum(wifi_speeds) / len(wifi_speeds) if wifi_speeds else 0.0
        ble_avg = sum(ble_speeds) / len(ble_speeds) if ble_speeds else 0.0
        return {
            "wifiAvgKbps": round(wifi_avg, 2),
            "bleAvgKbps": round(ble_avg, 2),
            "wifi_avg_kbps": round(wifi_avg, 2),
            "ble_avg_kbps": round(ble_avg, 2),
            "wifiSuccessCount": len(wifi_speeds),
            "bleSuccessCount": len(ble_speeds),
        }

    def _read_unlocked(self) -> list[dict[str, Any]]:
        if not self.path.exists():
            return []
        try:
            raw = json.loads(self.path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            return []
        if isinstance(raw, dict):
            raw = raw.get("logs", [])
        if not isinstance(raw, list):
            return []
        return [item for item in raw if isinstance(item, dict)]

    def _write_unlocked(self, logs: list[dict[str, Any]]) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp_path = self.path.with_suffix(self.path.suffix + ".tmp")
        tmp_path.write_text(json.dumps(logs, indent=2), encoding="utf-8")
        tmp_path.replace(self.path)


_default_store: LogStore | None = None
_default_lock = Lock()


def get_store(path: str | Path | None = None) -> LogStore:
    global _default_store
    if path is not None:
        return LogStore(path)
    with _default_lock:
        if _default_store is None:
            _default_store = LogStore()
        return _default_store


def add_log(entry: dict[str, Any] | None = None, **kwargs: Any) -> dict[str, Any]:
    return get_store().add_log(entry, **kwargs)


def get_logs(transport: str | None = None) -> list[dict[str, Any]]:
    return get_store().get_logs(transport=transport)


def clear_logs() -> None:
    get_store().clear_logs()


def get_connection_stats() -> dict[str, Any]:
    return get_store().get_connection_stats()
