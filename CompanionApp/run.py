"""One-command launcher for the EvaPulse companion FastAPI server."""

from __future__ import annotations

import argparse
import socket
import sys
from pathlib import Path

COMPANION_DIR = Path(__file__).resolve().parent
if str(COMPANION_DIR) not in sys.path:
    sys.path.insert(0, str(COMPANION_DIR))


def _lan_ip() -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(("8.8.8.8", 80))
        return sock.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        sock.close()


def main() -> None:
    parser = argparse.ArgumentParser(description="Start the EvaPulse companion server")
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8000, help="Bind port (default: 8000)")
    args = parser.parse_args()

    try:
        import uvicorn
    except ImportError as exc:
        raise SystemExit("uvicorn is required: pip install -r CompanionApp/backend/requirements.txt") from exc

    local_url = f"http://127.0.0.1:{args.port}"
    lan_url = f"http://{_lan_ip()}:{args.port}"
    print("EvaPulse companion server")
    print(f"  Local: {local_url}")
    print(f"  LAN:   {lan_url}")
    print("Open either URL from this PC or a phone on the same Wi-Fi.")

    uvicorn.run(
        "backend.main:app",
        host=args.host,
        port=args.port,
        reload=False,
        log_level="info",
    )


if __name__ == "__main__":
    main()
