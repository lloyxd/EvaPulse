#!/usr/bin/env python3
"""Interactive MAX98357A loud-speaker verifier for TotoroBuddy.

Drives the Serial CLI (`sfx`, `melody`, `vol`, `eq`) so a bench operator can
hear the 0.5 W speaker, confirm the volume ladder without brownout, and compare
speaker EQ. Does not reset the board unless `--reset` is passed.
"""

from __future__ import annotations

import argparse
import sys
import time
from dataclasses import dataclass, field
from typing import List, Optional, Sequence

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
    "rst:0x1",
    "stack overflow",
    "assert failed",
    "panic",
    "backtrace:",
)

MELODIES = ("boot", "seed", "rain", "parade", "celebrate")
# Phrase body + ~1 s decay tail from music_box.h, plus a short gap.
MELODY_WAIT_S = {
    "boot": 4.6,
    "seed": 4.6,
    "rain": 6.0,
    "parade": 4.2,
    "celebrate": 4.0,
}
VOL_LADDER = (20, 40, 60, 80, 42)
EQ_SFX = ("roar", "bounce")
KNOWN_SFX = (
    "boot",
    "shake",
    "quake",
    "tap",
    "dtap",
    "tilt_l",
    "tilt_r",
    "flip",
    "spin",
    "freefall",
    "bounce",
    "ocarina",
    "dance",
    "roar",
    "chu",
    "chibi",
    "purr",
    "rain",
    "land",
    "all",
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


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Verify the TotoroBuddy MAX98357A loud-speaker over Serial."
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
        "--sweep",
        action="store_true",
        help="Run the full `sfx all` sweep and log every SFX_SWEEP line",
    )
    p.add_argument(
        "--melodies",
        action="store_true",
        help="Play boot, seed, rain, parade, and celebrate sequentially",
    )
    p.add_argument(
        "--vol-ladder",
        action="store_true",
        help="Step volume 20 -> 40 -> 60 -> 80 -> 42 and play the tap chime",
    )
    p.add_argument(
        "--eq-compare",
        action="store_true",
        help="Play roar and bounce with eq 0 vs eq 1",
    )
    p.add_argument(
        "--sfx",
        metavar="NAME",
        default=None,
        help="Play one named SFX (boot, tap, roar, bounce, ...)",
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


def print_lines(lines: Sequence[str], prefix: str = "  ") -> None:
    for line in lines:
        print(f"{prefix}{line}")


def fail_if_crash(log: SessionLog) -> Optional[str]:
    crash = log.crashed()
    if crash:
        print(f"FAIL: crash/brownout marker `{crash}`")
    return crash


def has_error(lines: Sequence[str]) -> bool:
    return any(ln.lower().startswith("err ") or "err unknown" in ln.lower() for ln in lines)


def run_sweep(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Speaker sweep (`sfx all`) ===")
    print("Listen for each cue on the 0.5 W speaker.")
    ser.reset_input_buffer()
    lines = send_command(ser, log, "sfx all", timeout_s=0.6, settle_s=0.15, flush_input=False)
    print_lines(lines)
    if has_error(lines):
        print("FAIL: firmware rejected `sfx all`")
        return False

    sweep_lines: List[str] = [ln for ln in lines if "SFX_SWEEP" in ln]
    deadline = time.time() + max(timeout_s, 12.0)
    complete = any("sfx sweep complete" in ln.lower() for ln in lines)
    while time.time() < deadline and not complete:
        more = read_available(ser, log, 0.25)
        for ln in more:
            print(f"  {ln}")
            if "SFX_SWEEP" in ln:
                sweep_lines.append(ln)
            if "sfx sweep complete" in ln.lower():
                complete = True
        if fail_if_crash(log):
            return False

    print(f"Logged {len(sweep_lines)} SFX_SWEEP line(s).")
    if not sweep_lines:
        print("FAIL: no SFX_SWEEP lines received")
        return False
    if not complete:
        print("FAIL: sweep did not report `OK sfx sweep complete`")
        return False
    print("PASS: full speaker sweep completed")
    return True


def run_melodies(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Ghibli music-box melodies ===")
    send_command(ser, log, "mute 0", timeout_s=min(timeout_s, 1.0))
    ok = True
    for name in MELODIES:
        wait_s = MELODY_WAIT_S[name]
        print(f"\nPlaying melody `{name}` (~{wait_s:.1f}s)...")
        lines = send_command(
            ser, log, f"melody {name}", timeout_s=min(timeout_s, 1.2), settle_s=0.15
        )
        print_lines(lines)
        if has_error(lines) or not any("melody" in ln.lower() or "ok" in ln.lower() for ln in lines):
            print(f"FAIL: melody `{name}` was not acknowledged")
            ok = False
        extra = read_available(ser, log, wait_s)
        print_lines(extra)
        if fail_if_crash(log):
            return False
        time.sleep(0.25)
    send_command(ser, log, "melody stop", timeout_s=0.8)
    if ok:
        print("PASS: all 5 music-box melodies played")
    return ok


def run_vol_ladder(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Volume ladder (tap chime, brownout watch) ===")
    print("USB-safe desk level is 42%. Listen for louder taps as volume rises.")
    send_command(ser, log, "mute 0", timeout_s=min(timeout_s, 1.0))
    ok = True
    for pct in VOL_LADDER:
        print(f"\nvol {pct}  -> tap chime")
        # Firmware `vol` already plays SFX_TAP_BOING; play `sfx tap` as well so
        # the operator always hears the named chime even if HUD audio is muted.
        vol_lines = send_command(ser, log, f"vol {pct}", timeout_s=min(timeout_s, 1.2), settle_s=0.2)
        print_lines(vol_lines)
        tap_lines = send_command(ser, log, "sfx tap", timeout_s=min(timeout_s, 1.2), settle_s=0.25)
        print_lines(tap_lines)
        extra = read_available(ser, log, 0.45)
        print_lines(extra)
        if fail_if_crash(log):
            print("FAIL: brownout or crash during volume ladder")
            return False
        if has_error(vol_lines) or has_error(tap_lines):
            print(f"FAIL: firmware rejected vol/tap at {pct}%")
            ok = False
        time.sleep(0.35)
    if ok:
        print("PASS: volume ladder finished with no brownout marker; restored 42%")
    return ok


def run_eq_compare(ser: "serial.Serial", log: SessionLog, timeout_s: float) -> bool:
    print("\n=== Speaker EQ compare (0.5 W) ===")
    print("Hear roar + bounce with eq 0 (flat) then eq 1 (speaker EQ).")
    send_command(ser, log, "mute 0", timeout_s=min(timeout_s, 1.0))
    ok = True
    for eq_on in (0, 1):
        print(f"\n-- eq {eq_on} --")
        eq_lines = send_command(ser, log, f"eq {eq_on}", timeout_s=min(timeout_s, 1.0))
        print_lines(eq_lines)
        if has_error(eq_lines):
            print(f"FAIL: firmware rejected `eq {eq_on}`")
            ok = False
        for name in EQ_SFX:
            print(f"sfx {name}")
            lines = send_command(
                ser, log, f"sfx {name}", timeout_s=min(timeout_s, 1.4), settle_s=0.2
            )
            print_lines(lines)
            extra = read_available(ser, log, 1.4)
            print_lines(extra)
            if fail_if_crash(log):
                return False
            if has_error(lines):
                print(f"FAIL: firmware rejected `sfx {name}`")
                ok = False
            time.sleep(0.3)
    send_command(ser, log, "eq 1", timeout_s=0.8)
    if ok:
        print("PASS: EQ compare played roar/bounce at eq 0 and eq 1")
    return ok


def run_single_sfx(ser: "serial.Serial", log: SessionLog, name: str, timeout_s: float) -> bool:
    key = name.strip().lower()
    print(f"\n=== Single SFX `{key}` ===")
    send_command(ser, log, "mute 0", timeout_s=min(timeout_s, 1.0))
    cmd = "sfx all" if key in ("all", "sweep") else f"sfx {key}"
    if key in ("all", "sweep"):
        return run_sweep(ser, log, timeout_s)
    lines = send_command(ser, log, cmd, timeout_s=max(timeout_s, 1.4), settle_s=0.2)
    print_lines(lines)
    extra = read_available(ser, log, 1.2)
    print_lines(extra)
    if fail_if_crash(log):
        return False
    if has_error(lines):
        print(f"FAIL: firmware rejected `{cmd}`")
        print("Known names:", ", ".join(KNOWN_SFX))
        return False
    if not lines:
        print("WARN: no Serial acknowledgement (listen for the speaker anyway)")
        return True
    print(f"PASS: played `{key}`")
    return True


def run_session(args: argparse.Namespace) -> int:
    log = SessionLog()
    ser = None
    results: List[bool] = []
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
        send_command(ser, log, "mute 0", timeout_s=0.6)

        if args.sweep:
            results.append(run_sweep(ser, log, args.timeout))
        if args.melodies:
            results.append(run_melodies(ser, log, args.timeout))
        if args.vol_ladder:
            results.append(run_vol_ladder(ser, log, args.timeout))
        if args.eq_compare:
            results.append(run_eq_compare(ser, log, args.timeout))
        if args.sfx:
            results.append(run_single_sfx(ser, log, args.sfx, args.timeout))

        crash = fail_if_crash(log)
        if crash:
            return 1
        if results and all(results):
            print("\nSpeaker checks passed. Keep USB volume near 42% after the ladder.")
            return 0
        print("\nOne or more speaker checks failed.")
        return 1
    except Exception as exc:  # noqa: BLE001 - hardware tool reports any open/IO failure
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
    if not any((args.sweep, args.melodies, args.vol_ladder, args.eq_compare, args.sfx)):
        print("Choose at least one of: --sweep --melodies --vol-ladder --eq-compare --sfx NAME")
        print("Run with --help for details.")
        return 2
    return run_session(args)


if __name__ == "__main__":
    sys.exit(main())
