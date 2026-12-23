import unittest

import test_transfer


class TestCliParser(unittest.TestCase):
    def test_parse_ble_convert_flags(self):
        parser = test_transfer.build_parser()
        args = parser.parse_args([
            "--ble", "--ble-fast", "--ble-delay-ms", "2",
            "--convert", "--fps", "12", "--duration", "4", "--max-kb", "180",
            "--file", "clip.mp4",
        ])
        self.assertTrue(args.ble)
        self.assertTrue(args.ble_fast)
        self.assertEqual(args.ble_delay_ms, 2.0)
        self.assertTrue(args.convert)
        self.assertEqual(args.fps, 12)
        self.assertEqual(args.duration, 4.0)
        self.assertEqual(args.max_kb, 180)
        self.assertEqual(args.file, "clip.mp4")

    def test_parse_mode_and_inspect_flags(self):
        parser = test_transfer.build_parser()
        args = parser.parse_args(["--wifi", "--host", "evapulse.local", "--mode", "ble"])
        self.assertEqual(args.host, "evapulse.local")
        self.assertEqual(args.mode, "ble")

        args2 = parser.parse_args(["--inspect", "sample.evav"])
        self.assertEqual(args2.inspect, "sample.evav")


if __name__ == "__main__":
    unittest.main()
