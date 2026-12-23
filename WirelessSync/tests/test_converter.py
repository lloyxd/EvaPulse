import io
import os
import tempfile
import unittest

from PIL import Image

from evapulse_sync.converter import convert_image_bytes, sanitize_stem


class TestMediaConverter(unittest.TestCase):
    def test_sanitize_stem_strips_special_chars_and_truncates(self):
        self.assertEqual(sanitize_stem("my cool clip (2026)!.mp4"), "my_cool_clip__2026")
        self.assertLessEqual(len(sanitize_stem("a" * 80 + ".mp4")), 36)
        self.assertEqual(sanitize_stem("!!!.png"), "media")

    def test_convert_image_produces_baseline_128x128_jpeg(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "wide_banner.png")
            Image.new("RGB", (320, 120), color=(40, 180, 220)).save(src)

            out_name, jpg_bytes = convert_image_bytes(src, width=128, height=128)
            self.assertEqual(out_name, "wide_banner.jpg")
            self.assertTrue(jpg_bytes.startswith(b"\xff\xd8"))
            self.assertTrue(jpg_bytes.endswith(b"\xff\xd9"))

            # Verify decoded dimensions and non-progressive baseline JPEG (SOF0 = 0xFFC0, no SOF2 = 0xFFC2)
            decoded = Image.open(io.BytesIO(jpg_bytes))
            self.assertEqual(decoded.size, (128, 128))
            self.assertNotIn(b"\xff\xc2", jpg_bytes)


if __name__ == "__main__":
    unittest.main()
