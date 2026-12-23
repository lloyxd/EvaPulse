import unittest

from evapulse_sync.ble_client import (
    build_start_command,
    build_wifi_command,
    iter_chunks,
    parse_file_list_reply,
)


class TestBleClientHelpers(unittest.TestCase):
    def test_build_start_command(self):
        self.assertEqual(build_start_command("clip.evav", 157529), b"START:clip.evav:157529")

    def test_build_wifi_command_uses_tab_separator(self):
        self.assertEqual(build_wifi_command("MyNet", "p@ss:word"), b"WIFI:MyNet\tp@ss:word")

    def test_parse_file_list_reply(self):
        self.assertEqual(
            parse_file_list_reply("LIST:a.evav=12000,b.jpg=4096"),
            [("a.evav", 12000), ("b.jpg", 4096)],
        )
        self.assertEqual(parse_file_list_reply("LIST:"), [])
        with self.assertRaises(ValueError):
            parse_file_list_reply("ERR:BAD")

    def test_iter_chunks_preserves_all_bytes(self):
        payload = bytes(range(256)) * 4
        chunks = list(iter_chunks(payload, 240))
        self.assertEqual(len(chunks), 5)
        self.assertTrue(all(len(c) <= 240 for c in chunks))
        self.assertEqual(b"".join(chunks), payload)


if __name__ == "__main__":
    unittest.main()
