#!/usr/bin/env python3
"""Unit tests for TotoroBuddy verify_hardware.py parsers.

These tests never open a serial port and never touch COM5.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS_DIR))

import verify_hardware as vh  # noqa: E402


VALID_INFO = [
    "TotoroBuddy info",
    "screen 320x240",
    "fps=24.5",
    "freeHeap=81234",
    "frames=521",
    "spi=27.0",
]

VALID_IMU_68 = [
    "IMU online MPU-6050",
    "addr=0x68",
    "ax=0.02 ay=-0.01 az=0.99",
    "gx=0.4 gy=-0.2 gz=0.1",
    "temp=26.5C",
]


class TestParseArgs(unittest.TestCase):
    def test_defaults_do_not_open_a_port(self):
        args = vh.parse_args([])
        self.assertEqual(args.port, "COM5")
        self.assertEqual(args.baud, 115200)
        self.assertAlmostEqual(args.min_fps, 18.0)
        self.assertEqual(args.min_heap, 20000)
        self.assertFalse(args.list_ports)


class TestInfoParser(unittest.TestCase):
    def test_valid_info(self):
        result = vh.check_info(VALID_INFO, min_fps=18.0, min_heap=20000)
        self.assertTrue(result.passed, result.detail)
        self.assertIn("fps=24.5", result.detail)
        self.assertIn("frames=521", result.detail)

    def test_empty_info(self):
        result = vh.check_info([], min_fps=18.0, min_heap=20000)
        self.assertFalse(result.passed)
        self.assertIn("empty", result.detail.lower())

    def test_missing_frames(self):
        lines = [ln for ln in VALID_INFO if "frames=" not in ln]
        result = vh.check_info(lines, min_fps=18.0, min_heap=20000)
        self.assertFalse(result.passed)
        self.assertIn("sprite frame count missing", result.detail)

    def test_low_fps(self):
        lines = [ln.replace("fps=24.5", "fps=9.0") for ln in VALID_INFO]
        result = vh.check_info(lines, min_fps=18.0, min_heap=20000)
        self.assertFalse(result.passed)
        self.assertIn("FPS 9.0 < 18.0", result.detail)

    def test_low_heap(self):
        lines = [ln.replace("freeHeap=81234", "freeHeap=1024") for ln in VALID_INFO]
        result = vh.check_info(lines, min_fps=18.0, min_heap=20000)
        self.assertFalse(result.passed)
        self.assertIn("freeHeap 1024 < 20000", result.detail)


class TestImuParser(unittest.TestCase):
    def test_valid_imu_0x68(self):
        result = vh.check_imu(VALID_IMU_68)
        self.assertTrue(result.passed, result.detail)
        self.assertIn("0x68", result.detail)

    def test_valid_imu_0x69(self):
        lines = [ln.replace("0x68", "0x69") for ln in VALID_IMU_68]
        result = vh.check_imu(lines)
        self.assertTrue(result.passed, result.detail)
        self.assertIn("0x69", result.detail)

    def test_unknown_addr_0x70_is_rejected(self):
        lines = [ln.replace("0x68", "0x70") for ln in VALID_IMU_68]
        # Drop the MPU-6050 / online tokens so address matching is decisive.
        lines = [
            "imu sample",
            "addr=0x70",
            "ax=0.02 ay=-0.01 az=0.99",
            "gx=0.4 gy=-0.2 gz=0.1",
            "temp=26.5C",
        ]
        result = vh.check_imu(lines)
        self.assertFalse(result.passed)
        self.assertIn("0x68/0x69 missing", result.detail)

    def test_empty_imu(self):
        result = vh.check_imu(["", "  "])
        self.assertFalse(result.passed)
        self.assertIn("empty", result.detail.lower())

    def test_bad_temp_zero(self):
        lines = [ln.replace("temp=26.5C", "temp=0.0C") for ln in VALID_IMU_68]
        result = vh.check_imu(lines)
        self.assertFalse(result.passed)
        self.assertIn("temp 0.0C out of range", result.detail)

    def test_accel_from_axes_when_mag_missing(self):
        mag = vh.accel_magnitude("ax=0.0 ay=0.0 az=1.0")
        self.assertIsNotNone(mag)
        self.assertAlmostEqual(mag, 1.0, places=5)


class TestSessionLog(unittest.TestCase):
    def test_add_strips_newlines_and_skips_empty(self):
        log = vh.SessionLog()
        log.add("boot banner\r\n")
        log.add("")
        log.add("\n")
        log.add("ready")
        self.assertEqual(log.lines, ["boot banner", "ready"])
        self.assertEqual(log.joined(), "boot banner\nready")

    def test_clean_log_has_no_crash(self):
        log = vh.SessionLog()
        log.add("TotoroBuddy ready")
        log.add("fps=24")
        self.assertIsNone(log.crashed())

    def test_task_watchdog_marker(self):
        log = vh.SessionLog()
        log.add("E (1234) task_wdt: Task watchdog got triggered")
        self.assertEqual(log.crashed(), "task watchdog")

    def test_guru_meditation_marker(self):
        log = vh.SessionLog()
        log.add("Guru Meditation Error: Core 1 panic'ed")
        self.assertEqual(log.crashed(), "guru meditation")

    def test_markers_are_case_insensitive(self):
        log = vh.SessionLog()
        log.add("TASK WATCHDOG timeout")
        self.assertEqual(log.crashed(), "task watchdog")


class TestFieldParsers(unittest.TestCase):
    def test_parse_float_and_int_fields(self):
        text = "fps: 21.25 freeHeap=64000 frames 521"
        self.assertAlmostEqual(vh.parse_float_field(text, ("fps",)), 21.25)
        self.assertEqual(vh.parse_int_field(text, ("freeHeap", "heap")), 64000)
        self.assertEqual(vh.parse_int_field(text, ("frames",)), 521)
        self.assertIsNone(vh.parse_float_field(text, ("missing",)))

    def test_response_mentions(self):
        self.assertTrue(vh.response_mentions(["SFX boot playing"], ("boot", "sfx")))
        self.assertFalse(vh.response_mentions(["idle"], ("ocarina",)))


if __name__ == "__main__":
    unittest.main()
