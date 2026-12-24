"""FastAPI TestClient coverage for status, staging, prepare, and logs."""

from __future__ import annotations

import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import AsyncMock

from fastapi.testclient import TestClient
from PIL import Image

COMPANION_DIR = Path(__file__).resolve().parents[1]
if str(COMPANION_DIR) not in sys.path:
    sys.path.insert(0, str(COMPANION_DIR))

from backend.esp32_bridge import DeviceOfflineError
from backend.log_store import LogStore
from backend import main as companion_main


def _png_bytes(width: int = 320, height: int = 120) -> bytes:
    image = Image.new("RGB", (width, height), (40, 160, 90))
    buf = io.BytesIO()
    image.save(buf, format="PNG")
    return buf.getvalue()


class CompanionApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        cls.log_path = Path(cls._tmp.name) / "transfer_logs.json"
        cls.store = LogStore(cls.log_path)

        cls._orig_get_logs = companion_main.log_store.get_logs
        cls._orig_clear_logs = companion_main.log_store.clear_logs
        cls._orig_stats = companion_main.log_store.get_connection_stats
        cls._orig_add_log = companion_main.log_store.add_log
        companion_main.log_store.get_logs = cls.store.get_logs
        companion_main.log_store.clear_logs = cls.store.clear_logs
        companion_main.log_store.get_connection_stats = cls.store.get_connection_stats
        companion_main.log_store.add_log = cls.store.add_log

        cls._orig_safe_get_info = companion_main.bridge.safe_get_info
        cls._orig_ble_get_info = companion_main.bridge.ble_get_info
        companion_main.bridge.safe_get_info = lambda: None
        companion_main.bridge.ble_get_info = AsyncMock(
            side_effect=DeviceOfflineError("ESP32 offline")
        )

        cls.client = TestClient(companion_main.app)

    @classmethod
    def tearDownClass(cls) -> None:
        companion_main.log_store.get_logs = cls._orig_get_logs
        companion_main.log_store.clear_logs = cls._orig_clear_logs
        companion_main.log_store.get_connection_stats = cls._orig_stats
        companion_main.log_store.add_log = cls._orig_add_log
        companion_main.bridge.safe_get_info = cls._orig_safe_get_info
        companion_main.bridge.ble_get_info = cls._orig_ble_get_info
        cls._tmp.cleanup()

    def setUp(self) -> None:
        companion_main._status_cache["ts"] = 0.0
        companion_main._status_cache["payload"] = None
        self.store.clear_logs()

    def test_device_status_returns_json_when_esp32_offline(self) -> None:
        response = self.client.get("/api/device/status")
        self.assertEqual(response.status_code, 200)
        self.assertIn("application/json", response.headers.get("content-type", ""))
        payload = response.json()
        self.assertIsInstance(payload, dict)
        self.assertFalse(payload.get("connected"))
        self.assertIn("screenW", payload)
        self.assertIn("screenH", payload)
        self.assertIn("playing", payload)
        self.assertIsInstance(payload["playing"], dict)
        self.assertIn("fsFree", payload)
        self.assertNotIn("Traceback", response.text)

    def test_staging_upload_preview_and_prepare_image(self) -> None:
        upload = self.client.post(
            "/api/staging/upload",
            data={"mode": "mix"},
            files={"visualFile": ("wide.png", _png_bytes(), "image/png")},
        )
        self.assertEqual(upload.status_code, 200, upload.text)
        staged = upload.json()
        job_id = staged.get("jobId")
        self.assertTrue(job_id)
        self.assertEqual(staged.get("mode"), "mix")
        self.assertTrue(staged.get("hasVisual"))
        self.assertEqual(staged.get("visualKind"), "image")
        self.assertEqual(staged.get("previewUrl"), f"/api/staging/{job_id}/preview")

        preview = self.client.get(f"/api/staging/{job_id}/preview")
        self.assertEqual(preview.status_code, 200)
        self.assertTrue(preview.headers.get("content-type", "").startswith("image/jpeg"))
        self.assertTrue(preview.content.startswith(b"\xff\xd8"))
        self.assertNotIn(b"\xff\xc2", preview.content)

        prepared = self.client.post(
            f"/api/staging/{job_id}/prepare",
            json={"fitMode": "crop", "panX": 0.0, "includeSound": False, "qualityPreset": "auto"},
        )
        self.assertEqual(prepared.status_code, 200, prepared.text)
        body = prepared.json()
        self.assertEqual(body.get("jobId"), job_id)
        self.assertTrue(body.get("fitsDevice"))
        screen = body.get("screenTarget")
        self.assertIsInstance(screen, dict)
        self.assertEqual(screen.get("kind"), "image")
        self.assertTrue(str(screen.get("name", "")).endswith(".jpg"))
        self.assertEqual(screen.get("width"), 128)
        self.assertEqual(screen.get("height"), 128)
        self.assertGreater(int(screen.get("bytes") or 0), 0)

    def test_logs_get_and_delete(self) -> None:
        self.store.add_log(
            title="wifi-clip",
            filename="clip.evav",
            size_bytes=4096,
            transport="wifi",
            status="success",
            kbps=88.0,
            duration_ms=45,
        )
        self.store.add_log(
            title="ble-clip",
            filename="clip.evav",
            size_bytes=4096,
            transport="ble",
            status="success",
            kbps=11.0,
            duration_ms=360,
        )

        listed = self.client.get("/api/logs")
        self.assertEqual(listed.status_code, 200, listed.text)
        payload = listed.json()
        self.assertIsInstance(payload.get("logs"), list)
        self.assertEqual(len(payload["logs"]), 2)
        self.assertIn("stats", payload)
        titles = {item.get("title") for item in payload["logs"]}
        self.assertEqual(titles, {"wifi-clip", "ble-clip"})

        wifi_only = self.client.get("/api/logs", params={"transport": "wifi"})
        self.assertEqual(wifi_only.status_code, 200)
        wifi_logs = wifi_only.json()["logs"]
        self.assertEqual(len(wifi_logs), 1)
        self.assertEqual(wifi_logs[0]["transport"], "wifi")

        deleted = self.client.delete("/api/logs")
        self.assertEqual(deleted.status_code, 200, deleted.text)
        self.assertTrue(deleted.json().get("ok"))

        emptied = self.client.get("/api/logs")
        self.assertEqual(emptied.status_code, 200)
        self.assertEqual(emptied.json().get("logs"), [])
        self.assertEqual(self.store.get_logs(), [])


if __name__ == "__main__":
    unittest.main()
