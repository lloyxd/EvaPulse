"""USB Serial helper for querying status or switching modes on an attached ESP32."""

import time


def send_serial_command(port: str, command: str, baud: int = 115200, wait_s: float = 0.6) -> str:
    """Send a single line command over USB serial and collect the response."""
    try:
        import serial
    except ImportError as exc:
        raise RuntimeError("pyserial is required for serial control: pip install pyserial") from exc

    with serial.Serial(port, baud, timeout=0.1, dsrdtr=False, rtscts=False) as ser:
        ser.dtr = False
        ser.rts = False
        time.sleep(0.2)
        ser.read_all()
        ser.write((command.strip() + "\n").encode("utf-8"))
        time.sleep(wait_s)
        return ser.read_all().decode("utf-8", errors="replace")
