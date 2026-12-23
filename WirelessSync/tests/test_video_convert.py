import os
import subprocess
import tempfile
import unittest

from evapulse_sync.converter import convert_video_bytes, find_ffmpeg
from evapulse_sync.evav import extract_evav_frames, inspect_evav


class TestVideoConversion(unittest.TestCase):
    def test_convert_synthetic_mp4_to_valid_evav(self):
        ffmpeg = find_ffmpeg()
        with tempfile.TemporaryDirectory() as tmp:
            mp4_path = os.path.join(tmp, "bars.mp4")
            cmd = [
                ffmpeg, "-y", "-hide_banner", "-loglevel", "error",
                "-f", "lavfi", "-i", "testsrc=duration=1:size=160x120:rate=10",
                "-pix_fmt", "yuv420p", mp4_path,
            ]
            subprocess.run(cmd, check=True)

            name, evav_bytes, nframes, quality = convert_video_bytes(
                mp4_path, width=128, height=128, fps=10, max_kb=120
            )
            self.assertEqual(name, "bars.evav")
            self.assertLessEqual(len(evav_bytes), 120 * 1024)
            self.assertGreaterEqual(nframes, 8)
            self.assertGreaterEqual(quality, 18)

            info = inspect_evav(evav_bytes)
            self.assertEqual((info.width, info.height, info.fps), (128, 128, 10))
            frames = extract_evav_frames(evav_bytes)
            self.assertEqual(len(frames), info.frame_count)
            self.assertTrue(all(f.startswith(b"\xff\xd8") and f.endswith(b"\xff\xd9") for f in frames))


if __name__ == "__main__":
    unittest.main()
