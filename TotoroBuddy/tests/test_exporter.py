#!/usr/bin/env python3
"""Unit tests for the LinkClick sprite exporter and RLE codec."""

from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path

import numpy as np

BUDDY_DIR = Path(__file__).resolve().parents[1]
TOOLS_DIR = BUDDY_DIR / "tools"
sys.path.insert(0, str(TOOLS_DIR))

from export_linkclick_sprites import (  # noqa: E402
    ANIM_SLOT_COUNT,
    decode_frame_rle,
    decode_row_rle,
    encode_frame_rle,
    encode_row_rle,
    rgb565_be_to_rgb888,
    rgb888_to_rgb565_be,
    tight_bbox,
)


class TestRgb565Be(unittest.TestCase):
    def test_primary_colors(self):
        self.assertEqual(rgb888_to_rgb565_be(255, 0, 0), 0x00F8)
        self.assertEqual(rgb888_to_rgb565_be(0, 255, 0), 0xE007)
        self.assertEqual(rgb888_to_rgb565_be(0, 0, 255), 0x1F00)
        self.assertEqual(rgb888_to_rgb565_be(0, 0, 0), 0x0000)
        self.assertEqual(rgb888_to_rgb565_be(255, 255, 255), 0xFFFF)

    def test_roundtrip_quantized_channels(self):
        r, g, b = rgb565_be_to_rgb888(rgb888_to_rgb565_be(0xA8, 0x54, 0x2C))
        self.assertEqual((r, g, b), (0xA8, 0x54, 0x28))

    def test_formula_matches_spec(self):
        r, g, b = 0x12, 0x34, 0x56
        c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        be = ((c >> 8) & 0xFF) | ((c & 0xFF) << 8)
        self.assertEqual(rgb888_to_rgb565_be(r, g, b), be)


class TestBboxTrim(unittest.TestCase):
    def test_empty_frame(self):
        indexed = np.zeros((8, 8), dtype=np.uint8)
        self.assertEqual(tight_bbox(indexed), (0, 0, 0, 0))
        blob, bbox = encode_frame_rle(indexed)
        self.assertEqual(bbox, (0, 0, 0, 0))
        self.assertEqual(blob, b"")

    def test_tight_opaque_box(self):
        indexed = np.zeros((10, 12), dtype=np.uint8)
        indexed[3:7, 4:9] = 5
        self.assertEqual(tight_bbox(indexed), (4, 3, 5, 4))
        blob, bbox = encode_frame_rle(indexed)
        self.assertEqual(bbox, (4, 3, 5, 4))
        decoded = decode_frame_rle(blob, 0, bbox[2], bbox[3], 0)
        np.testing.assert_array_equal(decoded, indexed[3:7, 4:9])


class TestRleRoundtrip(unittest.TestCase):
    def test_skip_solid_literal_and_trailing_omit(self):
        row = [0, 0, 1, 1, 1, 2, 3, 4, 0, 0, 5, 0, 0]
        encoded = encode_row_rle(row)
        self.assertEqual(encoded[-1], 0x00)
        # Trailing transparent pixels must be omitted: stream ends with color 5 then 0x00.
        self.assertEqual(encoded[-2], 5)
        decoded, nxt = decode_row_rle(encoded, 0, len(row))
        self.assertEqual(decoded, row)
        self.assertEqual(nxt, len(encoded))

    def test_full_transparent_row(self):
        row = [0, 0, 0, 0]
        encoded = encode_row_rle(row)
        self.assertEqual(encoded, b"\x00")
        decoded, _ = decode_row_rle(encoded, 0, 4)
        self.assertEqual(decoded, row)

    def test_long_runs_split_at_limits(self):
        row = [0] * 130 + [7] * 70 + [1, 2, 3] * 30
        encoded = encode_row_rle(row)
        decoded, _ = decode_row_rle(encoded, 0, len(row))
        self.assertEqual(decoded, row)

    def test_frame_roundtrip_randomish(self):
        rng = np.random.default_rng(1234)
        indexed = rng.integers(0, 12, size=(20, 18), dtype=np.uint8)
        indexed[indexed < 4] = 0
        blob, bbox = encode_frame_rle(indexed)
        if bbox[2] == 0:
            self.fail("expected a non-empty random frame")
        decoded = decode_frame_rle(blob, 0, bbox[2], bbox[3], 0)
        crop = indexed[bbox[1] : bbox[1] + bbox[3], bbox[0] : bbox[0] + bbox[2]]
        np.testing.assert_array_equal(decoded, crop)


