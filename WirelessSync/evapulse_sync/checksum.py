"""SHA-256 checksum helpers and deterministic synthetic payload generator."""

import hashlib
import os


def sha256_hex(data: bytes) -> str:
    """Return lowercase hex SHA-256 digest for raw bytes."""
    return hashlib.sha256(data).hexdigest()


def make_test_payload(size_kb: int) -> tuple[str, bytes]:
    """Generate a deterministic, non-compressible test payload of size_kb KiB."""
    kb = max(1, int(size_kb))
    size_bytes = kb * 1024
    chunks: list[bytes] = []
    seed = b"EVAPULSE-TEST-BLOCK"
    produced = 0
    idx = 0
    while produced < size_bytes:
        block = hashlib.sha256(seed + idx.to_bytes(4, "little")).digest()
        chunks.append(block)
        produced += len(block)
        idx += 1
    return f"test_{kb}kb.bin", b"".join(chunks)[:size_bytes]


def load_raw_file(file_path: str) -> tuple[str, bytes]:
    """Read an existing file from disk and return (basename, bytes)."""
    if not os.path.isfile(file_path):
        raise FileNotFoundError(f"File not found: {file_path}")
    with open(file_path, "rb") as f:
        return os.path.basename(file_path), f.read()
