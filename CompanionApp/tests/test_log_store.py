"""Unit tests for the persistent Wi-Fi / BLE transfer log store."""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

COMPANION_DIR = Path(__file__).resolve().parents[1]
if str(COMPANION_DIR) not in sys.path:
    sys.path.insert(0, str(COMPANION_DIR))

from backend.log_store import LogStore


class LogStoreTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.path = Path(self._tmp.name) / "nested" / "transfer_logs.json"
        self.store = LogStore(self.path)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_add_wifi_and_ble_logs(self) -> None:
        wifi = self.store.add_log(
            title="clip-wifi",
            filename="clip.evav",
            size_bytes=20480,
            transport="wifi",
            status="success",
            kbps=120.0,
            duration_ms=170,
        )
        ble = self.store.add_log(
            {
                "title": "clip-ble",
                "filename": "clip.evav",
                "sizeBytes": 10240,
                "transport": "BLE",
                "status": "ok",
                "kbps": 12.5,
                "durationMs": 820,
            }
        )
        self.assertEqual(wifi["transport"], "wifi")
        self.assertEqual(wifi["status"], "success")
        self.assertEqual(ble["transport"], "ble")
        self.assertEqual(ble["status"], "success")
        self.assertEqual(len(self.store.get_logs()), 2)

    def test_filter_logs_by_transport(self) -> None:
        self.store.add_log(title="a", transport="wifi", status="success", kbps=100.0)
        self.store.add_log(title="b", transport="ble", status="success", kbps=11.0)
        self.store.add_log(title="c", transport="Wi-Fi", status="failed", kbps=90.0)
        self.store.add_log(title="d", transport="bluetooth", status="success", kbps=10.0)

        wifi_logs = self.store.get_logs(transport="wifi")
        ble_logs = self.store.get_logs(transport="ble")
        self.assertEqual([item["title"] for item in wifi_logs], ["a", "c"])
        self.assertEqual([item["title"] for item in ble_logs], ["b", "d"])
        self.assertEqual(len(self.store.get_logs()), 4)

    def test_connection_stats_averages_successful_transfers(self) -> None:
        self.store.add_log(title="w1", transport="wifi", status="success", kbps=100.0)
        self.store.add_log(title="w2", transport="wifi", status="success", kbps=200.0)
        self.store.add_log(title="w-fail", transport="wifi", status="failed", kbps=999.0)
        self.store.add_log(title="b1", transport="ble", status="success", kbps=10.0)
        self.store.add_log(title="b2", transport="ble", status="success", kbps=14.0)
        self.store.add_log(title="b-fail", transport="ble", status="error", kbps=50.0)

        stats = self.store.get_connection_stats()
        self.assertAlmostEqual(stats["wifiAvgKbps"], 150.0)
        self.assertAlmostEqual(stats["bleAvgKbps"], 12.0)
        self.assertAlmostEqual(stats["wifi_avg_kbps"], 150.0)
        self.assertAlmostEqual(stats["ble_avg_kbps"], 12.0)
        self.assertEqual(stats["wifiSuccessCount"], 2)
        self.assertEqual(stats["bleSuccessCount"], 2)

    def test_stats_derive_kbps_from_size_and_duration(self) -> None:
        self.store.add_log(
            title="derived",
            transport="wifi",
            status="success",
            size_bytes=10240,
            duration_ms=1000,
        )
        stats = self.store.get_connection_stats()
        self.assertAlmostEqual(stats["wifiAvgKbps"], 10.0)
        self.assertEqual(stats["wifiSuccessCount"], 1)
        self.assertEqual(stats["bleSuccessCount"], 0)
        self.assertEqual(stats["bleAvgKbps"], 0.0)

    def test_persistence_across_instances(self) -> None:
        self.store.add_log(title="persist-wifi", transport="wifi", status="success", kbps=80.0)
        self.store.add_log(title="persist-ble", transport="ble", status="success", kbps=9.0)

        reloaded = LogStore(self.path)
        logs = reloaded.get_logs()
        self.assertEqual(len(logs), 2)
        self.assertEqual(logs[0]["title"], "persist-wifi")
        self.assertEqual(logs[1]["title"], "persist-ble")
        stats = reloaded.get_connection_stats()
        self.assertAlmostEqual(stats["wifiAvgKbps"], 80.0)
        self.assertAlmostEqual(stats["bleAvgKbps"], 9.0)

    def test_clear_logs(self) -> None:
        self.store.add_log(title="gone", transport="wifi", status="success", kbps=40.0)
        self.store.clear_logs()
        self.assertEqual(self.store.get_logs(), [])
        self.assertEqual(self.store.get_connection_stats()["wifiSuccessCount"], 0)

        reloaded = LogStore(self.path)
        self.assertEqual(reloaded.get_logs(), [])
        self.assertTrue(self.path.exists())


if __name__ == "__main__":
    unittest.main()
