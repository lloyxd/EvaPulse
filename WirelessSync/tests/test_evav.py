import struct
import unittest

from evapulse_sync.evav import inspect_evav, pack_evav, validate_evav


class TestEvavContainer(unittest.TestCase):
    def test_pack_and_inspect_valid_container(self):
        frames = [b"\xff\xd8frame0\xff\xd9", b"\xff\xd8frame1_longer\xff\xd9", b"\xff\xd8f2\xff\xd9"]
        blob = pack_evav(frames, width=128, height=128, fps=12)
        info = inspect_evav(blob)

        self.assertTrue(validate_evav(blob))
        self.assertEqual(info.version, 1)
        self.assertEqual(info.width, 128)
        self.assertEqual(info.height, 128)
        self.assertEqual(info.fps, 12)
        self.assertEqual(info.frame_count, 3)
        self.assertEqual(info.total_bytes, len(blob))

    def test_pack_rejects_empty_frames(self):
        with self.assertRaises(ValueError):
            pack_evav([], 128, 128, 12)

    def test_pack_rejects_non_positive_dims(self):
        with self.assertRaises(ValueError):
            pack_evav([b"abc"], 0, 128, 12)
        with self.assertRaises(ValueError):
            pack_evav([b"abc"], 128, 128, 0)

    def test_inspect_rejects_bad_magic(self):
        blob = b"NOPE" + b"\x00" * 32
        self.assertFalse(validate_evav(blob))
        with self.assertRaises(ValueError):
            inspect_evav(blob)

    def test_inspect_rejects_truncated_payload(self):
        blob = pack_evav([b"1234567890", b"abcdefghij"], 128, 128, 15)
        self.assertFalse(validate_evav(blob[:-2]))

    def test_inspect_rejects_wrong_version(self):
        bad = struct.pack("<4sHHHHI", b"EVAV", 99, 128, 128, 12, 1) + struct.pack("<II", 24, 28) + b"abcd"
        self.assertFalse(validate_evav(bad))


if __name__ == "__main__":
    unittest.main()
