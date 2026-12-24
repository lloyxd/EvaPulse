"""Sender-side media conversion for EvaPulse: preview JPEGs, framed stills, .evav, and mono MP3."""

from __future__ import annotations

from pathlib import Path
from typing import Any
import io
import os
import re
import shutil
import subprocess
import tempfile

from .evav_codec import pack_evav

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".webp", ".bmp", ".gif", ".tif", ".tiff"}
AUDIO_EXTENSIONS = {".mp3", ".m4a", ".wav", ".ogg", ".flac", ".aac", ".wma"}
VIDEO_EXTENSIONS = {".mp4", ".mov", ".avi", ".mkv", ".webm", ".m4v", ".gif"}

VIDEO_QUALITY_LADDER = (75, 65, 55, 45, 35, 25, 18)
AUDIO_BITRATE_LADDER_KBPS = (64, 48, 32)
QUALITY_PRESET_FPS = {
    "auto": 10,
    "smoother": 14,
    "sharper": 6,
}
FPS_STEP_DOWN = (14, 12, 10, 8, 6, 4)

_DURATION_RE = re.compile(r"Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)")
_VIDEO_STREAM_RE = re.compile(
    r"Stream #.*Video:.*?(\d{2,5})x(\d{2,5})",
    re.IGNORECASE,
)
_AUDIO_STREAM_RE = re.compile(r"Stream #.*Audio:", re.IGNORECASE)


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


def sanitize_stem(filename: str, max_len: int = 32) -> str:
    """Return a filesystem-safe stem suitable for ESP32 LittleFS names."""
    stem = Path(str(filename)).stem
    cleaned = "".join(c if c.isalnum() or c in "_-" else "_" for c in stem).strip("_")
    cleaned = re.sub(r"_+", "_", cleaned)
    return (cleaned[:max_len] or "media")


def _run_ffmpeg(args: list[str], *, capture_stdout: bool = False) -> subprocess.CompletedProcess:
    cmd = [find_ffmpeg(), "-hide_banner", *args]
    return subprocess.run(
        cmd,
        capture_output=True,
        text=not capture_stdout,
    )


def _ffmpeg_probe_text(path: str) -> str:
    result = subprocess.run(
        [find_ffmpeg(), "-hide_banner", "-i", path],
        capture_output=True,
        text=True,
    )
    return (result.stderr or "") + (result.stdout or "")


def _parse_duration(probe_text: str) -> float:
    match = _DURATION_RE.search(probe_text)
    if not match:
        return 0.0
    hours, minutes, seconds = match.groups()
    return int(hours) * 3600 + int(minutes) * 60 + float(seconds)


def _clamp_pan(pan_x: float) -> float:
    try:
        value = float(pan_x)
    except (TypeError, ValueError):
        value = 0.0
    return max(-1.0, min(1.0, value))


def _normalize_fit_mode(fit_mode: str | None) -> str:
    mode = str(fit_mode or "crop").strip().lower()
    if mode in {"letterbox", "fit", "contain", "whole"}:
        return "letterbox"
    return "crop"


def _save_baseline_jpeg(image, dest: str | Path | io.BytesIO, quality: int) -> None:
    image.save(
        dest,
        format="JPEG",
        quality=int(quality),
        subsampling="4:2:0",
        progressive=False,
        optimize=False,
    )


def _open_rgb_image(path: str):
    from PIL import Image, ImageOps

    with Image.open(path) as img:
        img = ImageOps.exif_transpose(img)
        return img.convert("RGB")


