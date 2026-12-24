"""Self-contained EvaPulse MJPEG container (.evav) packer, inspector, and extractor.

Binary layout (little-endian), matching WirelessSync/evav_format.h:

    0..3    char[4]   magic "EVAV"
    4..5    uint16    version (1)
    6..7    uint16    width
    8..9    uint16    height
    10..11  uint16    fps
    12..15  uint32    frame_count
    16..    uint32[N+1] absolute file offsets (offsets[N] == file size)
    then    concatenated baseline JPEG payloads
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import struct

EVAV_MAGIC = b"EVAV"
EVAV_VERSION = 1
EVAV_HEADER_SIZE = 16
_HEADER_STRUCT = struct.Struct("<4sHHHHI")


@dataclass(frozen=True)
class EvavInfo:
    version: int
    width: int
    height: int
    fps: int
    frame_count: int
    total_bytes: int
    avg_frame_bytes: float

    def __getitem__(self, key: str):
        return getattr(self, key)


def _as_bytes(data: bytes | bytearray | memoryview | str | Path) -> bytes:
    if isinstance(data, (str, Path)):
        return Path(data).read_bytes()
    return bytes(data)


def pack_evav(frames: list[bytes], width: int, height: int, fps: int) -> bytes:
    """Pack baseline JPEG frames into an .evav v1 container."""
    if not frames:
        raise ValueError("Cannot pack empty frame list into EVAV")
    if width <= 0 or height <= 0 or fps <= 0:
        raise ValueError("width, height, and fps must be positive")
    if width > 0xFFFF or height > 0xFFFF or fps > 0xFFFF:
        raise ValueError("width, height, and fps must fit in uint16")

    count = len(frames)
    data_start = EVAV_HEADER_SIZE + (count + 1) * 4
    offsets: list[int] = []
    cursor = data_start
    payloads: list[bytes] = []
    for frame in frames:
        payload = bytes(frame)
        if not payload:
            raise ValueError("EVAV frames must be non-empty JPEG payloads")
        offsets.append(cursor)
        payloads.append(payload)
        cursor += len(payload)
    offsets.append(cursor)

    header = _HEADER_STRUCT.pack(EVAV_MAGIC, EVAV_VERSION, width, height, fps, count)
    table = struct.pack(f"<{len(offsets)}I", *offsets)
    return header + table + b"".join(payloads)


def inspect_evav(data: bytes | bytearray | memoryview | str | Path) -> EvavInfo:
    """Parse and validate an .evav buffer or file path, returning metadata."""
    blob = _as_bytes(data)
    if len(blob) < EVAV_HEADER_SIZE:
        raise ValueError("EVAV data shorter than 16-byte header")

    magic, version, width, height, fps, count = _HEADER_STRUCT.unpack_from(blob, 0)
    if magic != EVAV_MAGIC:
        raise ValueError(f"Invalid EVAV magic: {magic!r}")
    if version != EVAV_VERSION:
        raise ValueError(f"Unsupported EVAV version: {version}")
    if count == 0:
        raise ValueError("EVAV has zero frames")
    if width == 0 or height == 0 or fps == 0:
        raise ValueError("EVAV width, height, and fps must be positive")

    table_end = EVAV_HEADER_SIZE + (count + 1) * 4
    if len(blob) < table_end:
        raise ValueError("EVAV truncated inside frame offset table")

    offsets = struct.unpack_from(f"<{count + 1}I", blob, EVAV_HEADER_SIZE)
    if offsets[0] != table_end:
        raise ValueError(f"First frame offset {offsets[0]} != table_end {table_end}")
    if offsets[-1] != len(blob):
        raise ValueError(f"Final frame offset {offsets[-1]} != file size {len(blob)}")

    for i in range(count):
        start, end = offsets[i], offsets[i + 1]
        if end <= start:
            raise ValueError(f"Non-monotonic offset at frame {i}: {start} -> {end}")
        if end > len(blob):
            raise ValueError(f"Frame {i} extends past end of EVAV data")

    payload_bytes = offsets[-1] - offsets[0]
    return EvavInfo(
        version=version,
        width=width,
        height=height,
        fps=fps,
        frame_count=count,
        total_bytes=len(blob),
        avg_frame_bytes=payload_bytes / count,
    )


def validate_evav(data: bytes | bytearray | memoryview | str | Path) -> bool:
    """Return True if data is a structurally valid .evav container."""
    try:
        inspect_evav(data)
        return True
    except (ValueError, OSError, struct.error):
        return False


def extract_evav_frames(data: bytes | bytearray | memoryview | str | Path) -> list[bytes]:
    """Unpack and return each JPEG frame payload from an .evav buffer or file."""
    blob = _as_bytes(data)
    info = inspect_evav(blob)
    offsets = struct.unpack_from(f"<{info.frame_count + 1}I", blob, EVAV_HEADER_SIZE)
    return [blob[offsets[i] : offsets[i + 1]] for i in range(info.frame_count)]
