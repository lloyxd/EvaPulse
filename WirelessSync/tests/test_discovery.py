import unittest

from evapulse_sync.discovery import discover_wifi_host


class TestDiscovery(unittest.TestCase):
    def test_returns_first_reachable_host(self):
        called = []

        def fake_probe(host):
            called.append(host)
            return host == "192.168.4.1"

        found = discover_wifi_host(("evapulse.local", "192.168.4.1"), probe_fn=fake_probe)
        self.assertEqual(found, "192.168.4.1")
        self.assertEqual(called, ["evapulse.local", "192.168.4.1"])

    def test_returns_none_when_unreachable(self):
        self.assertIsNone(discover_wifi_host(("a.local", "b.local"), probe_fn=lambda _: False))


if __name__ == "__main__":
    unittest.main()
