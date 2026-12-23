import math
import os
import struct
import tempfile
import unittest
import wave

from evapulse_sync.converter import convert_audio_bytes


class TestAudioConversion(unittest.TestCase):
    def test_convert_wav_to_mono_mp3_within_budget(self):
        with tempfile.TemporaryDirectory() as tmp:
            wav_path = os.path.join(tmp, "tone.wav")
            sample_rate = 44100
            n_samples = sample_rate  # 1 second 440 Hz sine wave
            with wave.open(wav_path, "wb") as wf:
                wf.setnchannels(2)
                wf.setsampwidth(2)
                wf.setframerate(sample_rate)
                frames = bytearray()
                for i in range(n_samples):
                    val = int(16000 * math.sin(2 * math.pi * 440 * i / sample_rate))
                    frames += struct.pack("<hh", val, val)
                wf.writeframes(bytes(frames))

            out_name, mp3_bytes, kbps = convert_audio_bytes(wav_path, max_kb=64, bitrate_kbps=64)
            self.assertEqual(out_name, "tone.mp3")
            self.assertGreater(len(mp3_bytes), 2000)
            self.assertLessEqual(len(mp3_bytes), 64 * 1024)
            self.assertGreaterEqual(kbps, 32)
            # MP3 frame sync (0xFF 0xFB / 0xFF 0xF3 / 0xFF 0xE0 mask)
            self.assertEqual(mp3_bytes[0], 0xFF)
            self.assertEqual(mp3_bytes[1] & 0xE0, 0xE0)


if __name__ == "__main__":
    unittest.main()