class TestGeneratedHeader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.meta_path = BUDDY_DIR / "sprites_meta.h"
        cls.rle_path = BUDDY_DIR / "src" / "sprites.rle"
        cls.blob_s_path = BUDDY_DIR / "src" / "sprites_blob.S"

    def test_generated_files_exist(self):
        self.assertTrue(self.meta_path.is_file(), "sprites_meta.h missing; run the exporter")
        self.assertTrue(self.rle_path.is_file(), "sprites.rle missing; run the exporter")
        self.assertTrue(self.blob_s_path.is_file(), "sprites_blob.S missing; run the exporter")

    def test_header_sanity(self):
        text = self.meta_path.read_text(encoding="utf-8")
        self.assertIn('#include "app_types.h"', text)
        self.assertIn("namespace totoro", text)
        self.assertIn('extern "C"', text)
        self.assertIn("extern const uint8_t sprites_rle_blob[];", text)
        self.assertIn("SPRITES_TOTAL_BYTES", text)
        self.assertIn("SPRITES_TOTAL_FRAMES", text)
        self.assertIn("SPRITES_PALETTE_TOTAL", text)
        self.assertIn("sprites_palette[]", text)
        self.assertIn("sprites_chars[CHAR_COUNT]", text)
        self.assertIn("sprites_anims[CHAR_COUNT][ANIM_SLOT_COUNT]", text)
        self.assertIn("sprites_frames[SPRITES_TOTAL_FRAMES]", text)

        total_bytes = int(re.search(r"SPRITES_TOTAL_BYTES\s*=\s*(\d+)", text).group(1))
        total_frames = int(re.search(r"SPRITES_TOTAL_FRAMES\s*=\s*(\d+)", text).group(1))
        pal_total = int(re.search(r"SPRITES_PALETTE_TOTAL\s*=\s*(\d+)", text).group(1))
        blob = self.rle_path.read_bytes()
        self.assertEqual(len(blob), total_bytes)
        self.assertGreater(total_frames, 0)
        self.assertLess(total_bytes, 1600 * 1024)
        self.assertGreater(pal_total, 3)

        pal_body = re.search(r"sprites_palette\[[^\]]*\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
        palette = [int(tok, 0) for tok in re.findall(r"0x[0-9A-Fa-f]+", pal_body)]
        self.assertEqual(len(palette), pal_total)
        self.assertEqual(palette[0], 0x0000)

        char_body = re.search(r"sprites_chars\[CHAR_COUNT\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
        char_nums = [int(tok, 0) for tok in re.findall(r"\d+", char_body)]
        self.assertEqual(len(char_nums), 21)
        self.assertEqual(char_nums[0:2], [116, 116])
        self.assertEqual(char_nums[7:9], [88, 88])
        self.assertEqual(char_nums[14:16], [68, 68])
        for i in range(3):
            palette_len = char_nums[i * 7 + 5]
            self.assertGreaterEqual(palette_len, 2)
            self.assertLessEqual(palette_len, 255)

        anim_blocks = re.findall(
            r"\{([^{}]+)\}",
            re.search(
                r"sprites_anims\[CHAR_COUNT\]\[ANIM_SLOT_COUNT\]\s*=\s*\{(.*?)\n\};",
                text,
                re.S,
            ).group(1),
        )
        self.assertEqual(len(anim_blocks), 3 * ANIM_SLOT_COUNT)

        frame_blocks = re.findall(
            r"\{([^{}]+)\}",
            re.search(
                r"sprites_frames\[SPRITES_TOTAL_FRAMES\]\s*=\s*\{(.*?)\};",
                text,
                re.S,
            ).group(1),
        )
        self.assertEqual(len(frame_blocks), total_frames)

        # Decode every packed frame and ensure the blob is well-formed.
        frames = []
        for block in frame_blocks:
            nums = [int(tok, 0) for tok in re.findall(r"\d+", block)]
            frames.append(nums)
        for data_offset, row_table_off, _bx, _by, bw, bh in frames:
            decoded = decode_frame_rle(blob, data_offset, bw, bh, row_table_off)
            if bw and bh:
                self.assertEqual(decoded.shape, (bh, bw))

        blob_s = self.blob_s_path.read_text(encoding="utf-8")
        self.assertIn("SHA-256:", blob_s)
        self.assertIn(".incbin", blob_s)
        self.assertIn(".global sprites_rle_blob", blob_s)
        self.assertIn(".global sprites_rle_blob_end", blob_s)
        self.assertIn(".section .rodata", blob_s)
        self.assertIn(".balign 4", blob_s)
        self.assertIn("sprites.rle", blob_s.replace("\\", "/"))

    def test_big_totoro_dedupes_spin_hover(self):
        text = self.meta_path.read_text(encoding="utf-8")
        anim_section = re.search(
            r"sprites_anims\[CHAR_COUNT\]\[ANIM_SLOT_COUNT\]\s*=\s*\{(.*?)\n\};",
            text,
            re.S,
        ).group(1)
        char_blocks = re.findall(r"\{\s*((?:\{[^{}]+},\s*)+)\}", anim_section)
        self.assertGreaterEqual(len(char_blocks), 1)
        big_anims = re.findall(r"\{([^{}]+)\}", char_blocks[0])
        self.assertEqual(len(big_anims), ANIM_SLOT_COUNT)
        leaf = [int(tok, 0) for tok in re.findall(r"\d+", big_anims[20])]
        dizzy = [int(tok, 0) for tok in re.findall(r"\d+", big_anims[24])]
        self.assertEqual(leaf[0], dizzy[0])
        self.assertEqual(leaf[1], dizzy[1])


if __name__ == "__main__":
    unittest.main()
