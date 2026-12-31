#!/usr/bin/env python3
"""Live TotoroBuddy display smoothness profiler.

Samples `info` across dirty-strip modes (and optional 27 vs 40 MHz SPI),
prints a min/avg/max comparison table, then restores `spi 27` + `dirty 1`.
"""

from __future__ import annotations

import argparse
import re
import sys
import time
from dataclasses import dataclass, field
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
class InfoSample:
    fps: Optional[float] = None
    draw_ms: Optional[float] = None
    skipped: Optional[int] = None
    heap: Optional[int] = None
    spi: Optional[float] = None
    raw: str = ""


@dataclass
class ModeStats:
    name: str
    dirty: int
    spi_mhz: int
    samples: List[InfoSample] = field(default_factory=list)

    def series(self, attr: str) -> List[float]:
        out: List[float] = []
        for sample in self.samples:
            value = getattr(sample, attr)
            if value is not None:
                out.append(float(value))
        return out

    def min_avg_max(self, attr: str) -> Tuple[Optional[float], Optional[float], Optional[float]]:
        values = self.series(attr)
        if not values:
            return None, None, None
        return min(values), sum(values) / len(values), max(values)


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Profile TotoroBuddy ST7789V FPS / drawMs / skipped strips over Serial."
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
        "--samples",
        type=int,
        default=8,
        help="`info` samples collected per mode (default: 8)",
    )
    p.add_argument(
        "--settle",
        type=float,
        default=2.0,
        help="Seconds to wait after a mode change before sampling (default: 2.0)",
    )
    p.add_argument(
        "--interval",
        type=float,
        default=0.35,
        help="Seconds between `info` samples (default: 0.35)",
    )
    p.add_argument(
        "--test-40mhz",
        action="store_true",
        help="Also profile spi 27 vs spi 40 for dirty 0 and dirty 1",
    )
    p.add_argument(
        "--reset",
        action="store_true",
        help="Pulse DTR/RTS to reset the ESP32 before talking",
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
) -> List[str]:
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


def parse_info_line(text: str) -> InfoSample:
    sample = InfoSample(raw=text)
    sample.fps = parse_float_field(text, ("fps", "FPS"))
    sample.draw_ms = parse_float_field(text, ("drawMs", "draw_ms", "draw"))
    sample.skipped = parse_int_field(text, ("skippedStrips", "skipped_strips", "skip"))
    sample.heap = parse_int_field(text, ("freeHeap", "free_heap", "heap", "freeheap"))
    sample.spi = parse_float_field(text, ("spi", "spiMHz", "spi_mhz"))
    return sample


def pick_info_line(lines: Sequence[str]) -> Optional[str]:
    for line in reversed(lines):
        lower = line.lower()
        if lower.startswith("info ") or "fps=" in lower:
            return line
        if line.strip().startswith("{") and '"fps"' in lower:
            return line
    return None


def fmt_triplet(triple: Tuple[Optional[float], Optional[float], Optional[float]], digits: int) -> str:
    lo, avg, hi = triple
    if lo is None or avg is None or hi is None:
        return "n/a"
    if digits == 0:
        return f"{lo:.0f}/{avg:.0f}/{hi:.0f}"
    return f"{lo:.{digits}f}/{avg:.{digits}f}/{hi:.{digits}f}"


def print_table(rows: Sequence[ModeStats]) -> None:
    headers = (
        "mode",
        "n",
        "fps min/avg/max",
        "drawMs min/avg/max",
        "skip min/avg/max",
        "heap min/avg/max",
    )
    table: List[Tuple[str, ...]] = []
    for row in rows:
        table.append(
            (
                row.name,
                str(len(row.samples)),
                fmt_triplet(row.min_avg_max("fps"), 1),
                fmt_triplet(row.min_avg_max("draw_ms"), 1),
                fmt_triplet(row.min_avg_max("skipped"), 0),
                fmt_triplet(row.min_avg_max("heap"), 0),
            )
        )
    widths = [len(h) for h in headers]
    for rec in table:
        for i, cell in enumerate(rec):
            widths[i] = max(widths[i], len(cell))
    rule = "+-" + "-+-".join("-" * w for w in widths) + "-+"
    print(rule)
    print("| " + " | ".join(h.ljust(widths[i]) for i, h in enumerate(headers)) + " |")
    print(rule)
    for rec in table:
        print("| " + " | ".join(rec[i].ljust(widths[i]) for i in range(len(headers))) + " |")
    print(rule)


