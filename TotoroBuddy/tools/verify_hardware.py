#!/usr/bin/env python3
"""Live TotoroBuddy hardware verifier for ESP32 + ST7789V + MAX98357A + MPU-6050.

Connects over pyserial, resets the board (or listens for the boot banner), then
exercises display, IMU, and speaker through the Serial CLI. Exit 0 on pass.
"""

from __future__ import annotations

import argparse
import math
import re
import sys
import time
from dataclasses import dataclass, field
from typing import Iterable, List, Optional, Sequence, Tuple

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover - environment guard
    serial = None  # type: ignore
    list_ports = None  # type: ignore


CRASH_MARKERS = (
    "guru meditation",
    "abort()",
    "task watchdog",
    "watchdog got triggered",
    "brownout",
    "rst:0xc",
    "rst:0x8",
    "stack overflow",
    "assert failed",
    "panic",
    "backtrace:",
)

BANNER_MARKERS = (
    "totorobuddy",
    "totoro buddy",
    "evapulse",
    "eva pulse",
)

SFX_SPOT_CHECKS = ("boot", "shake", "bounce", "ocarina")
SCENE_CHECKS = (
    ("gesture hard", ("shake_hard", "earthquake", "quake", "gesture")),
    ("scene rain", ("umbrella_rain", "rain", "scene")),
    ("scene dance", ("seed_dance", "dance", "scene")),
    ("scene peekaboo", ("peekaboo", "peek", "scene")),
)


@dataclass
class CheckResult:
    name: str
    passed: bool
    detail: str


@dataclass
class SessionLog:
    lines: List[str] = field(default_factory=list)

    def add(self, line: str) -> None:
        text = line.rstrip("\r\n")
        if text:
            self.lines.append(text)

    def joined(self) -> str:
        return "\n".join(self.lines)

    def crashed(self) -> Optional[str]:
        blob = self.joined().lower()
        for marker in CRASH_MARKERS:
            if marker in blob:
                return marker
        return None


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Verify TotoroBuddy display, MPU-6050, and MAX98357A over Serial."
    )
    p.add_argument("--port", default="COM5", help="Serial port (default: COM5)")
    p.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    p.add_argument(
        "--timeout",
        type=float,
        default=2.0,
        help="Per-command Serial read timeout in seconds (default: 2.0)",
    )
    p.add_argument(
        "--boot-timeout",
        type=float,
        default=8.0,
        help="Seconds to wait for the boot banner (default: 8.0)",
    )
    p.add_argument(
        "--no-reset",
        action="store_true",
        help="Listen for the boot banner without toggling DTR/RTS",
    )
    p.add_argument(
        "--sweep",
        action="store_true",
        help="Play the full speaker sweep (`sfx all`) instead of the 4 spot checks",
    )
    p.add_argument(
        "--monitor",
        type=float,
        default=None,
        metavar="SECONDS",
        help="After checks (or alone with --monitor-only), stream live IMU for N seconds",
    )
    p.add_argument(
        "--monitor-only",
        action="store_true",
        help="Skip automated checks and only run --monitor",
    )
    p.add_argument(
        "--min-fps",
        type=float,
        default=18.0,
        help="Minimum healthy FPS reported by `info` (default: 18)",
    )
    p.add_argument(
        "--min-heap",
        type=int,
        default=20000,
        help="Minimum free heap in bytes (default: 20000)",
    )
    p.add_argument(
        "--list-ports",
        action="store_true",
        help="Print available serial ports and exit",
    )
    return p.parse_args(argv)


def list_serial_ports() -> List[str]:
    if list_ports is None:
        return []
    return [f"{p.device:8}  {p.description}" for p in list_ports.comports()]


def open_port(port: str, baud: int) -> "serial.Serial":
    if serial is None:
        raise RuntimeError("pyserial is not installed. Run: python -m pip install pyserial")
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.05
    ser.write_timeout = 1.0
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def reset_board(ser: "serial.Serial") -> None:
    """ESP32 auto-reset: pulse EN via RTS while keeping GPIO0 released."""
    ser.dtr = False
    ser.rts = True
    time.sleep(0.12)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.05)
    ser.reset_input_buffer()


def read_available(ser: "serial.Serial", log: SessionLog, window_s: float) -> List[str]:
    deadline = time.time() + window_s
    collected: List[str] = []
    buf = bytearray()
    while time.time() < deadline:
        chunk = ser.read(256)
        if chunk:
            buf.extend(chunk)
            while True:
                nl = buf.find(b"\n")
                if nl < 0:
                    break
                raw = bytes(buf[:nl])
                del buf[: nl + 1]
                line = raw.decode("utf-8", errors="replace")
                log.add(line)
                collected.append(line.rstrip("\r"))
            continue
        time.sleep(0.01)
    if buf:
        line = bytes(buf).decode("utf-8", errors="replace")
        log.add(line)
        collected.append(line.rstrip("\r"))
    return collected


