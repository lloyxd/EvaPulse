"""Unit tests for image framing, .evav video conversion, and mono MP3 encoding."""

from __future__ import annotations

import io
import math
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from PIL import Image

COMPANION_DIR = Path(__file__).resolve().parents[1]
if str(COMPANION_DIR) not in sys.path:
    sys.path.insert(0, str(COMPANION_DIR))

from backend.evav_codec import extract_evav_frames, inspect_evav, validate_evav
from backend.media_processor import (
    find_ffmpeg,
    process_audio_to_mp3,
    process_image,
    process_video_to_evav,
)


def _is_near_black(pixel: tuple[int, ...], threshold: int = 18) -> bool:
    return pixel[0] <= threshold and pixel[1] <= threshold and pixel[2] <= threshold


def _jpeg_sof_markers(data: bytes) -> set[int]:
    markers: set[int] = set()
    i = 0
    while i < len(data) - 1:
        if data[i] != 0xFF:
            i += 1
            continue
        marker = data[i + 1]
        if marker in {0x00, 0xFF}:
            i += 1
            continue
        if marker in {0xD8, 0xD9, 0x01} or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        if 0xC0 <= marker <= 0xCF and marker not in {0xC4, 0xC8, 0xCC}:
            markers.add(marker)
        if i + 3 >= len(data):
            break
        length = struct.unpack_from(">H", data, i + 2)[0]
        i += 2 + length
    return markers


def _assert_baseline_jpeg(test: unittest.TestCase, data: bytes, width: int, height: int) -> None:
    test.assertTrue(data.startswith(b"\xff\xd8"), "JPEG SOI marker missing")
    test.assertNotIn(b"\xff\xc2", data, "progressive JPEG SOF2 marker must not appear")
    sof = _jpeg_sof_markers(data)
    test.assertIn(0xC0, sof, "expected baseline SOF0 marker")
    test.assertNotIn(0xC2, sof, "progressive SOF2 is not allowed")
    with Image.open(io.BytesIO(data)) as img:
        test.assertEqual(img.format, "JPEG")
        test.assertEqual(img.size, (width, height))
        test.assertFalse(bool(img.info.get("progressive")))
        test.assertFalse(bool(img.info.get("progression")))


def _write_wide_png(path: Path) -> None:
    image = Image.new("RGB", (320, 120), (0, 0, 0))
    pixels = image.load()
    for y in range(120):
        for x in range(320):
            if x < 107:
                pixels[x, y] = (220, 30, 30)
            elif x < 214:
                pixels[x, y] = (30, 200, 40)
            else:
                pixels[x, y] = (30, 50, 220)
    image.save(path, format="PNG")


def _write_sine_wav(path: Path, duration_s: float = 1.0, sample_hz: int = 44100) -> None:
    nframes = int(duration_s * sample_hz)
    with wave.open(str(path), "w") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_hz)
        frames = bytearray()
        for i in range(nframes):
            sample = int(16000 * math.sin(2 * math.pi * 440 * i / sample_hz))
            frames += struct.pack("<h", sample)
        wav.writeframes(bytes(frames))


def _write_color_mp4(path: Path, duration_s: float = 1.0) -> None:
    cmd = [
        find_ffmpeg(),
        "-y",
        "-hide_banner",
        "-loglevel",
        "error",
        "-f",
        "lavfi",
        "-i",
        f"color=c=red:s=320x120:d={duration_s:g}:r=10",
        "-f",
        "lavfi",
        "-i",
        f"color=c=blue:s=320x120:d={duration_s:g}:r=10",
        "-filter_complex",
        "[0:v][1:v]hstack=inputs=2,scale=320:120",
        "-t",
        f"{duration_s:g}",
        "-pix_fmt",
        "yuv420p",
        "-c:v",
        "libx264",
        str(path),
    ]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0 or not path.is_file():
        fallback = [
            find_ffmpeg(),
            "-y",
            "-hide_banner",
            "-loglevel",
            "error",
            "-f",
            "lavfi",
            "-i",
            f"testsrc=size=320x120:rate=10:duration={duration_s:g}",
            "-pix_fmt",
            "yuv420p",
            "-c:v",
            "libx264",
            str(path),
        ]
        result = subprocess.run(fallback, capture_output=True, text=True)
        if result.returncode != 0 or not path.is_file():
            raise RuntimeError(f"ffmpeg could not create synthetic MP4: {result.stderr}")


def _mp3_is_mono(data: bytes) -> bool:
    i = 0
    if data.startswith(b"ID3"):
        size = (
            ((data[6] & 0x7F) << 21)
            | ((data[7] & 0x7F) << 14)
            | ((data[8] & 0x7F) << 7)
            | (data[9] & 0x7F)
        )
        i = 10 + size
    while i < len(data) - 4:
        if data[i] == 0xFF and (data[i + 1] & 0xE0) == 0xE0:
            version_bits = (data[i + 1] >> 3) & 0x03
            layer_bits = (data[i + 1] >> 1) & 0x03
            channel_mode = (data[i + 3] >> 6) & 0x03
            if version_bits != 1 and layer_bits != 0:
                return channel_mode == 0x03
        i += 1
    return False


class MediaProcessorTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        self.png_path = self.tmp / "wide.png"
        _write_wide_png(self.png_path)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def _process_image(self, fit_mode: str, pan_x: float = 0.0) -> tuple[bytes, Image.Image]:
        out_dir = self.tmp / f"img_{fit_mode}_{pan_x}"
        filename, dest, size_bytes = process_image(
            str(self.png_path),
            str(out_dir),
            width=128,
            height=128,
            fit_mode=fit_mode,
            pan_x=pan_x,
            quality=80,
        )
        self.assertTrue(filename.endswith(".jpg"))
        data = Path(dest).read_bytes()
        self.assertEqual(size_bytes, len(data))
        _assert_baseline_jpeg(self, data, 128, 128)
        return data, Image.open(io.BytesIO(data)).convert("RGB")

    def test_process_image_crop_pan_left_center_right(self) -> None:
        left_data, left_img = self._process_image("crop", pan_x=-1.0)
        center_data, center_img = self._process_image("crop", pan_x=0.0)
        right_data, right_img = self._process_image("crop", pan_x=1.0)

        for data in (left_data, center_data, right_data):
            _assert_baseline_jpeg(self, data, 128, 128)

        for img in (left_img, center_img, right_img):
            for xy in ((0, 0), (127, 0), (0, 127), (127, 127), (64, 64)):
                self.assertFalse(
                    _is_near_black(img.getpixel(xy)),
                    f"crop should fill edge-to-edge, got black at {xy}",
                )

        left_px = left_img.getpixel((8, 64))
        center_px = center_img.getpixel((64, 64))
        right_px = right_img.getpixel((120, 64))
        self.assertGreater(left_px[0], left_px[2], "pan_x=-1.0 should keep the red left band")
        self.assertGreater(center_px[1], center_px[0], "pan_x=0.0 should keep the green center band")
        self.assertGreater(right_px[2], right_px[0], "pan_x=1.0 should keep the blue right band")

        self.assertNotEqual(left_img.tobytes(), center_img.tobytes())
        self.assertNotEqual(center_img.tobytes(), right_img.tobytes())
        left_img.close()
        center_img.close()
        right_img.close()

    def test_process_image_letterbox_keeps_black_bars(self) -> None:
        data, img = self._process_image("letterbox")
        _assert_baseline_jpeg(self, data, 128, 128)

        for y in (0, 8, 20, 107, 119, 127):
            for x in (0, 64, 127):
                self.assertTrue(
                    _is_near_black(img.getpixel((x, y))),
                    f"letterbox should keep black bars at {(x, y)}, got {img.getpixel((x, y))}",
                )

        mid = img.getpixel((64, 64))
        self.assertFalse(_is_near_black(mid), "letterbox content band should not be black")
        img.close()

    def test_crop_fills_where_letterbox_pads(self) -> None:
        _, crop_img = self._process_image("crop", pan_x=0.0)
        _, box_img = self._process_image("letterbox")
        self.assertFalse(_is_near_black(crop_img.getpixel((64, 4))))
        self.assertTrue(_is_near_black(box_img.getpixel((64, 4))))
        crop_img.close()
        box_img.close()

    def test_process_video_to_evav_crop_and_letterbox(self) -> None:
        mp4_path = self.tmp / "clip.mp4"
        _write_color_mp4(mp4_path, duration_s=1.0)
        max_kb = 520

        for fit_mode in ("crop", "letterbox"):
            out_dir = self.tmp / f"video_{fit_mode}"
            filename, dest, size_bytes, fps, frame_count, quality = process_video_to_evav(
                str(mp4_path),
                str(out_dir),
                width=128,
                height=128,
                fit_mode=fit_mode,
                pan_x=0.0,
                trim_start=0.0,
                trim_end=None,
                quality_preset="auto",
                max_kb=max_kb,
            )
            packed = Path(dest).read_bytes()
            self.assertTrue(filename.endswith(".evav"))
            self.assertEqual(size_bytes, len(packed))
            self.assertLessEqual(size_bytes, max_kb * 1024)
            self.assertTrue(validate_evav(packed))
            info = inspect_evav(packed)
            self.assertEqual(info.width, 128)
            self.assertEqual(info.height, 128)
            self.assertEqual(info.frame_count, frame_count)
            self.assertEqual(info.fps, fps)
            self.assertGreater(frame_count, 0)
            self.assertGreaterEqual(quality, 18)
            frames = extract_evav_frames(packed)
            self.assertEqual(len(frames), frame_count)
            _assert_baseline_jpeg(self, frames[0], 128, 128)

            with Image.open(io.BytesIO(frames[0])).convert("RGB") as frame:
                if fit_mode == "letterbox":
                    self.assertTrue(_is_near_black(frame.getpixel((64, 2))))
                    self.assertTrue(_is_near_black(frame.getpixel((64, 125))))
                else:
                    self.assertFalse(_is_near_black(frame.getpixel((2, 2))))
                    self.assertFalse(_is_near_black(frame.getpixel((125, 125))))

    def test_process_audio_to_mp3_from_wav(self) -> None:
        wav_path = self.tmp / "tone.wav"
        _write_sine_wav(wav_path, duration_s=1.0)
        max_kb = 280
        filename, dest, size_bytes, bitrate_kbps, sample_hz = process_audio_to_mp3(
            str(wav_path),
            str(self.tmp / "audio"),
            trim_start=0.0,
            trim_end=None,
            quality_preset="auto",
            max_kb=max_kb,
        )
        data = Path(dest).read_bytes()
        self.assertTrue(filename.endswith(".mp3"))
        self.assertEqual(size_bytes, len(data))
        self.assertGreater(size_bytes, 0)
        self.assertLessEqual(size_bytes, max_kb * 1024)
        self.assertIn(bitrate_kbps, (64, 48, 32))
        self.assertIn(sample_hz, (44100, 22050))
        self.assertFalse(data.startswith(b"ID3"), "device MP3 should omit ID3v2 tags")
        self.assertTrue(_mp3_is_mono(data), "expected a mono MP3 frame header")


if __name__ == "__main__":
    unittest.main()
