#!/usr/bin/env python3
"""Guided MPU-6050/6500 calibration and orientation checker for TotoroBuddy.

Reads the live `imu` snapshot, optionally runs `cal`, applies sensitivity and
mount presets, persists with `save`, and can watch `MOTION gesture=...` events.
"""

from __future__ import annotations

import argparse
import math
import re
import sys
import time
from dataclasses import dataclass, field
from datetime import datetime
from typing import List, Optional, Sequence, Tuple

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

SENS_CHOICES = ("gentle", "normal", "hyper")
MOUNT_CHOICES = ("flat", "rot90", "rot180", "rot270", "vfront", "vback")
GYRO_NEAR_ZERO_DPS = 5.0
ACCEL_MIN_G = 0.90
ACCEL_MAX_G = 1.10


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


@dataclass
class ImuSnapshot:
    raw: str
    online: Optional[int] = None
    addr: Optional[str] = None
    who: Optional[str] = None
    err: Optional[int] = None
    mag: Optional[float] = None
    gx: Optional[float] = None
    gy: Optional[float] = None
    gz: Optional[float] = None
    temp: Optional[float] = None
    gesture: Optional[str] = None


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Calibrate and verify the TotoroBuddy MPU-6050/6500 over Serial."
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
        "--reset",
        action="store_true",
        help="Pulse DTR/RTS to reset the ESP32 before talking",
    )
    p.add_argument(
        "--calibrate",
        action="store_true",
        help="Run `cal` and verify post-cal gyro near 0 dps and |a| ~ 1.00g",
    )
    p.add_argument(
        "--sens",
        choices=SENS_CHOICES,
        default=None,
        help="Apply sensitivity preset: gentle | normal | hyper",
    )
    p.add_argument(
        "--mount",
        choices=MOUNT_CHOICES,
        default=None,
        help="Apply mount preset: flat | rot90 | rot180 | rot270 | vfront | vback",
    )
    p.add_argument(
        "--save",
        action="store_true",
        help="Persist volume/sensitivity/mount to NVS via `save`",
    )
    p.add_argument(
        "--watch",
        type=float,
        default=None,
        metavar="SEC",
        help="Log every MOTION gesture= line for SEC seconds",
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


def send_command(
    ser: "serial.Serial",
    log: SessionLog,
    cmd: str,
    timeout_s: float,
    settle_s: float = 0.12,
    flush_input: bool = True,
) -> List[str]:
    if flush_input:
        ser.reset_input_buffer()
    payload = (cmd.strip() + "\n").encode("ascii", errors="ignore")
    ser.write(payload)
    ser.flush()
    time.sleep(settle_s)
    return read_available(ser, log, timeout_s)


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


def parse_hex_field(text: str, names: Sequence[str]) -> Optional[str]:
    joined = "|".join(re.escape(n) for n in names)
    m = re.search(
        rf"(?:{joined})\s*[=: ]\s*(0x[0-9A-Fa-f]+|\d+)",
        text,
        flags=re.IGNORECASE,
    )
    if not m:
        m = re.search(r"\b(0x6[89]|0x7[0-3]|0x98)\b", text, flags=re.IGNORECASE)
        if not m:
            return None
        return m.group(1).lower()
    raw = m.group(1)
    if raw.lower().startswith("0x"):
        return raw.lower()
    try:
        return f"0x{int(raw):02X}"
    except ValueError:
        return raw


def accel_magnitude(text: str) -> Optional[float]:
    mag = parse_float_field(text, ("|a|", "mag", "accelMag", "accel_mag", "aMag"))
    if mag is not None:
        return mag
    ax = parse_float_field(text, ("ax", "ax_g", "accX"))
    ay = parse_float_field(text, ("ay", "ay_g", "accY"))
    az = parse_float_field(text, ("az", "az_g", "accZ"))
    if ax is None or ay is None or az is None:
        return None
    return math.sqrt(ax * ax + ay * ay + az * az)


def parse_imu_line(text: str) -> ImuSnapshot:
    snap = ImuSnapshot(raw=text)
    snap.online = parse_int_field(text, ("online",))
    snap.addr = parse_hex_field(text, ("addr",))
    snap.who = parse_hex_field(text, ("who", "WHO_AM_I", "whoami"))
    snap.err = parse_int_field(text, ("err", "errors", "errorCount"))
    snap.mag = accel_magnitude(text)
    snap.gx = parse_float_field(text, ("gx", "gx_dps", "gyroX"))
    snap.gy = parse_float_field(text, ("gy", "gy_dps", "gyroY"))
    snap.gz = parse_float_field(text, ("gz", "gz_dps", "gyroZ"))
    snap.temp = parse_float_field(text, ("temp", "temp_c", "temperature"))
    gm = re.search(r"gesture\s*=\s*([A-Za-z0-9_]+)", text, flags=re.IGNORECASE)
    if gm:
        snap.gesture = gm.group(1)
    return snap


def pick_imu_line(lines: Sequence[str]) -> Optional[str]:
    for line in reversed(lines):
        lower = line.lower()
        if lower.startswith("imu ") or "imu online=" in lower or "|a|=" in lower:
            return line
    blob = "\n".join(lines)
    if "addr=" in blob.lower() or "|a|=" in blob.lower():
        return blob
    return None


def print_snapshot(snap: ImuSnapshot) -> None:
    print(
        "IMU  "
        f"addr={snap.addr or '?'}  who={snap.who or '?'}  "
        f"|a|={snap.mag if snap.mag is not None else '?'}g  "
        f"temp={snap.temp if snap.temp is not None else '?'}C  "
        f"err={snap.err if snap.err is not None else '?'}  "
        f"gyro=({snap.gx},{snap.gy},{snap.gz})  "
        f"online={snap.online if snap.online is not None else '?'}"
    )
    if snap.raw:
        print(f"  {snap.raw}")


def check_live_imu(snap: ImuSnapshot) -> Tuple[bool, List[str]]:
    problems: List[str] = []
    if snap.online == 0:
        problems.append("IMU reports online=0")
    if not snap.addr:
        problems.append("I2C addr missing")
    elif snap.addr not in ("0x68", "0x69"):
        problems.append(f"unexpected addr {snap.addr} (want 0x68/0x69)")
    if not snap.who:
        problems.append("WHO_AM_I missing")
    if snap.mag is None:
        problems.append("|a| missing")
    elif snap.mag < 0.70 or snap.mag > 1.35:
        problems.append(f"|a|={snap.mag:.3f}g not near 1g (keep the board still)")
    if snap.temp is None:
        problems.append("temp missing")
    elif snap.temp < 5.0 or snap.temp > 80.0:
        problems.append(f"temp {snap.temp:.1f}C out of range")
    if snap.err is None:
        problems.append("err missing")
    elif snap.err > 0:
        problems.append(f"IMU err={snap.err}")
    return (len(problems) == 0), problems


def gyro_near_zero(snap: ImuSnapshot, limit: float = GYRO_NEAR_ZERO_DPS) -> bool:
    if snap.gx is None or snap.gy is None or snap.gz is None:
        return False
    return max(abs(snap.gx), abs(snap.gy), abs(snap.gz)) <= limit


def query_imu(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> Optional[ImuSnapshot]:
    lines = send_command(ser, log, "imu", timeout_s=timeout_s, settle_s=0.15)
    for line in lines:
        print(f"  {line}")
    raw = pick_imu_line(lines)
    if not raw:
        return None
    return parse_imu_line(raw)


def run_calibrate(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Calibrate (`cal`) ===")
    print("Keep the board still until `OK calibrated`.")
    ser.reset_input_buffer()
    lines = send_command(
        ser, log, "cal", timeout_s=max(timeout_s, 4.0), settle_s=0.2, flush_input=False
    )
    # Calibration is 120 samples with 5 ms gaps; keep reading until OK or fail.
    deadline = time.time() + max(timeout_s, 4.0)
    blob = "\n".join(lines).lower()
    while time.time() < deadline and "ok calibrated" not in blob and "calibrate failed" not in blob:
        more = read_available(ser, log, 0.25)
        lines.extend(more)
        blob = "\n".join(lines).lower()
    for line in lines:
        print(f"  {line}")
    if "calibrate failed" in blob:
        print("FAIL: firmware reported calibration failure")
        return False
    if "ok calibrated" not in blob and "[mpu] calibrated" not in blob:
        print("FAIL: no calibration acknowledgement")
        return False

    time.sleep(0.2)
    snap = query_imu(ser, log, timeout_s)
    if snap is None:
        print("FAIL: no post-cal `imu` snapshot")
        return False
    print_snapshot(snap)

    problems: List[str] = []
    if not gyro_near_zero(snap):
        problems.append(
            f"gyro not near 0 dps after cal "
            f"(gx={snap.gx}, gy={snap.gy}, gz={snap.gz}; limit {GYRO_NEAR_ZERO_DPS})"
        )
    if snap.mag is None:
        problems.append("post-cal |a| missing")
    elif snap.mag < ACCEL_MIN_G or snap.mag > ACCEL_MAX_G:
        problems.append(f"post-cal |a|={snap.mag:.3f}g not ~1.00g")
    if problems:
        for item in problems:
            print(f"FAIL: {item}")
        return False
    print(
        f"PASS: post-cal gyro near 0 dps and |a|={snap.mag:.3f}g"
        if snap.mag is not None
        else "PASS: post-cal gyro near 0 dps"
    )
    return True


def apply_named(
    ser: "serial.Serial",
    log: SessionLog,
    cmd: str,
    expect: str,
    timeout_s: float,
) -> bool:
    print(f"\n=== {cmd} ===")
    lines = send_command(ser, log, cmd, timeout_s=timeout_s, settle_s=0.15)
    for line in lines:
        print(f"  {line}")
    blob = "\n".join(lines).lower()
    if any(ln.lower().startswith("err ") for ln in lines):
        print(f"FAIL: firmware rejected `{cmd}`")
        return False
    if expect.lower() not in blob and "ok" not in blob:
        print(f"FAIL: no acknowledgement for `{cmd}`")
        return False
    print(f"PASS: {cmd}")
    return True


def run_save(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Persist NVS (`save`) ===")
    lines = send_command(ser, log, "save", timeout_s=timeout_s, settle_s=0.2)
    for line in lines:
        print(f"  {line}")
    blob = "\n".join(lines).lower()
    if "ok save=1" in blob:
        print("PASS: config saved to NVS")
        return True
    if "ok save=0" in blob:
        print("FAIL: firmware reported save=0")
        return False
    if any(ln.lower().startswith("err ") for ln in lines):
        print("FAIL: firmware rejected `save`")
        return False
    if "save" in blob:
        print("PASS: save acknowledged")
        return True
    print("FAIL: no `save` acknowledgement")
    return False


def run_watch(ser: "serial.Serial", log: SessionLog, seconds: float) -> bool:
    print(f"\n=== Gesture watch ({seconds:.1f}s) ===")
    print("Shake / tilt / tap the board. Logging MOTION gesture= lines.")
    ser.reset_input_buffer()
    deadline = time.time() + max(0.2, seconds)
    events = 0
    try:
        while time.time() < deadline:
            lines = read_available(ser, log, 0.2)
            crash = log.crashed()
            if crash:
                print(f"FAIL: crash marker `{crash}` during watch")
                return False
            for line in lines:
                if "MOTION gesture=" in line or line.lower().startswith("motion gesture="):
                    stamp = datetime.now().strftime("%H:%M:%S.%f")[:-3]
                    print(f"  [{stamp}] {line}")
                    events += 1
    except KeyboardInterrupt:
        print("Watch interrupted.")
    print(f"Logged {events} MOTION gesture event(s) in {seconds:.1f}s.")
    return True


def run_session(args: argparse.Namespace) -> int:
    log = SessionLog()
    ser = None
    ok = True
    try:
        print(f"Opening {args.port} @ {args.baud} baud...")
        ser = open_port(args.port, args.baud)
        if args.reset:
            print("Resetting ESP32 via DTR/RTS...")
            reset_board(ser)
            read_available(ser, log, 2.5)
        else:
            ser.reset_input_buffer()

        send_command(ser, log, "json 0", timeout_s=0.6)

        print("\n=== Live IMU readout ===")
        snap = query_imu(ser, log, args.timeout)
        if snap is None:
            print("FAIL: empty `imu` response")
            return 1
        print_snapshot(snap)
        live_ok, problems = check_live_imu(snap)
        if live_ok:
            print("PASS: live IMU fields look healthy")
        else:
            ok = False
            for item in problems:
                print(f"FAIL: {item}")

        if args.calibrate:
            if not run_calibrate(ser, log, args.timeout):
                ok = False
        if args.sens:
            if not apply_named(ser, log, f"sens {args.sens}", "ok sens=", args.timeout):
                ok = False
        if args.mount:
            if not apply_named(ser, log, f"mount {args.mount}", "ok mount=", args.timeout):
                ok = False
        if args.save:
            if not run_save(ser, log, args.timeout):
                ok = False
        if args.watch is not None:
            if not run_watch(ser, log, args.watch):
                ok = False

        crash = log.crashed()
        if crash:
            print(f"FAIL: crash marker `{crash}`")
            return 1
        return 0 if ok else 1
    except Exception as exc:  # noqa: BLE001
        print(f"FAIL: {exc}")
        ports = list_serial_ports()
        if ports:
            print("Available ports:")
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
    if args.watch is not None and args.watch <= 0:
        print("--watch requires a positive number of seconds")
        return 2
    return run_session(args)


if __name__ == "__main__":
    sys.exit(main())