def wait_for_banner(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> Tuple[bool, str]:
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        lines = read_available(ser, log, 0.25)
        blob = "\n".join(lines).lower() + "\n" + log.joined().lower()
        crash = log.crashed()
        if crash:
            return False, f"crash during boot ({crash})"
        for marker in BANNER_MARKERS:
            if marker in blob:
                return True, marker
        if lines:
            # Firmware is talking; keep collecting until timeout.
            continue
    blob = log.joined().lower()
    for marker in BANNER_MARKERS:
        if marker in blob:
            return True, marker
    if log.lines:
        return True, "serial activity without named banner"
    return False, "no boot banner or serial output"


def send_command(
    ser: "serial.Serial",
    log: SessionLog,
    cmd: str,
    timeout_s: float,
    settle_s: float = 0.15,
) -> List[str]:
    ser.reset_input_buffer()
    payload = (cmd.strip() + "\n").encode("ascii", errors="ignore")
    ser.write(payload)
    ser.flush()
    time.sleep(settle_s)
    return read_available(ser, log, timeout_s)


def first_match(text: str, patterns: Iterable[str]) -> Optional[re.Match]:
    for pat in patterns:
        m = re.search(pat, text, flags=re.IGNORECASE)
        if m:
            return m
    return None


def parse_float_field(text: str, names: Sequence[str]) -> Optional[float]:
    joined = "|".join(re.escape(n) for n in names)
    m = re.search(
        rf"(?:{joined})\s*[=: ]\s*([-+]?\d+(?:\.\d+)?)",
        text,
        flags=re.IGNORECASE,
    )
    if not m:
        return None
    try:
        return float(m.group(1))
    except ValueError:
        return None


def parse_int_field(text: str, names: Sequence[str]) -> Optional[int]:
    value = parse_float_field(text, names)
    if value is None:
        return None
    return int(value)


def check_info(lines: Sequence[str], min_fps: float, min_heap: int) -> CheckResult:
    text = "\n".join(lines)
    if not text.strip():
        return CheckResult("info / display", False, "empty `info` response")

    fps = parse_float_field(text, ("fps", "FPS"))
    heap = parse_int_field(text, ("freeHeap", "free_heap", "heap", "freeheap"))
    frames = parse_int_field(text, ("frames", "spriteFrames", "sprite_frames", "SPRITES_TOTAL_FRAMES"))
    spi = parse_float_field(text, ("spi", "spiMHz", "spi_mhz", "clock"))

    res_ok = bool(
        re.search(r"320\s*[x×]\s*240", text, flags=re.IGNORECASE)
        or re.search(r"240\s*[x×]\s*320", text, flags=re.IGNORECASE)
        or (
            parse_int_field(text, ("screenW", "width", "w")) in (320, 240)
            and parse_int_field(text, ("screenH", "height", "h")) in (320, 240)
        )
    )

    problems: List[str] = []
    if fps is None:
        problems.append("FPS missing")
    elif fps < min_fps:
        problems.append(f"FPS {fps:.1f} < {min_fps:.1f}")
    if heap is None:
        problems.append("freeHeap missing")
    elif heap < min_heap:
        problems.append(f"freeHeap {heap} < {min_heap}")
    if not res_ok:
        problems.append("display resolution 320x240/240x320 missing")
    if frames is None:
        problems.append("sprite frame count missing")
    elif frames <= 0:
        problems.append(f"sprite frames={frames}")
    if spi is None:
        problems.append("SPI clock missing")
    elif spi < 1.0:
        problems.append(f"SPI clock {spi} MHz too low")

    detail_bits = [
        f"fps={fps if fps is not None else '?'}",
        f"heap={heap if heap is not None else '?'}",
        f"frames={frames if frames is not None else '?'}",
        f"spi={spi if spi is not None else '?'}MHz",
        "res=ok" if res_ok else "res=?",
    ]
    if problems:
        return CheckResult("info / display", False, "; ".join(problems) + " | " + ", ".join(detail_bits))
    return CheckResult("info / display", True, ", ".join(detail_bits))


def accel_magnitude(text: str) -> Optional[float]:
    mag = parse_float_field(text, ("mag", "accelMag", "accel_mag", "|a|", "total_accel_g", "aMag"))
    if mag is not None:
        return mag
    ax = parse_float_field(text, ("ax", "ax_g", "accX"))
    ay = parse_float_field(text, ("ay", "ay_g", "accY"))
    az = parse_float_field(text, ("az", "az_g", "accZ"))
    if ax is None or ay is None or az is None:
        return None
    return math.sqrt(ax * ax + ay * ay + az * az)


def check_imu(lines: Sequence[str]) -> CheckResult:
    text = "\n".join(lines)
    if not text.strip():
        return CheckResult("imu / MPU-6050", False, "empty `imu` response")

    lower = text.lower()
    online = (
        re.search(r"online\s*[=: ]\s*(1|true|yes)", lower) is not None
        or "imu online" in lower
        or "mpu-6050" in lower
        or "mpu6050" in lower
        or re.search(r"\b0x6[89]\b", lower) is not None
    )
    addr_match = re.search(r"0x6[89]", lower)
    who_ok = addr_match is not None or re.search(r"\baddr\s*[=: ]\s*(104|105|0x6[89])\b", lower)

    mag = accel_magnitude(text)
    gx = parse_float_field(text, ("gx", "gx_dps", "gyroX"))
    gy = parse_float_field(text, ("gy", "gy_dps", "gyroY"))
    gz = parse_float_field(text, ("gz", "gz_dps", "gyroZ"))
    temp = parse_float_field(text, ("temp", "temp_c", "temperature"))

    problems: List[str] = []
    if not online:
        problems.append("IMU not reported online")
    if not who_ok:
        problems.append("I2C address 0x68/0x69 missing")
    if mag is None:
        problems.append("accel magnitude missing")
    elif mag < 0.70 or mag > 1.35:
        problems.append(f"accel |a|={mag:.3f}g not near 1g (board should sit still)")
    if gx is None or gy is None or gz is None:
        problems.append("gyro XYZ missing")
    if temp is None:
        problems.append("temperature missing")
    elif temp < 5.0 or temp > 80.0:
        problems.append(f"temp {temp:.1f}C out of range")

    detail = (
        f"addr={addr_match.group(0) if addr_match else '?'} "
        f"|a|={mag if mag is not None else '?'}g "
        f"gyro=({gx},{gy},{gz}) temp={temp}"
    )
    if problems:
        return CheckResult("imu / MPU-6050", False, "; ".join(problems) + " | " + detail)
    return CheckResult("imu / MPU-6050", True, detail)


def response_mentions(lines: Sequence[str], needles: Sequence[str]) -> bool:
    blob = "\n".join(lines).lower()
    return any(n.lower() in blob for n in needles)


def check_sfx(ser: "serial.Serial", log: SessionLog, name: str, timeout_s: float) -> CheckResult:
    lines = send_command(ser, log, f"sfx {name}", timeout_s=timeout_s, settle_s=0.25)
    crash = log.crashed()
    if crash:
        return CheckResult(f"sfx {name}", False, f"crash marker `{crash}`")
    needles = (name, "sfx", "play", "audio", "speaker")
    if not lines:
        return CheckResult(f"sfx {name}", False, "no Serial acknowledgement (listen for the speaker anyway)")
    if response_mentions(lines, needles) or not any("err" in ln.lower() for ln in lines):
        snippet = lines[-1][:80]
        return CheckResult(f"sfx {name}", True, snippet)
    return CheckResult(f"sfx {name}", False, "firmware rejected command: " + lines[-1][:80])


def check_transition(
    ser: "serial.Serial",
    log: SessionLog,
    cmd: str,
    needles: Sequence[str],
    timeout_s: float,
) -> CheckResult:
    lines = send_command(ser, log, cmd, timeout_s=timeout_s, settle_s=0.2)
    crash = log.crashed()
    if crash:
        return CheckResult(cmd, False, f"crash marker `{crash}`")
    if not lines:
        return CheckResult(cmd, False, "no Serial log after command")
    blob = "\n".join(lines).lower()
    if any(n.lower() in blob for n in needles) or "sfx" in blob or "scene" in blob or "gesture" in blob:
        return CheckResult(cmd, True, lines[-1][:90])
    if any("err" in ln.lower() for ln in lines):
        return CheckResult(cmd, False, lines[-1][:90])
    return CheckResult(cmd, True, "acked: " + lines[-1][:90])


def print_table(results: Sequence[CheckResult]) -> None:
    name_w = max(18, max(len(r.name) for r in results))
    detail_w = max(24, min(78, max(len(r.detail) for r in results)))
    rule = f"+-{'-' * name_w}-+-{'-' * 6}-+-{'-' * detail_w}-+"
    print(rule)
    print(f"| {'Check':<{name_w}} | {'Result':<6} | {'Detail':<{detail_w}} |")
    print(rule)
    for r in results:
        status = "PASS" if r.passed else "FAIL"
        detail = r.detail if len(r.detail) <= detail_w else r.detail[: detail_w - 3] + "..."
        print(f"| {r.name:<{name_w}} | {status:<6} | {detail:<{detail_w}} |")
    print(rule)
    passed = sum(1 for r in results if r.passed)
    print(f"{passed}/{len(results)} checks passed")


def run_monitor(ser: "serial.Serial", log: SessionLog, seconds: float) -> CheckResult:
    print(f"\nLive IMU monitor for {seconds:.1f}s — shake / tilt the board now.")
    send_command(ser, log, "imu stream 1", timeout_s=1.0, settle_s=0.1)
    deadline = time.time() + max(0.5, seconds)
    samples = 0
    last_print = 0.0
    try:
        while time.time() < deadline:
            lines = read_available(ser, log, 0.2)
            crash = log.crashed()
            if crash:
                send_command(ser, log, "imu stream 0", timeout_s=0.6)
                return CheckResult("imu monitor", False, f"crash marker `{crash}`")
            now = time.time()
            for line in lines:
                mag = accel_magnitude(line)
                interesting = mag is not None or "gesture" in line.lower() or "imu" in line.lower()
                if interesting:
                    samples += 1
                    if now - last_print >= 0.12:
                        print(f"  {line}")
                        last_print = now
    finally:
        send_command(ser, log, "imu stream 0", timeout_s=0.8)
    if samples == 0:
        return CheckResult("imu monitor", False, "no live IMU/gesture lines received")
    return CheckResult("imu monitor", True, f"{samples} live samples in {seconds:.1f}s")


def run_verify(args: argparse.Namespace) -> int:
    results: List[CheckResult] = []
    log = SessionLog()
    ser = None
    try:
        print(f"Opening {args.port} @ {args.baud} baud...")
        ser = open_port(args.port, args.baud)
        results.append(CheckResult("serial open", True, args.port))

        if not args.no_reset:
            print("Resetting ESP32 via DTR/RTS...")
            reset_board(ser)
        else:
            ser.reset_input_buffer()

        ok, detail = wait_for_banner(ser, log, args.boot_timeout)
        results.append(CheckResult("boot banner", ok, detail))
        if not ok:
            print_table(results)
            return 1

        if args.monitor_only:
            if args.monitor is None:
                print("--monitor-only requires --monitor <seconds>")
                return 2
            mon = run_monitor(ser, log, args.monitor)
            results.append(mon)
            print_table(results)
            return 0 if mon.passed else 1

        info_lines = send_command(ser, log, "info", timeout_s=args.timeout)
        results.append(check_info(info_lines, args.min_fps, args.min_heap))

        imu_lines = send_command(ser, log, "imu", timeout_s=args.timeout)
        results.append(check_imu(imu_lines))

        send_command(ser, log, "vol 42", timeout_s=1.0)
        send_command(ser, log, "mute 0", timeout_s=1.0)

        if args.sweep:
            print("Playing full speaker sweep (`sfx all`)...")
            results.append(check_sfx(ser, log, "all", timeout_s=max(args.timeout, 8.0)))
        else:
            print("Playing speaker spot-checks: boot, shake, bounce, ocarina")
            for name in SFX_SPOT_CHECKS:
                results.append(check_sfx(ser, log, name, timeout_s=max(args.timeout, 1.6)))
                time.sleep(0.35)

        print("Triggering gesture/scene transitions...")
        for cmd, needles in SCENE_CHECKS:
            results.append(check_transition(ser, log, cmd, needles, timeout_s=max(args.timeout, 1.8)))
            time.sleep(0.25)

        info_after = send_command(ser, log, "info", timeout_s=args.timeout)
        post = check_info(info_after, args.min_fps, args.min_heap)
        post.name = "post-stress info"
        results.append(post)

        crash = log.crashed()
        results.append(
            CheckResult(
                "crash/watchdog",
                crash is None,
                "clean Serial log" if crash is None else f"saw `{crash}`",
            )
        )

        if args.monitor is not None:
            results.append(run_monitor(ser, log, args.monitor))

        print()
        print_table(results)
        failed = [r for r in results if not r.passed]
        if failed:
            print("\nFailed checks:")
            for r in failed:
                print(f"  - {r.name}: {r.detail}")
            return 1
        print("\nAll three peripherals verified: ST7789V display, MPU-6050 IMU, MAX98357A speaker.")
        return 0
    except Exception as exc:  # noqa: BLE001 - hardware tool reports any open/IO failure
        results.append(CheckResult("serial session", False, str(exc)))
        print_table(results)
        ports = list_serial_ports()
        if ports:
            print("\nAvailable ports:")
            for row in ports:
                print(" ", row)
        return 1
    finally:
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    if args.list_ports:
        rows = list_serial_ports()
        if not rows:
            print("No serial ports found (or pyserial missing).")
            return 1
        print("Serial ports:")
        for row in rows:
            print(" ", row)
        return 0
    if args.monitor_only and args.monitor is None:
        print("--monitor-only requires --monitor <seconds>")
        return 2
    return run_verify(args)


if __name__ == "__main__":
    sys.exit(main())
