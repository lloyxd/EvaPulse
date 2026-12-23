"""Sender-side media conversion for EvaPulse (images -> .jpg, videos -> .evav, audio -> .mp3)."""

import io
import os
import shutil
import subprocess
import tempfile

from .constants import AUDIO_EXTENSIONS, IMAGE_EXTENSIONS
from .evav import pack_evav

AUDIO_BITRATE_LADDER_KBPS = (128, 96, 80, 64, 56, 48, 40, 32)
VIDEO_QUALITY_LADDER = (75, 65, 55, 45, 35, 25, 18)


def find_ffmpeg() -> str:
    """Locate ffmpeg on PATH or via imageio-ffmpeg."""
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg

        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError as exc:
        raise RuntimeError(
            "ffmpeg not found and imageio-ffmpeg is not installed (pip install imageio-ffmpeg)"
        ) from exc


def sanitize_stem(file_path: str, max_len: int = 36) -> str:
    stem = os.path.splitext(os.path.basename(file_path))[0]
    cleaned = "".join(c if c.isalnum() or c in "_-" else "_" for c in stem).strip("_")
    return cleaned[:max_len] or "media"


def convert_image_bytes(
    file_path: str,
    width: int = 128,
    height: int = 128,
    quality: int = 80,
) -> tuple[str, bytes]:
    """Convert any PIL-supported image to a baseline 4:2:0 JPEG sized for the ESP32 TFT."""
    from PIL import Image, ImageOps

    img = ImageOps.fit(Image.open(file_path).convert("RGB"), (width, height), Image.Resampling.LANCZOS)
    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=quality, subsampling="4:2:0", progressive=False, optimize=False)
    out_name = f"{sanitize_stem(file_path)}.jpg"
    return out_name, buf.getvalue()


def convert_audio_bytes(
    file_path: str,
    max_kb: int = 550,
    bitrate_kbps: int = 64,
    sample_rate: int = 44100,
    channels: int = 1,
    duration_sec: float | None = None,
) -> tuple[str, bytes, int]:
    """Convert any audio file into a mono ESP32-ready MP3 auto-scaled to fit max_kb."""
    ffmpeg_exe = find_ffmpeg()
    candidates = [bitrate_kbps] + [b for b in AUDIO_BITRATE_LADDER_KBPS if b < bitrate_kbps]
    chosen_kbps = candidates[-1]
    chosen_bytes = b""

    with tempfile.TemporaryDirectory() as tmpdir:
        out_mp3 = os.path.join(tmpdir, "track.mp3")
        for kbps in candidates:
            cmd = [ffmpeg_exe, "-y", "-hide_banner", "-loglevel", "error", "-i", file_path]
            if duration_sec is not None and duration_sec > 0:
                cmd += ["-t", f"{duration_sec:g}"]
            cmd += [
                "-vn",
                "-ac", str(channels),
                "-ar", str(sample_rate),
                "-c:a", "libmp3lame",
                "-b:a", f"{kbps}k",
                "-write_xing", "0",
                "-id3v2_version", "0",
                out_mp3,
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode != 0:
                raise RuntimeError(f"ffmpeg audio encode failed: {res.stderr.strip()}")
            with open(out_mp3, "rb") as f:
                data = f.read()
            chosen_kbps = kbps
            chosen_bytes = data
            if len(data) <= max_kb * 1024:
                break

    out_name = f"{sanitize_stem(file_path)}.mp3"
    return out_name, chosen_bytes, chosen_kbps


def convert_video_bytes(
    file_path: str,
    width: int = 128,
    height: int = 128,
    fps: int = 12,
    max_kb: int = 550,
    duration_sec: float | None = None,
) -> tuple[str, bytes, int, int]:
    """Convert a video file into a self-contained .evav container fitting within max_kb."""
    from PIL import Image

    ffmpeg_exe = find_ffmpeg()
    vf = f"fps={fps},scale={width}:{height}:force_original_aspect_ratio=increase,crop={width}:{height}"
    cmd = [ffmpeg_exe, "-hide_banner", "-loglevel", "error", "-i", file_path]
    if duration_sec is not None and duration_sec > 0:
        cmd += ["-t", f"{duration_sec:g}"]
    cmd += ["-an", "-vf", vf, "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"]

    res = subprocess.run(cmd, capture_output=True)
    if res.returncode != 0:
        raise RuntimeError(f"ffmpeg video decode failed: {res.stderr.decode('utf-8', errors='replace')}")

    frame_bytes = width * height * 3
    raw = res.stdout
    nframes = len(raw) // frame_bytes
    if nframes == 0:
        raise RuntimeError("No video frames decoded")

    pil_frames = [
        Image.frombytes("RGB", (width, height), raw[i * frame_bytes : (i + 1) * frame_bytes])
        for i in range(nframes)
    ]

    chosen_jpegs: list[bytes] = []
    chosen_q = VIDEO_QUALITY_LADDER[-1]
    max_bytes = max_kb * 1024

    for q in VIDEO_QUALITY_LADDER:
        jpegs: list[bytes] = []
        for im in pil_frames:
            buf = io.BytesIO()
            im.save(buf, format="JPEG", quality=q, subsampling="4:2:0", progressive=False, optimize=False)
            jpegs.append(buf.getvalue())
        packed = pack_evav(jpegs, width=width, height=height, fps=fps)
        chosen_jpegs = jpegs
        chosen_q = q
        if len(packed) <= max_bytes:
            out_name = f"{sanitize_stem(file_path)}.evav"
            return out_name, packed, len(jpegs), chosen_q

    while len(chosen_jpegs) > 1:
        packed = pack_evav(chosen_jpegs, width=width, height=height, fps=fps)
        if len(packed) <= max_bytes:
            break
        chosen_jpegs.pop()

    packed = pack_evav(chosen_jpegs, width=width, height=height, fps=fps)
    out_name = f"{sanitize_stem(file_path)}.evav"
    return out_name, packed, len(chosen_jpegs), chosen_q


def convert_media_for_esp32(
    file_path: str,
    size: int = 128,
    fps: int = 12,
    max_kb: int = 550,
    duration_sec: float | None = None,
) -> tuple[str, bytes]:
    """Auto-detect media type by extension and convert to ESP32-ready format."""
    ext = os.path.splitext(file_path)[1].lower()
    if ext == ".evav":
        with open(file_path, "rb") as f:
            return os.path.basename(file_path), f.read()
    if ext in IMAGE_EXTENSIONS:
        name, data = convert_image_bytes(file_path, width=size, height=size)
        print(f"[CONV] Image -> {name} ({size}x{size}, {len(data) / 1024:.1f} KB)")
        return name, data
    if ext in AUDIO_EXTENSIONS:
        name, data, kbps = convert_audio_bytes(file_path, max_kb=max_kb, duration_sec=duration_sec)
        print(f"[CONV] Audio -> {name} (mono 44.1 kHz @ {kbps} kbps, {len(data) / 1024:.1f} KB)")
        return name, data

    name, data, nframes, q = convert_video_bytes(
        file_path, width=size, height=size, fps=fps, max_kb=max_kb, duration_sec=duration_sec
    )
    print(f"[CONV] Video -> {name} ({size}x{size} @ {fps} fps, {nframes} frames, Q={q}, {len(data) / 1024:.1f} KB)")
    return name, data
