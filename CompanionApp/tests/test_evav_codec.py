"""Unit tests for the .evav v1 packer, inspector, validator, and extractor."""

from __future__ import annotations

import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

COMPANION_DIR = Path(__file__).resolve().parents[1]
if str(COMPANION_DIR) not in sys.path:
    sys.path.insert(0, str(COMPANION_DIR))

from backend.evav_codec import (
    EVAV_HEADER_SIZE,
    EVAV_MAGIC,
    EVAV_VERSION,
    EvavInfo,
    extract_evav_frames,
    inspect_evav,
    pack_evav,
    validate_evav,
)


def _baseline_jpeg(color: tuple[int, int, int], size: tuple[int, int] = (16, 16)) -> bytes:
    buf = io.BytesIO()
    Image.new("RGB", size, color).save(
        buf,
        format="JPEG",
        quality=70,
        subsampling="4:2:0",
        progressive=False,
        optimize=False,
    )
    return buf.getvalue()


class EvavCodecTests(unittest.TestCase):
    def setUp(self) -> None:
        self.frames = [
            _baseline_jpeg((220, 40, 40)),
            _baseline_jpeg((40, 180, 60)),
            _baseline_jpeg((40, 80, 220)),
        ]
        self.packed = pack_evav(self.frames, width=128, height=128, fps=10)

    def test_pack_writes_evav_v1_header(self) -> None:
        magic, version, width, height, fps, count = struct.unpack_from("<4sHHHHI", self.packed, 0)
        self.assertEqual(magic, EVAV_MAGIC)
        self.assertEqual(magic, b"EVAV")
        self.assertEqual(version, EVAV_VERSION)
        self.assertEqual(version, 1)
        self.assertEqual(width, 128)
        self.assertEqual(height, 128)
        self.assertEqual(fps, 10)
        self.assertEqual(count, 3)
        self.assertEqual(EVAV_HEADER_SIZE, 16)

    def test_inspect_returns_metadata(self) -> None:
        info = inspect_evav(self.packed)
        self.assertIsInstance(info, EvavInfo)
        self.assertEqual(info.version, 1)
        self.assertEqual(info.width, 128)
        self.assertEqual(info.height, 128)
        self.assertEqual(info.fps, 10)
        self.assertEqual(info.frame_count, 3)
        self.assertEqual(info.total_bytes, len(self.packed))
        self.assertGreater(info.avg_frame_bytes, 0)
        self.assertEqual(info["frame_count"], 3)

    def test_validate_accepts_packed_container(self) -> None:
        self.assertTrue(validate_evav(self.packed))
        self.assertTrue(validate_evav(bytearray(self.packed)))
        self.assertTrue(validate_evav(memoryview(self.packed)))

    def test_extract_round_trips_jpeg_payloads(self) -> None:
        extracted = extract_evav_frames(self.packed)
        self.assertEqual(extracted, self.frames)
        for payload in extracted:
            self.assertTrue(payload.startswith(b"\xff\xd8"))
            self.assertTrue(payload.endswith(b"\xff\xd9"))
            self.assertNotIn(b"\xff\xc2", payload)

    def test_offset_table_is_monotonic_and_covers_file(self) -> None:
        count = 3
        table_end = EVAV_HEADER_SIZE + (count + 1) * 4
        offsets = struct.unpack_from(f"<{count + 1}I", self.packed, EVAV_HEADER_SIZE)
        self.assertEqual(offsets[0], table_end)
        self.assertEqual(offsets[-1], len(self.packed))
        for i in range(count):
            self.assertLess(offsets[i], offsets[i + 1])
            self.assertEqual(self.packed[offsets[i] : offsets[i + 1]], self.frames[i])

    def test_file_path_round_trip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clip.evav"
            path.write_bytes(self.packed)
            info = inspect_evav(path)
            self.assertEqual(info.frame_count, 3)
            self.assertTrue(validate_evav(str(path)))
            self.assertEqual(extract_evav_frames(path), self.frames)

    def test_reject_invalid_magic(self) -> None:
        corrupted = b"XXXX" + self.packed[4:]
        self.assertFalse(validate_evav(corrupted))
        with self.assertRaises(ValueError):
            inspect_evav(corrupted)
        with self.assertRaises(ValueError):
            extract_evav_frames(corrupted)

    def test_reject_truncated_payload(self) -> None:
        truncated = self.packed[:-8]
        self.assertFalse(validate_evav(truncated))
        with self.assertRaises(ValueError):
            inspect_evav(truncated)

    def test_reject_truncated_header(self) -> None:
        self.assertFalse(validate_evav(self.packed[:10]))
        with self.assertRaises(ValueError):
            inspect_evav(b"EVAV")

    def test_reject_truncated_offset_table(self) -> None:
        truncated = self.packed[: EVAV_HEADER_SIZE + 4]
        self.assertFalse(validate_evav(truncated))
        with self.assertRaises(ValueError):
            inspect_evav(truncated)

    def test_reject_empty_buffer(self) -> None:
        self.assertFalse(validate_evav(b""))
        with self.assertRaises(ValueError):
            inspect_evav(b"")
        with self.assertRaises(ValueError):
            extract_evav_frames(b"")

    def test_pack_rejects_empty_frame_list(self) -> None:
        with self.assertRaises(ValueError):
            pack_evav([], width=128, height=128, fps=10)

    def test_pack_rejects_empty_frame_payload(self) -> None:
        with self.assertRaises(ValueError):
            pack_evav([b""], width=128, height=128, fps=10)

    def test_pack_rejects_non_positive_dimensions(self) -> None:
        with self.assertRaises(ValueError):
            pack_evav(self.frames, width=0, height=128, fps=10)
        with self.assertRaises(ValueError):
            pack_evav(self.frames, width=128, height=-1, fps=10)
        with self.assertRaises(ValueError):
            pack_evav(self.frames, width=128, height=128, fps=0)

    def test_reject_zero_frame_count_header(self) -> None:
        header = struct.pack("<4sHHHHI", EVAV_MAGIC, EVAV_VERSION, 128, 128, 10, 0)
        self.assertFalse(validate_evav(header))
        with self.assertRaises(ValueError):
            inspect_evav(header)

    def test_reject_unsupported_version(self) -> None:
        corrupted = bytearray(self.packed)
        struct.pack_into("<H", corrupted, 4, 99)
        self.assertFalse(validate_evav(bytes(corrupted)))
        with self.assertRaises(ValueError):
            inspect_evav(bytes(corrupted))


if __name__ == "__main__":
    unittest.main()
