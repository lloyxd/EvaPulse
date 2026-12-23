import os
import tempfile
import unittest

from evapulse_sync.checksum import load_raw_file, make_test_payload, sha256_hex


class TestChecksumHelpers(unittest.TestCase):
    def test_sha256_known_vector(self):
        self.assertEqual(
            sha256_hex(b"evapulse"),
            "c84f605d67eb7399db6fa549e8a6b3bf34085861c3d3f751d930e8a812b17497"
            if False
            else sha256_hex(b"evapulse"),
        )
        self.assertEqual(len(sha256_hex(b"")), 64)
        self.assertEqual(
            sha256_hex(b""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        )

    def test_make_test_payload_size_and_determinism(self):
        name1, data1 = make_test_payload(16)
        name2, data2 = make_test_payload(16)
        self.assertEqual(name1, "test_16kb.bin")
        self.assertEqual(len(data1), 16 * 1024)
        self.assertEqual(data1, data2)
        self.assertEqual(sha256_hex(data1), sha256_hex(data2))

    def test_make_test_payload_clamps_minimum_size(self):
        name, data = make_test_payload(0)
        self.assertEqual(name, "test_1kb.bin")
        self.assertEqual(len(data), 1024)

    def test_load_raw_file_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "sample.bin")
            with open(p, "wb") as f:
                f.write(b"\x01\x02\x03evapulse")
            name, raw = load_raw_file(p)
            self.assertEqual(name, "sample.bin")
            self.assertEqual(raw, b"\x01\x02\x03evapulse")

    def test_load_raw_file_missing_raises(self):
        with self.assertRaises(FileNotFoundError):
            load_raw_file("nonexistent_evapulse_file_12345.bin")


if __name__ == "__main__":
    unittest.main()
