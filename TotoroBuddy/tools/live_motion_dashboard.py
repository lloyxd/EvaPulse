#!/usr/bin/env python3
"""Live TotoroBuddy motion dashboard.

Connects over pyserial, enables `imu stream 1`, and redraws a terminal view of
tilt, |a|, gyros, scene/gesture, and FPS. Exits cleanly after --seconds N or
Ctrl-C with no extra keypress.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import re
import sys
import time
from collections import deque
from dataclasses import dataclass, field
from typing import Deque, List, Optional, Sequence

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    serial = None  # type: ignore
    list_ports = None  # type: ignore


FIELD_RE = re.compile(
    r"(?P<key>\|a\||[A-Za-z_][A-Za-z0-9_]*)\s*=\s*"
    r"(?P<val>\"[^\"]*\"|'[^']*'|[-+]?(?:\d+(?:\.\d+)?)(?:[A-Za-z%]+)?|[A-Za-z0-9_./+-]+)"
)


@dataclass
class LiveState:
    fps: Optional[float] = None
    scene: str = "?"
    gesture: str = "NONE"
    online: Optional[int] = None
    addr: str = "?"
    who: str = "?"
    ax: float = 0.0
    ay: float = 0.0
    az: float = 1.0
    mag: float = 1.0
    gx: float = 0.0
    gy: float = 0.0
    gz: float = 0.0
    pitch: float = 0.0
    roll: float = 0.0
    tilt_x: float = 0.0
    tilt_y: float = 0.0
    temp: Optional[float] = None
    samples: int = 0
    last_line: str = ""
    log: Deque[str] = field(default_factory=lambda: deque(maxlen=8))


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Live TotoroBuddy IMU / scene dashboard")
    p.add_argument("--port", default="COM5", help="Serial port (default: COM5)")
    p.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    p.add_argument(
        "--seconds",
        type=float,
        default=None,
        metavar="N",
        help="Run for N seconds then exit (omit to run until Ctrl-C)",
    )
    p.add_argument(
        "--no-reset",
        action="store_true",
        help="Do not pulse DTR/RTS before streaming",
    )
    p.add_argument("--list-ports", action="store_true", help="Print serial ports and exit")
    return p.parse_args(argv)


def enable_windows_vt() -> None:
    if os.name != "nt":
        return
    try:
        import ctypes

        kernel32 = ctypes.windll.kernel32
        handle = kernel32.GetStdHandle(-11)
        mode = ctypes.c_uint()
        if kernel32.GetConsoleMode(handle, ctypes.byref(mode)):
            kernel32.SetConsoleMode(handle, mode.value | 0x0004)
    except Exception:
        pass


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


def send_line(ser: "serial.Serial", cmd: str) -> None:
    ser.write((cmd.strip() + "\n").encode("ascii", errors="ignore"))
    ser.flush()


def parse_number(token: str) -> Optional[float]:
    text = token.strip().strip("\"'")
    text = re.sub(r"[A-Za-z%]+$", "", text)
    if text.lower().startswith("0x"):
        try:
            return float(int(text, 16))
        except ValueError:
            return None
    try:
        return float(text)
    except ValueError:
        return None


def parse_kv_line(line: str) -> dict:
    out = {}
    for m in FIELD_RE.finditer(line):
        key = m.group("key")
        raw = m.group("val").strip("\"'")
        if key in ("addr", "who") and raw.lower().startswith("0x"):
            out[key] = raw
            continue
        num = parse_number(raw)
        out[key] = num if num is not None else raw
    return out


def apply_json(state: LiveState, payload: dict) -> None:
    if "fps" in payload:
        state.fps = float(payload["fps"])
    if "scene" in payload:
        state.scene = str(payload["scene"])
    if "gesture" in payload:
        state.gesture = str(payload["gesture"])
    if "imu" in payload:
        state.online = int(payload["imu"])
    if "addr" in payload:
        addr = payload["addr"]
        state.addr = f"0x{int(addr):02X}" if isinstance(addr, (int, float)) else str(addr)
    if "who" in payload:
        who = payload["who"]
        state.who = f"0x{int(who):02X}" if isinstance(who, (int, float)) else str(who)
    for src, dst in (
        ("ax", "ax"),
        ("ay", "ay"),
        ("az", "az"),
        ("a", "mag"),
        ("gx", "gx"),
        ("gy", "gy"),
        ("gz", "gz"),
        ("pitch", "pitch"),
        ("roll", "roll"),
        ("tx", "tilt_x"),
        ("ty", "tilt_y"),
        ("temp", "temp"),
    ):
        if src in payload:
            setattr(state, dst, float(payload[src]))
    state.samples += 1


def apply_text_line(state: LiveState, line: str) -> None:
    stripped = line.strip()
    if not stripped:
        return
    state.last_line = stripped
    if stripped.startswith("{") and stripped.endswith("}"):
        try:
            apply_json(state, json.loads(stripped))
            return
        except (ValueError, TypeError, KeyError):
            pass

    fields = parse_kv_line(stripped)
    upper = stripped.upper()
    interesting = False

    if upper.startswith("INFO") or "fps" in fields:
        if "fps" in fields and isinstance(fields["fps"], (int, float)):
            state.fps = float(fields["fps"])
            interesting = True
        if "scene" in fields:
            state.scene = str(fields["scene"])
            interesting = True
    if upper.startswith("IMU") or "ax" in fields or "|a|" in fields:
        interesting = True
        if "online" in fields and isinstance(fields["online"], (int, float)):
            state.online = int(fields["online"])
        if "addr" in fields:
            state.addr = str(fields["addr"])
        if "who" in fields:
            state.who = str(fields["who"])
        for key, attr in (
            ("ax", "ax"),
            ("ay", "ay"),
            ("az", "az"),
            ("|a|", "mag"),
            ("gx", "gx"),
            ("gy", "gy"),
            ("gz", "gz"),
            ("pitch", "pitch"),
            ("roll", "roll"),
            ("temp", "temp"),
        ):
            if key in fields and isinstance(fields[key], (int, float)):
                setattr(state, attr, float(fields[key]))
        if "gesture" in fields:
            state.gesture = str(fields["gesture"])
        tilt = re.search(r"tilt=\(\s*([-+]?\d+(?:\.\d+)?)\s*,\s*([-+]?\d+(?:\.\d+)?)\s*\)", stripped)
        if tilt:
            state.tilt_x = float(tilt.group(1))
            state.tilt_y = float(tilt.group(2))
        elif abs(state.az) + abs(state.ax) + abs(state.ay) > 1e-6:
            state.tilt_x = max(-1.0, min(1.0, state.ax))
            state.tilt_y = max(-1.0, min(1.0, -state.ay))
        if "|a|" not in fields:
            state.mag = math.sqrt(state.ax * state.ax + state.ay * state.ay + state.az * state.az)
        state.samples += 1

    if "gesture" in stripped.lower() or "scene" in stripped.lower() or upper.startswith("IMU"):
        interesting = True
    if interesting:
        state.log.appendleft(stripped[:96])


def bar(value: float, lo: float, hi: float, width: int, fill: str = "#", empty: str = "-") -> str:
    if hi <= lo:
        hi = lo + 1.0
    t = (value - lo) / (hi - lo)
    t = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
    n = int(round(t * width))
    return fill * n + empty * (width - n)


def horizon_bar(tilt_x: float, width: int = 31) -> str:
    mid = width // 2
    pos = int(round((max(-1.0, min(1.0, tilt_x)) + 1.0) * 0.5 * (width - 1)))
    cells = ["-"] * width
    cells[mid] = "|"
    cells[pos] = "O"
    return "[" + "".join(cells) + "]"


def signed_bar(value: float, limit: float, width: int = 21) -> str:
    mid = width // 2
    pos = int(round((max(-limit, min(limit, value)) / limit + 1.0) * 0.5 * (width - 1)))
    cells = ["-"] * width
    cells[mid] = "|"
    cells[pos] = "#"
    return "[" + "".join(cells) + "]"


def render(state: LiveState, port: str, elapsed: float, remain: Optional[float]) -> str:
    fps = f"{state.fps:.1f}" if state.fps is not None else "?"
    temp = f"{state.temp:.1f}C" if state.temp is not None else "?"
    online = "?" if state.online is None else str(state.online)
    remain_s = "until Ctrl-C" if remain is None else f"{max(0.0, remain):4.1f}s left"
    g_bar = bar(state.mag, 0.0, 2.5, 28, fill="=", empty=".")
    lines = [
        "TotoroBuddy live motion dashboard",
        f"port={port}  t={elapsed:5.1f}s  {remain_s}  samples={state.samples}",
        f"FPS {fps:>6}   scene={state.scene:<12}  gesture={state.gesture:<10}  IMU online={online} addr={state.addr} who={state.who}",
        "",
        f"tilt horizon  {horizon_bar(state.tilt_x)}  x={state.tilt_x:+.2f}  y={state.tilt_y:+.2f}",
        f"|a| G-meter   [{g_bar}]  {state.mag:5.3f} g    temp={temp}",
        f"accel         ax={state.ax:+6.3f}  ay={state.ay:+6.3f}  az={state.az:+6.3f}",
        f"gyro X        {signed_bar(state.gx, 250.0)}  {state.gx:+7.1f} dps",
        f"gyro Y        {signed_bar(state.gy, 250.0)}  {state.gy:+7.1f} dps",
        f"gyro Z        {signed_bar(state.gz, 250.0)}  {state.gz:+7.1f} dps",
        f"orient        pitch={state.pitch:+6.1f}  roll={state.roll:+6.1f}",
        "",
        "scene / gesture log",
    ]
    if state.log:
        lines.extend(f"  {row}" for row in state.log)
    else:
        lines.append("  (waiting for IMU / INFO / JSON telemetry)")
    lines.append("")
    lines.append("Ctrl-C exits cleanly; imu stream is turned off on the way out.")
    return "\n".join(lines)


def drain_lines(ser: "serial.Serial", buf: bytearray) -> List[str]:
    chunk = ser.read(512)
    lines: List[str] = []
    if chunk:
        buf.extend(chunk)
    while True:
        nl = buf.find(b"\n")
        if nl < 0:
            break
        raw = bytes(buf[:nl])
        del buf[: nl + 1]
        lines.append(raw.decode("utf-8", errors="replace").rstrip("\r"))
    return lines


def run_dashboard(args: argparse.Namespace) -> int:
    enable_windows_vt()
    ser = None
    buf = bytearray()
    state = LiveState()
    t0 = time.time()
    last_draw = 0.0
    last_info = 0.0
    try:
        print(f"Opening {args.port} @ {args.baud} baud...")
        ser = open_port(args.port, args.baud)
        if not args.no_reset:
            reset_board(ser)
            time.sleep(1.2)
        else:
            ser.reset_input_buffer()

        send_line(ser, "imu stream 1")
        send_line(ser, "info")
        sys.stdout.write("\033[2J\033[H")
        sys.stdout.flush()

        while True:
            now = time.time()
            elapsed = now - t0
            if args.seconds is not None and elapsed >= max(0.1, args.seconds):
                break
            if now - last_info >= 1.0:
                send_line(ser, "info")
                last_info = now
            for line in drain_lines(ser, buf):
                apply_text_line(state, line)
            if now - last_draw >= 0.08:
                remain = None if args.seconds is None else (args.seconds - elapsed)
                frame = render(state, args.port, elapsed, remain)
                sys.stdout.write("\033[H")
                sys.stdout.write(frame)
                sys.stdout.write("\033[J")
                sys.stdout.flush()
                last_draw = now
            time.sleep(0.01)
        return 0 if state.samples > 0 else 1
    except KeyboardInterrupt:
        return 0
    except Exception as exc:  # noqa: BLE001
        print(f"\nDashboard error: {exc}", file=sys.stderr)
        ports = list_serial_ports()
        if ports:
            print("Available ports:", file=sys.stderr)
            for row in ports:
                print(" ", row, file=sys.stderr)
        return 1
    finally:
        if ser is not None:
            try:
                send_line(ser, "imu stream 0")
                time.sleep(0.05)
            except Exception:
                pass
            try:
                ser.close()
            except Exception:
                pass
        sys.stdout.write("\n")
        sys.stdout.flush()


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
    return run_dashboard(args)


if __name__ == "__main__":
    sys.exit(main())
