#!/usr/bin/env python3
"""Unified host test runner for TotoroBuddy.

Compiles every C++ suite into a TemporaryDirectory so the repo never keeps
.exe artifacts, then prints a pass/fail table with the total assertion count.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import List, Optional, Sequence, Tuple


REPO_ROOT = Path(__file__).resolve().parents[2]
BUDDY_DIR = REPO_ROOT / "TotoroBuddy"
TESTS_DIR = BUDDY_DIR / "tests"

CXX_FLAGS = ["-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-I", "TotoroBuddy"]

CPP_SUITES = (
    "test_rle_codec.cpp",
    "test_rle_edge_cases.cpp",
    "test_prng_types.cpp",
    "test_motion_engine.cpp",
    "test_motion_profiles.cpp",
    "test_mpu_guard.cpp",
    "test_audio_synth.cpp",
    "test_audio_fx.cpp",
    "test_physics_director.cpp",
    "test_gfx_cli.cpp",
    "test_world_fx.cpp",
    "test_choreography.cpp",
    "test_e2e_simulation.cpp",
    "test_fuzz_cli.cpp",
    "test_stress_imu.cpp",
    "test_stress_physics.cpp",
    "test_stress_audio.cpp",
    "test_p2_audio_hardening.cpp",
    "test_p2_motion_cli.cpp",
    "test_p2_rle_guards.cpp",
    "test_soot_sprites.cpp",
)

PYTHON_UNITTEST_SUITES = (
    "test_exporter.py",
    "test_verify_hardware.py",
    "test_tools_suite.py",
)

PY_COMPILE_SCRIPTS = (
    "TotoroBuddy/tools/verify_hardware.py",
    "TotoroBuddy/tools/live_motion_dashboard.py",
    "TotoroBuddy/tools/sound_test_cli.py",
    "TotoroBuddy/tools/motion_calibrator.py",
    "TotoroBuddy/tools/fps_profiler.py",
    "TotoroBuddy/tools/export_scene_gallery.py",
    "TotoroBuddy/tools/benchmark_sprites.py",
    "TotoroBuddy/tools/analyze_memory.py",
)


@dataclass
class SuiteResult:
    name: str
    passed: bool
    checks: int
    detail: str = ""


def run_cmd(
    args: Sequence[str],
    cwd: Path,
    timeout: Optional[float] = None,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        list(args),
        cwd=str(cwd),
        text=True,
        capture_output=True,
        timeout=timeout,
        check=False,
    )


def parse_checks(output: str) -> int:
    patterns = (
        r"E2E_RESULT passed=(\d+) failed=(\d+) total=(\d+)",
        r"SUMMARY\s+pass=(\d+)\s+fail=(\d+)\s+total=(\d+)",
        r"Checks passed:\s*(\d+)\s+Checks failed:\s*(\d+)",
        r"RESULT cases=\d+ checks=(\d+) fails=(\d+)",
        r"test_rle_codec:\s*(\d+) passed,\s*(\d+) failed",
        r"passed:\s*(\d+)\s+failed:\s*(\d+)\s+total:\s*(\d+)",
        r"pass=(\d+)\s+fail=(\d+)",
        r"Ran (\d+) tests?",
    )
    for pat in patterns:
        match = re.search(pat, output, flags=re.IGNORECASE | re.MULTILINE)
        if not match:
            continue
        groups = [int(g) for g in match.groups()]
        if len(groups) == 3:
            return groups[2] if groups[2] else groups[0] + groups[1]
        if len(groups) == 2:
            return groups[0] + groups[1]
        return groups[0]
    return 0


def print_table(results: Sequence[SuiteResult]) -> None:
    name_w = max(len("Suite"), max((len(r.name) for r in results), default=5))
    status_w = 6
    checks_w = 8
    header = f"{'Suite':<{name_w}}  {'Status':<{status_w}}  {'Checks':>{checks_w}}"
    rule = "-" * len(header)
    print()
    print(header)
    print(rule)
    total_checks = 0
    all_pass = True
    for row in results:
        status = "PASS" if row.passed else "FAIL"
        print(f"{row.name:<{name_w}}  {status:<{status_w}}  {row.checks:>{checks_w}}")
        if row.detail and not row.passed:
            for line in row.detail.strip().splitlines()[-12:]:
                print(f"    {line}")
        total_checks += row.checks
        all_pass = all_pass and row.passed
    print(rule)
    overall = "PASS" if all_pass else "FAIL"
    print(f"{'TOTAL':<{name_w}}  {overall:<{status_w}}  {total_checks:>{checks_w}}")
    print()


def run_python_unittest(suite_name: str) -> SuiteResult:
    target = TESTS_DIR / suite_name
    if not target.is_file():
        return SuiteResult(suite_name, False, 0, f"missing {target}")
    proc = run_cmd(
        [sys.executable, "-m", "unittest", f"TotoroBuddy/tests/{suite_name}"],
        cwd=REPO_ROOT,
        timeout=180,
    )
    output = (proc.stdout or "") + (proc.stderr or "")
    checks = parse_checks(output)
    ok = proc.returncode == 0
    return SuiteResult(suite_name, ok, checks, "" if ok else output)


def run_py_compile(relative: str) -> SuiteResult:
    name = Path(relative).name
    target = REPO_ROOT / relative
    if not target.is_file():
        return SuiteResult(f"py_compile {name}", False, 0, f"missing {target}")
    proc = run_cmd(
        [sys.executable, "-m", "py_compile", relative],
        cwd=REPO_ROOT,
        timeout=30,
    )
    output = (proc.stdout or "") + (proc.stderr or "")
    ok = proc.returncode == 0
    return SuiteResult(
        f"py_compile {name}",
        ok,
        1 if ok else 0,
        "" if ok else output or "py_compile failed",
    )


def run_python_tool(name: str, relative: str, timeout: float) -> SuiteResult:
    target = REPO_ROOT / relative
    if not target.is_file():
        return SuiteResult(name, False, 0, f"missing {target}")
    proc = run_cmd(
        [sys.executable, str(target.relative_to(REPO_ROOT))],
        cwd=REPO_ROOT,
        timeout=timeout,
    )
    output = (proc.stdout or "") + (proc.stderr or "")
    checks = parse_checks(output)
    if checks == 0 and proc.returncode == 0:
        checks = 1
    ok = proc.returncode == 0
    return SuiteResult(name, ok, checks, "" if ok else output)


def compile_and_run_cpp(tmpdir: Path) -> List[SuiteResult]:
    results: List[SuiteResult] = []
    exe_suffix = ".exe" if os.name == "nt" else ""
    gxx = "g++"

    for src_name in CPP_SUITES:
        suite = src_name.replace(".cpp", "")
        src = TESTS_DIR / src_name
        exe = tmpdir / f"{suite}{exe_suffix}"
        if not src.is_file():
            results.append(SuiteResult(suite, False, 0, f"missing {src}"))
            continue

        compile_cmd = [gxx, *CXX_FLAGS, str(src.relative_to(REPO_ROOT)), "-o", str(exe)]
        compiled = run_cmd(compile_cmd, cwd=REPO_ROOT, timeout=120)
        if compiled.returncode != 0:
            detail = (compiled.stdout or "") + (compiled.stderr or "")
            results.append(SuiteResult(suite, False, 0, detail or "compile failed"))
            continue

        ran = run_cmd([str(exe)], cwd=REPO_ROOT, timeout=240)
        output = (ran.stdout or "") + (ran.stderr or "")
        checks = parse_checks(output)
        ok = ran.returncode == 0
        results.append(SuiteResult(suite, ok, checks, "" if ok else output))
        if ok:
            # Keep a short success breadcrumb for the E2E benchmark line.
            for line in output.splitlines():
                if line.startswith("BENCH ") or line.startswith("E2E_RESULT "):
                    print(line)
    return results


def leftover_exes() -> List[Path]:
    found: List[Path] = []
    if BUDDY_DIR.is_dir():
        found.extend(sorted(BUDDY_DIR.rglob("*.exe")))
        found.extend(sorted(BUDDY_DIR.rglob("test_*")))
    uniq: List[Path] = []
    seen = set()
    for path in found:
        if path.suffix.lower() not in {".exe", ".out"}:
            continue
        key = str(path.resolve())
        if key not in seen:
            seen.add(key)
            uniq.append(path)
    return uniq


def main() -> int:
    print("TotoroBuddy unified host test runner")
    print(f"repo: {REPO_ROOT}")

    results: List[SuiteResult] = []
    for suite_name in PYTHON_UNITTEST_SUITES:
        results.append(run_python_unittest(suite_name))
    for relative in PY_COMPILE_SCRIPTS:
        results.append(run_py_compile(relative))
    results.append(run_python_tool("benchmark_sprites.py", "TotoroBuddy/tools/benchmark_sprites.py", 60))
    results.append(run_python_tool("analyze_memory.py", "TotoroBuddy/tools/analyze_memory.py", 60))

    with tempfile.TemporaryDirectory(prefix="totoro_host_tests_") as tmp:
        results.extend(compile_and_run_cpp(Path(tmp)))

    leftovers = leftover_exes()
    if leftovers:
        detail = "leftover executables: " + ", ".join(str(p) for p in leftovers)
        results.append(SuiteResult("no_repo_exe_artifacts", False, 0, detail))
    else:
        results.append(SuiteResult("no_repo_exe_artifacts", True, 1))

    print_table(results)
    return 0 if all(r.passed for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