def restore_defaults(ser: "serial.Serial", log: SessionLog) -> None:
    print("Restoring defaults: spi 27, dirty 1")
    try:
        send_command(ser, log, "spi 27", timeout_s=1.0)
        send_command(ser, log, "dirty 1", timeout_s=1.0)
    except Exception as exc:  # noqa: BLE001
        print(f"WARN: could not restore defaults ({exc})")


def apply_mode(
    ser: "serial.Serial",
    log: SessionLog,
    dirty: int,
    spi_mhz: int,
    timeout_s: float,
) -> bool:
    spi_lines = send_command(ser, log, f"spi {spi_mhz}", timeout_s=timeout_s)
    dirty_lines = send_command(ser, log, f"dirty {dirty}", timeout_s=timeout_s)
    blob = "\n".join(spi_lines + dirty_lines).lower()
    if "err " in blob:
        print(f"FAIL: firmware rejected spi {spi_mhz} / dirty {dirty}")
        return False
    return True


def sample_mode(
    ser: "serial.Serial",
    log: SessionLog,
    stats: ModeStats,
    samples: int,
    timeout_s: float,
    settle_s: float,
    interval_s: float,
) -> bool:
    print(f"\n=== {stats.name} (dirty {stats.dirty}, spi {stats.spi_mhz}) ===")
    if not apply_mode(ser, log, stats.dirty, stats.spi_mhz, timeout_s):
        return False
    time.sleep(max(0.2, settle_s))
    for i in range(max(1, samples)):
        lines = send_command(ser, log, "info", timeout_s=timeout_s, settle_s=0.12)
        crash = log.crashed()
        if crash:
            print(f"FAIL: crash marker `{crash}`")
            return False
        raw = pick_info_line(lines)
        if not raw:
            print(f"  sample {i + 1}: empty `info` response")
            time.sleep(max(0.05, interval_s))
            continue
        parsed = parse_info_line(raw)
        stats.samples.append(parsed)
        print(
            f"  sample {i + 1}: fps={parsed.fps} drawMs={parsed.draw_ms} "
            f"skippedStrips={parsed.skipped} freeHeap={parsed.heap} spi={parsed.spi}"
        )
        time.sleep(max(0.05, interval_s))
    if not stats.samples:
        print(f"FAIL: no `info` samples for {stats.name}")
        return False
    if all(s.fps is None for s in stats.samples):
        print(f"FAIL: FPS missing from `info` in {stats.name}")
        return False
    return True


def planned_modes(test_40mhz: bool) -> List[ModeStats]:
    modes = [
        ModeStats("dirty0@27", dirty=0, spi_mhz=27),
        ModeStats("dirty1@27", dirty=1, spi_mhz=27),
    ]
    if test_40mhz:
        modes.extend(
            [
                ModeStats("dirty0@40", dirty=0, spi_mhz=40),
                ModeStats("dirty1@40", dirty=1, spi_mhz=40),
            ]
        )
    return modes


def run_session(args: argparse.Namespace) -> int:
    log = SessionLog()
    ser = None
    results: List[ModeStats] = []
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
        send_command(ser, log, "hud 1", timeout_s=0.6)

        for mode in planned_modes(args.test_40mhz):
            if not sample_mode(
                ser,
                log,
                mode,
                samples=args.samples,
                timeout_s=args.timeout,
                settle_s=args.settle,
                interval_s=args.interval,
            ):
                ok = False
            results.append(mode)

        print("\n=== FPS comparison ===")
        print_table(results)
        crash = log.crashed()
        if crash:
            print(f"FAIL: crash marker `{crash}`")
            return 1
        if not ok:
            print("One or more profiler modes failed.")
            return 1
        print("Profiler complete.")
        return 0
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
            restore_defaults(ser, log)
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
    if args.samples < 1:
        print("--samples must be >= 1")
        return 2
    return run_session(args)


if __name__ == "__main__":
    sys.exit(main())
