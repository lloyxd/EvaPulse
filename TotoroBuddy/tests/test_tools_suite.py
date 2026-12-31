#!/usr/bin/env python3
"""Subprocess tests for TotoroBuddy sprite benchmark and memory analyzer."""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
BUDDY_DIR = REPO_ROOT / "TotoroBuddy"
BENCHMARK = BUDDY_DIR / "tools" / "benchmark_sprites.py"
ANALYZE = BUDDY_DIR / "tools" / "analyze_memory.py"


def run_tool(script: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(script)],
        cwd=str(REPO_ROOT),
        text=True,
        capture_output=True,
        timeout=60,
        check=False,
    )


class TestBenchmarkSprites(unittest.TestCase):
    def test_benchmark_reports_expected_pack_stats(self):
        self.assertTrue(BENCHMARK.is_file(), f"missing {BENCHMARK}")
        proc = run_tool(BENCHMARK)
        output = (proc.stdout or "") + (proc.stderr or "")
        self.assertEqual(proc.returncode, 0, output)
        self.assertIn("521", output)
        self.assertIn("frames=521", output)
        self.assertIn("604,627", output)
        self.assertIn("BOUNDS OK", output)
        self.assertIn("100% of 521 frame offsets", output)


class TestAnalyzeMemory(unittest.TestCase):
    def test_memory_budget_passes(self):
        self.assertTrue(ANALYZE.is_file(), f"missing {ANALYZE}")
        proc = run_tool(ANALYZE)
        output = (proc.stdout or "") + (proc.stderr or "")
        self.assertEqual(proc.returncode, 0, output)
        self.assertIn("frames=521", output)
        self.assertIn("bytes=604627", output)
        self.assertIn("RESULT: PASS", output)
        self.assertIn("flash and SRAM fit", output)


if __name__ == "__main__":
    unittest.main()
