"""Network discovery helpers for locating an EvaPulse device on LAN or SoftAP."""

import socket

DEFAULT_CANDIDATE_HOSTS = ("evapulse.local", "192.168.4.1")


def probe_http_host(host: str, port: int = 80, timeout: float = 1.5) -> bool:
    """Return True if TCP connection to host:port succeeds within timeout."""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def discover_wifi_host(
    candidates: tuple[str, ...] = DEFAULT_CANDIDATE_HOSTS,
    probe_fn=probe_http_host,
) -> str | None:
    """Return the first reachable EvaPulse Wi-Fi host or None."""
    for host in candidates:
        if probe_fn(host):
            return host
    return None
