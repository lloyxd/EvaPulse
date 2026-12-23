import unittest

from evapulse_sync.checksum import sha256_hex
from evapulse_sync.wifi_client import EvaPulseWifiClient, normalize_base_url


class FakeResponse:
    def __init__(self, status_code=200, json_data=None, content=b"", text=""):
        self.status_code = status_code
        self._json = json_data or {}
        self.content = content
        self.text = text

    def raise_for_status(self):
        if self.status_code >= 400:
            raise RuntimeError(f"HTTP {self.status_code}")

    def json(self):
        return self._json


class FakeSession:
    def __init__(self):
        self.storage = {}

    def get(self, url, params=None, timeout=None):
        if url.endswith("/api/info"):
            return FakeResponse(json_data={"chip": "ESP32", "ip": "192.168.1.44", "fs_free": 500000, "fs_total": 917504})
        if url.endswith("/api/files"):
            files = [{"name": k, "size": len(v)} for k, v in self.storage.items()]
            return FakeResponse(json_data={"files": files, "fs_free": 500000})
        if url.endswith("/api/download"):
            data = self.storage[params["name"]]
            return FakeResponse(content=data)
        return FakeResponse(404)

    def post(self, url, params=None, files=None, timeout=None):
        if url.endswith("/api/upload"):
            fname, data, _ = files["file"]
            self.storage[fname] = data
            return FakeResponse(
                json_data={
                    "ok": True,
                    "name": fname,
                    "size": len(data),
                    "kbps": 120.0,
                    "sha256": sha256_hex(data),
                }
            )
        if url.endswith("/api/mode"):
            return FakeResponse(json_data={"ok": True, "mode": params["m"]})
        if url.endswith("/api/play"):
            return FakeResponse(json_data={"ok": True, "playing": params["name"]})
        return FakeResponse(404)

    def delete(self, url, params=None, timeout=None):
        if params and params.get("all") == "1":
            self.storage.clear()
            return FakeResponse(json_data={"ok": True, "cleared": True})
        return FakeResponse(json_data={"ok": True})


class TestWifiClient(unittest.TestCase):
    def test_normalize_base_url(self):
        self.assertEqual(normalize_base_url("192.168.4.1"), "http://192.168.4.1")
        self.assertEqual(normalize_base_url("http://evapulse.local/"), "http://evapulse.local")
        self.assertEqual(normalize_base_url("https://demo.local/"), "https://demo.local")

    def test_upload_and_readback_sha256_pass(self):
        client = EvaPulseWifiClient("evapulse.local", session=FakeSession())
        res = client.upload_bytes("clip.evav", b"hello-evapulse-video", clear_first=True, verify_download=True)
        self.assertTrue(res["passed"])
        self.assertEqual(res["name"], "clip.evav")
        self.assertEqual(res["bytes"], 20)

    def test_list_play_and_mode(self):
        client = EvaPulseWifiClient("192.168.1.44", session=FakeSession())
        client.upload_bytes("a.evav", b"1234", verify_download=False)
        self.assertEqual(len(client.list_files()["files"]), 1)
        self.assertEqual(client.play_file("a.evav")["playing"], "a.evav")
        self.assertEqual(client.set_mode("ble")["mode"], "ble")


if __name__ == "__main__":
    unittest.main()