def _fit_frame(image, width: int, height: int, fit_mode: str, pan_x: float):
    from PIL import Image

    src_w, src_h = image.size
    if src_w <= 0 or src_h <= 0:
        raise ValueError("Source image has invalid dimensions")

    mode = _normalize_fit_mode(fit_mode)
    if mode == "letterbox":
        scale = min(width / src_w, height / src_h)
        new_w = max(1, int(round(src_w * scale)))
        new_h = max(1, int(round(src_h * scale)))
        resized = image.resize((new_w, new_h), Image.Resampling.LANCZOS)
        canvas = Image.new("RGB", (width, height), (0, 0, 0))
        canvas.paste(resized, ((width - new_w) // 2, (height - new_h) // 2))
        return canvas

    scale = max(width / src_w, height / src_h)
    new_w = max(width, int(round(src_w * scale)))
    new_h = max(height, int(round(src_h * scale)))
    resized = image.resize((new_w, new_h), Image.Resampling.LANCZOS)
    extra_x = max(0, new_w - width)
    extra_y = max(0, new_h - height)
    pan = _clamp_pan(pan_x)
    left = int(round((extra_x / 2.0) * (1.0 + pan)))
    top = extra_y // 2
    left = max(0, min(left, extra_x))
    return resized.crop((left, top, left + width, top + height))


def _ensure_dir(path: str | Path) -> Path:
    out = Path(path)
    out.mkdir(parents=True, exist_ok=True)
    return out


def probe_media(path: str) -> dict[str, Any]:
    """Return kind, dimensions, duration, and audio presence for a media file."""
    file_path = Path(path)
    if not file_path.is_file():
        raise FileNotFoundError(f"Media file not found: {path}")

    ext = file_path.suffix.lower()
    if ext in IMAGE_EXTENSIONS and ext != ".gif":
        from PIL import Image, ImageOps

        with Image.open(file_path) as img:
            img = ImageOps.exif_transpose(img)
            width, height = img.size
        return {
            "kind": "image",
            "width": int(width),
            "height": int(height),
            "durationSec": 0.0,
            "hasAudio": False,
        }

    probe_text = _ffmpeg_probe_text(str(file_path))
    video_match = _VIDEO_STREAM_RE.search(probe_text)
    has_audio = bool(_AUDIO_STREAM_RE.search(probe_text))
    duration = _parse_duration(probe_text)
    width = int(video_match.group(1)) if video_match else 0
    height = int(video_match.group(2)) if video_match else 0

    if video_match or ext in VIDEO_EXTENSIONS:
        kind = "video"
        if ext == ".gif":
            kind = "video"
        return {
            "kind": kind,
            "width": width,
            "height": height,
            "durationSec": duration,
            "hasAudio": has_audio,
        }

    if has_audio or ext in AUDIO_EXTENSIONS:
        return {
            "kind": "audio",
            "width": 0,
            "height": 0,
            "durationSec": duration,
            "hasAudio": True,
        }

    if ext in IMAGE_EXTENSIONS:
        from PIL import Image

        with Image.open(file_path) as img:
            width, height = img.size
        return {
            "kind": "image",
            "width": int(width),
            "height": int(height),
            "durationSec": 0.0,
            "hasAudio": False,
        }

    raise ValueError(f"Unsupported media file: {path}")


def extract_preview_jpeg(path: str, out_path: str) -> str:
    """Write a crisp JPEG preview of the uploaded source for the framing UI."""
    from PIL import Image

    src = Path(path)
    dest = Path(out_path)
    dest.parent.mkdir(parents=True, exist_ok=True)
    info = probe_media(str(src))

    if info["kind"] == "image":
        image = _open_rgb_image(str(src))
        image.thumbnail((640, 640), Image.Resampling.LANCZOS)
        _save_baseline_jpeg(image, dest, quality=88)
        return str(dest)

    if info["kind"] == "video":
        seek = 1.0 if float(info.get("durationSec") or 0) > 1.05 else 0.0
        with tempfile.TemporaryDirectory() as tmpdir:
            frame_path = os.path.join(tmpdir, "preview.jpg")
            cmd = [
                "-y",
                "-loglevel",
                "error",
                "-ss",
                f"{seek:g}",
                "-i",
                str(src),
                "-frames:v",
                "1",
                "-q:v",
                "3",
                frame_path,
            ]
            result = _run_ffmpeg(cmd)
            if result.returncode != 0 or not os.path.isfile(frame_path):
                # Fall back to the first frame if seeking past a short clip fails.
                cmd[cmd.index("-ss") + 1] = "0"
                result = _run_ffmpeg(cmd)
            if result.returncode != 0 or not os.path.isfile(frame_path):
                stderr = result.stderr if isinstance(result.stderr, str) else ""
                raise RuntimeError(f"ffmpeg preview extract failed: {stderr.strip()}")
            image = _open_rgb_image(frame_path)
            image.thumbnail((640, 640), Image.Resampling.LANCZOS)
            _save_baseline_jpeg(image, dest, quality=88)
        return str(dest)

    # Audio-only uploads still get a neutral preview tile.
    canvas = Image.new("RGB", (320, 320), (23, 24, 33))
    _save_baseline_jpeg(canvas, dest, quality=80)
    return str(dest)


def process_image(
    path: str,
    out_dir: str,
    width: int = 128,
    height: int = 128,
    fit_mode: str = "crop",
    pan_x: float = 0.0,
    quality: int = 80,
) -> tuple[str, str, int]:
    """Convert a still image to a baseline 4:2:0 JPEG sized for the TFT."""
    image = _open_rgb_image(path)
    framed = _fit_frame(image, int(width), int(height), fit_mode, pan_x)
    out = _ensure_dir(out_dir)
    filename = f"{sanitize_stem(path)}.jpg"
    dest = out / filename
    _save_baseline_jpeg(framed, dest, quality=quality)
    return filename, str(dest), dest.stat().st_size


def _video_filter(width: int, height: int, fps: int, fit_mode: str, pan_x: float) -> str:
    mode = _normalize_fit_mode(fit_mode)
    if mode == "letterbox":
        geom = (
            f"scale={width}:{height}:force_original_aspect_ratio=decrease,"
            f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:black"
        )
    else:
        pan = _clamp_pan(pan_x)
        geom = (
            f"scale={width}:{height}:force_original_aspect_ratio=increase,"
            f"crop={width}:{height}:(in_w-out_w)*{(pan + 1.0) / 2.0:.6f}:(in_h-out_h)/2"
        )
    return f"fps={int(fps)},{geom}"


def _decode_video_frames(
    path: str,
    width: int,
    height: int,
    fps: int,
    fit_mode: str,
    pan_x: float,
    trim_start: float,
    trim_end: float | None,
) -> list:
    from PIL import Image

    cmd: list[str] = ["-loglevel", "error"]
    start = max(0.0, float(trim_start or 0.0))
    if start > 0:
        cmd += ["-ss", f"{start:g}"]
    cmd += ["-i", path]
    if trim_end is not None:
        duration = float(trim_end) - start
        if duration <= 0:
            raise ValueError("trim_end must be greater than trim_start")
        cmd += ["-t", f"{duration:g}"]
    cmd += [
        "-an",
        "-vf",
        _video_filter(width, height, fps, fit_mode, pan_x),
        "-pix_fmt",
        "rgb24",
        "-f",
        "rawvideo",
        "pipe:1",
    ]
    result = subprocess.run(
        [find_ffmpeg(), "-hide_banner", *cmd],
        capture_output=True,
    )
    if result.returncode != 0:
        stderr = result.stderr.decode("utf-8", errors="replace")
        raise RuntimeError(f"ffmpeg video decode failed: {stderr.strip()}")

    frame_bytes = width * height * 3
    raw = result.stdout
    nframes = len(raw) // frame_bytes
    if nframes == 0:
        raise RuntimeError("No video frames decoded")
    return [
        Image.frombytes("RGB", (width, height), raw[i * frame_bytes : (i + 1) * frame_bytes])
        for i in range(nframes)
    ]


def _encode_jpeg_frames(frames: list, quality: int) -> list[bytes]:
    payloads: list[bytes] = []
    for image in frames:
        buf = io.BytesIO()
        _save_baseline_jpeg(image, buf, quality=quality)
        payloads.append(buf.getvalue())
    return payloads


def _fps_candidates(start_fps: int) -> list[int]:
    values = [start_fps]
    for fps in FPS_STEP_DOWN:
        if fps < start_fps and fps not in values:
            values.append(fps)
    return values


def process_video_to_evav(
    path: str,
    out_dir: str,
    width: int = 128,
    height: int = 128,
    fit_mode: str = "crop",
    pan_x: float = 0.0,
    trim_start: float = 0.0,
    trim_end: float | None = None,
    quality_preset: str = "auto",
    max_kb: int = 520,
) -> tuple[str, str, int, int, int, int]:
    """Convert a video into a size-capped .evav container for the ESP32 TFT."""
    preset = str(quality_preset or "auto").strip().lower()
    start_fps = QUALITY_PRESET_FPS.get(preset, QUALITY_PRESET_FPS["auto"])
    max_bytes = max(1, int(max_kb) * 1024)
    width = int(width)
    height = int(height)

    chosen_packed = b""
    chosen_fps = start_fps
    chosen_q = VIDEO_QUALITY_LADDER[-1]
    chosen_count = 0

    for fps in _fps_candidates(start_fps):
        frames = _decode_video_frames(
            path, width, height, fps, fit_mode, pan_x, trim_start, trim_end
        )
        for quality in VIDEO_QUALITY_LADDER:
            payloads = _encode_jpeg_frames(frames, quality)
            packed = pack_evav(payloads, width=width, height=height, fps=fps)
            chosen_packed = packed
            chosen_fps = fps
            chosen_q = quality
            chosen_count = len(payloads)
            if len(packed) <= max_bytes:
                return _write_evav(path, out_dir, packed, fps, chosen_count, quality)

        # Quality floor reached: drop trailing frames until the container fits.
        payloads = _encode_jpeg_frames(frames, VIDEO_QUALITY_LADDER[-1])
        while len(payloads) > 1:
            payloads.pop()
            packed = pack_evav(payloads, width=width, height=height, fps=fps)
            chosen_packed = packed
            chosen_fps = fps
            chosen_q = VIDEO_QUALITY_LADDER[-1]
            chosen_count = len(payloads)
            if len(packed) <= max_bytes:
                return _write_evav(path, out_dir, packed, fps, chosen_count, chosen_q)

    if not chosen_packed:
        raise RuntimeError("Failed to encode EVAV video")
    if len(chosen_packed) > max_bytes:
        # Last-resort single lowest-quality frame still has to honor the cap when possible.
        raise RuntimeError(
            f"Unable to fit EVAV output within {max_kb} KB (got {len(chosen_packed)} bytes)"
        )
    return _write_evav(path, out_dir, chosen_packed, chosen_fps, chosen_count, chosen_q)


def _write_evav(
    source_path: str,
    out_dir: str,
    packed: bytes,
    fps: int,
    frame_count: int,
    quality: int,
) -> tuple[str, str, int, int, int, int]:
    out = _ensure_dir(out_dir)
    filename = f"{sanitize_stem(source_path)}.evav"
    dest = out / filename
    dest.write_bytes(packed)
    return filename, str(dest), dest.stat().st_size, int(fps), int(frame_count), int(quality)


def process_audio_to_mp3(
    path: str,
    out_dir: str,
    trim_start: float = 0.0,
    trim_end: float | None = None,
    quality_preset: str = "auto",
    max_kb: int = 280,
) -> tuple[str, str, int, int, int]:
    """Extract and encode a mono MP3 that fits within max_kb when possible."""
    del quality_preset  # Preset currently shares the same bitrate ladder.
    max_bytes = max(1, int(max_kb) * 1024)
    start = max(0.0, float(trim_start or 0.0))
    out = _ensure_dir(out_dir)
    filename = f"{sanitize_stem(path)}.mp3"
    dest = out / filename

    chosen_kbps = AUDIO_BITRATE_LADDER_KBPS[-1]
    chosen_hz = 22050
    last_error = ""

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_mp3 = os.path.join(tmpdir, "track.mp3")
        for kbps in AUDIO_BITRATE_LADDER_KBPS:
            sample_hz = 22050 if kbps <= 32 else 44100
            cmd = ["-y", "-loglevel", "error"]
            if start > 0:
                cmd += ["-ss", f"{start:g}"]
            cmd += ["-i", path]
            if trim_end is not None:
                duration = float(trim_end) - start
                if duration <= 0:
                    raise ValueError("trim_end must be greater than trim_start")
                cmd += ["-t", f"{duration:g}"]
            cmd += [
                "-vn",
                "-ac",
                "1",
                "-ar",
                str(sample_hz),
                "-c:a",
                "libmp3lame",
                "-b:a",
                f"{kbps}k",
                "-write_xing",
                "0",
                "-id3v2_version",
                "0",
                tmp_mp3,
            ]
            result = _run_ffmpeg(cmd)
            if result.returncode != 0:
                last_error = result.stderr.strip() if isinstance(result.stderr, str) else ""
                raise RuntimeError(f"ffmpeg audio encode failed: {last_error}")
            data = Path(tmp_mp3).read_bytes()
            chosen_kbps = kbps
            chosen_hz = sample_hz
            dest.write_bytes(data)
            if len(data) <= max_bytes:
                break

    size_bytes = dest.stat().st_size
    return filename, str(dest), size_bytes, int(chosen_kbps), int(chosen_hz)
