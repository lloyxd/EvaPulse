"""Self-contained EvaPulse MJPEG container (.evav) packer and validator."""

from dataclasses import dataclass
import struct

from .constants import EVAV_HEADER_SIZE, EVAV_MAGIC, EVAV_VERSION


@dataclass(frozen=True)
class EvavInfo:
    version: int
    width: int
    height: int
    fps: int
    frame_count: int
    total_bytes: int
    avg_frame_bytes: float


def pack_evav(frames: list[bytes], width: int, height: int, fps: int) -> bytes:
    """Pack a list of baseline JPEG byte frames into an .evav binary container."""
    if not frames:
        raise ValueError("Cannot pack empty frame list into EVAV")
    if width <= 0 or height <= 0 or fps <= 0:
        raise ValueError("width, height, and fps must be positive")

    count = len(frames)
    data_start = EVAV_HEADER_SIZE + (count + 1) * 4
    offsets: list[int] = []
    cur = data_start
    for frame in frames:
        offsets.append(cur)
        cur += len(frame)
    offsets.append(cur)

    header = struct.pack("<4sHHHHI", EVAV_MAGIC, EVAV_VERSION, width, height, fps, count)
    table = struct.pack(f"<{len(offsets)}I", *offsets)
    return header + table + b"".join(frames)


def inspect_evav(data: bytes) -> EvavInfo:
    """Parse and validate an .evav byte buffer, returning metadata."""
    if len(data) < EVAV_HEADER_SIZE:
        raise ValueError("EVAV data shorter than 16-byte header")

    magic, version, width, height, fps, count = struct.unpack_from("<4sHHHHI", data, 0)
    if magic != EVAV_MAGIC:
        raise ValueError(f"Invalid EVAV magic: {magic!r}")
    if version != EVAV_VERSION:
        raise ValueError(f"Unsupported EVAV version: {version}")
    if count == 0:
        raise ValueError("EVAV has zero frames")

    table_end = EVAV_HEADER_SIZE + (count + 1) * 4
    if len(data) < table_end:
        raise ValueError("EVAV truncated inside frame offset table")

    offsets = struct.unpack_from(f"<{count + 1}I", data, EVAV_HEADER_SIZE)
    if offsets[0] != table_end:
        raise ValueError(f"First frame offset {offsets[0]} != table_end {table_end}")
    if offsets[-1] != len(data):
        raise ValueError(f"Final frame offset {offsets[-1]} != file size {len(data)}")

    for i in range(count):
        if offsets[i + 1] <= offsets[i]:
            raise ValueError(f"Non-monotonic offset at frame {i}: {offsets[i]} -> {offsets[i + 1]}")

    payload_bytes = offsets[-1] - offsets[0]
    return EvavInfo(
        version=version,
        width=width,
        height=height,
        fps=fps,
        frame_count=count,
        total_bytes=len(data),
        avg_frame_bytes=payload_bytes / count,
    )


def validate_evav(data: bytes) -> bool:
    """Return True if data is a structurally valid .evav container."""
    try:
        inspect_evav(data)
        return True
    except ValueError:
        return False


def extract_evav_frames(data: bytes) -> list[bytes]:
    """Unpack and return each individual JPEG frame payload from an .evav buffer."""
    info = inspect_evav(data)
    offsets = struct.unpack_from(f"<{info.frame_count + 1}I", data, EVAV_HEADER_SIZE)
    return [data[offsets[i] : offsets[i + 1]] for i in range(info.frame_count)]
