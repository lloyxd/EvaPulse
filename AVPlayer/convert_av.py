"""
Convert any video with audio into synchronized ESP32 flash assets:
mono MP3 + 128x128 baseline MJPEG, embedded via GNU assembler `.incbin`
(`src/av_blobs.S`) plus a metadata/index header (`av_data.h`).

Uses ffmpeg from PATH or the `imageio-ffmpeg` Python package, and Pillow
for baseline 4:2:0 JPEG encoding.

Usage:
  python convert_av.py <input_video> [options]

Example:
  python convert_av.py "../VideoFile/clip.mp4" --install
"""

import argparse
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import tempfile

from PIL import Image

VIDEO_SIZE = 128
DEFAULT_MAX_KB = 2450
DEFAULT_FPS = 10
FPS_LADDER = [10, 8, 6, 5, 4, 3]
QUALITY_LADDER = [75, 65, 55, 45, 35, 28, 22, 18, 17, 16, 14, 12]
LONG_TRACK_SEC = 120.0
# Leave room for a usable MJPEG stream after audio is encoded.
MIN_VIDEO_BYTES_PER_SEC = 1800


def find_ffmpeg():
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg

        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError as exc:
        raise RuntimeError(
            "ffmpeg not found in PATH and imageio-ffmpeg is not installed. "
            "Install with: pip install imageio-ffmpeg"
        ) from exc


def find_ffprobe(ffmpeg_exe):
    probe = shutil.which("ffprobe")
    if probe:
        return probe
    ffmpeg_dir = os.path.dirname(os.path.abspath(ffmpeg_exe))
    for name in ("ffprobe.exe", "ffprobe"):
        candidate = os.path.join(ffmpeg_dir, name)
        if os.path.isfile(candidate):
            return candidate
    return None


def sanitize_title(path):
    stem = os.path.splitext(os.path.basename(path))[0]
    cleaned = re.sub(r"[^A-Za-z0-9._' -]+", " ", stem)
    cleaned = re.sub(r"\s+", " ", cleaned).strip()
    if len(cleaned) > 64:
        cleaned = cleaned[:64].rstrip()
    return cleaned or "clip"


def run_ffmpeg(cmd):
    res = subprocess.run(cmd, capture_output=True)
    if res.returncode != 0:
        err = res.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffmpeg failed ({res.returncode}): {err}")
    return res


def probe_media(ffmpeg_exe, input_path):
    probe = find_ffprobe(ffmpeg_exe)
    if probe:
        res = subprocess.run(
            [
                probe,
                "-hide_banner",
                "-show_format",
                "-show_streams",
                "-print_format",
                "json",
                input_path,
            ],
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"ffprobe failed: {res.stderr.strip()}")
        info = json.loads(res.stdout)
        duration = float(info.get("format", {}).get("duration") or 0.0)
        has_audio = False
        has_video = False
        video_fps = 0.0
        for stream in info.get("streams", []):
            if stream.get("codec_type") == "audio":
                has_audio = True
                if duration <= 0 and stream.get("duration"):
                    duration = float(stream["duration"])
            elif stream.get("codec_type") == "video":
                has_video = True
                if duration <= 0 and stream.get("duration"):
                    duration = float(stream["duration"])
                rate = stream.get("avg_frame_rate") or stream.get("r_frame_rate") or "0/1"
                if "/" in str(rate):
                    num, den = str(rate).split("/", 1)
                    if float(den) != 0:
                        video_fps = float(num) / float(den)
                elif rate:
                    video_fps = float(rate)
        return {
            "duration": duration,
            "has_audio": has_audio,
            "has_video": has_video,
            "video_fps": video_fps,
        }

    res = subprocess.run(
        [ffmpeg_exe, "-hide_banner", "-i", input_path],
        capture_output=True,
        text=True,
    )
    text = (res.stderr or "") + (res.stdout or "")
    duration = 0.0
    match = re.search(r"Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)", text)
    if match:
        hours, minutes, seconds = match.groups()
        duration = int(hours) * 3600 + int(minutes) * 60 + float(seconds)
    return {
        "duration": duration,
        "has_audio": "Audio:" in text,
        "has_video": "Video:" in text,
        "video_fps": 0.0,
    }


def clip_duration_sec(source_duration, start_sec, duration_sec):
    start = max(0.0, start_sec or 0.0)
    remaining = max(0.0, source_duration - start) if source_duration > 0 else 0.0
    if duration_sec is not None and duration_sec > 0:
        if remaining > 0:
            return min(duration_sec, remaining)
        return duration_sec
    return remaining


def audio_candidates(clip_sec, bitrate, sample_rate):
    if bitrate is not None and sample_rate is not None:
        return [(bitrate, sample_rate)]
    if bitrate is not None:
        rate = sample_rate if sample_rate is not None else (22050 if bitrate <= 32 else 44100)
        return [(bitrate, rate)]

    if clip_sec > LONG_TRACK_SEC:
        profiles = [(32, 22050), (24, 22050)]
    elif clip_sec > 60:
        profiles = [(48, 44100), (40, 44100), (32, 22050)]
    else:
        profiles = [(64, 44100), (48, 44100), (32, 22050)]

    if sample_rate is not None:
        profiles = [(kbps, sample_rate) for kbps, _ in profiles]
    return profiles


def fps_candidates(requested_fps):
    requested = max(1, int(requested_fps))
    ladder = [fps for fps in FPS_LADDER if fps <= requested]
    if requested not in ladder:
        ladder.insert(0, requested)
    return ladder or [requested]


def quality_candidates(requested_quality):
    requested = int(requested_quality)
    ladder = [q for q in QUALITY_LADDER if q <= requested]
    if requested not in ladder:
        ladder.insert(0, requested)
    return ladder or [requested]


def ffmpeg_trim_args(start_sec, duration_sec):
    args = []
    if start_sec is not None and start_sec > 0:
        args += ["-ss", f"{start_sec:g}"]
    if duration_sec is not None and duration_sec > 0:
        args += ["-t", f"{duration_sec:g}"]
    return args


def encode_mp3(ffmpeg_exe, input_path, output_path, bitrate_kbps, sample_rate,
               start_sec=None, duration_sec=None):
    cmd = [ffmpeg_exe, "-y", "-hide_banner", "-loglevel", "error"]
    cmd += ffmpeg_trim_args(start_sec, duration_sec)
    cmd += [
        "-i", input_path,
        "-vn",
        "-ac", "1",
        "-ar", str(sample_rate),
        "-c:a", "libmp3lame",
        "-b:a", f"{bitrate_kbps}k",
        "-write_xing", "0",
        "-id3v2_version", "0",
        output_path,
    ]
    run_ffmpeg(cmd)
    return os.path.getsize(output_path)


def video_filter(fps, mode):
    if mode == "letterbox":
        geom = (
            f"scale={VIDEO_SIZE}:{VIDEO_SIZE}:force_original_aspect_ratio=decrease,"
            f"pad={VIDEO_SIZE}:{VIDEO_SIZE}:(ow-iw)/2:(oh-ih)/2:black"
        )
    else:
        geom = (
            f"crop=min(iw\\,ih):min(iw\\,ih):(iw-min(iw\\,ih))/2:(ih-min(iw\\,ih))/2,"
            f"scale={VIDEO_SIZE}:{VIDEO_SIZE}"
        )
    return f"fps={fps},{geom}"


def decode_rgb_frames(ffmpeg_exe, input_path, fps, mode, start_sec=None, duration_sec=None):
    cmd = [ffmpeg_exe, "-hide_banner", "-loglevel", "error"]
    cmd += ffmpeg_trim_args(start_sec, duration_sec)
    cmd += [
        "-i", input_path,
        "-an",
        "-vf", video_filter(fps, mode),
        "-f", "rawvideo",
        "-pix_fmt", "rgb24",
        "pipe:1",
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    frame_size = VIDEO_SIZE * VIDEO_SIZE * 3
    frames = []
    try:
        while True:
            buf = proc.stdout.read(frame_size)
            if not buf:
                break
            if len(buf) != frame_size:
                raise RuntimeError(
                    f"Incomplete raw frame ({len(buf)} of {frame_size} bytes)"
                )
            frames.append(buf)
        stderr = proc.stderr.read().decode("utf-8", errors="replace").strip()
        code = proc.wait()
    finally:
        if proc.stdout:
            proc.stdout.close()
        if proc.stderr:
            proc.stderr.close()
        if proc.poll() is None:
            proc.kill()
    if code != 0:
        raise RuntimeError(f"ffmpeg frame decode failed ({code}): {stderr}")
    if not frames:
        raise RuntimeError("No video frames decoded from input")
    return frames


def encode_jpeg(rgb_bytes, quality):
    image = Image.frombytes("RGB", (VIDEO_SIZE, VIDEO_SIZE), rgb_bytes)
    out = io.BytesIO()
    image.save(
        out,
        format="JPEG",
        quality=int(quality),
        subsampling="4:2:0",
        progressive=False,
        optimize=False,
    )
    jpeg = out.getvalue()
    if len(jpeg) < 4 or jpeg[0:2] != b"\xff\xd8" or jpeg[-2:] != b"\xff\xd9":
        raise RuntimeError("Pillow produced a JPEG without SOI/EOI markers")
    return jpeg


def encode_jpegs(frames, quality):
    return [encode_jpeg(frame, quality) for frame in frames]


def mjpeg_offsets(jpegs):
    offsets = []
    pos = 0
    for jpeg in jpegs:
        offsets.append(pos)
        pos += len(jpeg)
    offsets.append(pos)
    return offsets


def offset_table_bytes(frame_count):
    return (frame_count + 1) * 4


def combined_bytes(audio_len, video_len, frame_count):
    return audio_len + video_len + offset_table_bytes(frame_count)


def choose_audio(ffmpeg_exe, input_path, tmp_mp3, clip_sec, max_bytes,
                 bitrate, sample_rate, start_sec, duration_sec):
    last = None
    for kbps, rate in audio_candidates(clip_sec, bitrate, sample_rate):
        size_bytes = encode_mp3(
            ffmpeg_exe,
            input_path,
            tmp_mp3,
            bitrate_kbps=kbps,
            sample_rate=rate,
            start_sec=start_sec,
            duration_sec=duration_sec,
        )
        remaining = max_bytes - size_bytes
        min_video = int(max(clip_sec, 1.0) * MIN_VIDEO_BYTES_PER_SEC)
        print(
            f"Encoded audio @ {kbps} kbps mono {rate} Hz -> "
            f"{size_bytes / 1024:.1f} KB ({remaining / 1024:.1f} KB left for video)"
        )
        last = (kbps, rate, size_bytes)
        if remaining >= min_video or (bitrate is not None):
            return last
        print("  Audio leaves too little room for video; trying a lower bitrate")
    return last


def fit_video(ffmpeg_exe, input_path, audio_len, max_bytes, fps, quality, mode,
              start_sec, duration_sec):
    last_error = None
    for try_fps in fps_candidates(fps):
        print(f"Decoding {VIDEO_SIZE}x{VIDEO_SIZE} frames @ {try_fps} fps ({mode})")
        frames = decode_rgb_frames(
            ffmpeg_exe,
            input_path,
            try_fps,
            mode,
            start_sec=start_sec,
            duration_sec=duration_sec,
        )
        print(f"  Decoded {len(frames)} frames")
        for try_quality in quality_candidates(quality):
            jpegs = encode_jpegs(frames, try_quality)
            video_len = sum(len(j) for j in jpegs)
            total = combined_bytes(audio_len, video_len, len(jpegs))
            print(
                f"  Q={try_quality} -> video {video_len / 1024:.1f} KB, "
                f"combined {total / 1024:.1f} KB"
            )
            last_error = (
                try_fps,
                try_quality,
                len(jpegs),
                video_len,
                total,
            )
            if total <= max_bytes:
                return {
                    "fps": try_fps,
                    "quality": try_quality,
                    "jpegs": jpegs,
                    "video_len": video_len,
                    "total": total,
                }
        print(f"  {try_fps} fps did not fit; lowering frame rate")
    fps_used, quality_used, nframes, video_len, total = last_error
    raise RuntimeError(
        f"Could not fit media under budget: last try {nframes} frames @ "
        f"{fps_used} fps Q={quality_used}, video {video_len / 1024:.1f} KB, "
        f"combined {total / 1024:.1f} KB"
    )


def write_mjpeg(path, jpegs):
    with open(path, "wb") as handle:
        for jpeg in jpegs:
            handle.write(jpeg)


def write_blobs_asm(path, audio_path, video_path, audio_bytes, video_bytes):
    digest = hashlib.sha256(audio_bytes + video_bytes).hexdigest()[:16]
    audio_inc = os.path.abspath(audio_path).replace("\\", "/")
    video_inc = os.path.abspath(video_path).replace("\\", "/")
    with open(path, "w", encoding="ascii") as handle:
        # Hash/size comment so Arduino's incremental build re-assembles
        # av_blobs.S whenever av_audio.mp3 or av_video.mjpeg changes.
        handle.write(
            f"/* audio_bytes={len(audio_bytes)} video_bytes={len(video_bytes)} "
            f"sha256={digest} */\n"
        )
        handle.write(".section .rodata\n")
        handle.write(".balign 4\n")
        handle.write(".global av_audio_mp3\n")
        handle.write("av_audio_mp3:\n")
        handle.write(f'    .incbin "{audio_inc}"\n')
        handle.write(".global av_audio_mp3_end\n")
        handle.write("av_audio_mp3_end:\n")
        handle.write(".balign 4\n")
        handle.write(".global av_video_mjpeg\n")
        handle.write("av_video_mjpeg:\n")
        handle.write(f'    .incbin "{video_inc}"\n')
        handle.write(".global av_video_mjpeg_end\n")
        handle.write("av_video_mjpeg_end:\n")
    return digest


def write_header(path, title, duration_ms, audio_len, bitrate_kbps, sample_rate,
                 fps, jpegs, video_len):
    offsets = mjpeg_offsets(jpegs)
    escaped = title.replace("\\", "\\\\").replace('"', '\\"')
    with open(path, "w", encoding="utf-8") as handle:
        handle.write("// Auto-generated by convert_av.py (MP3 + MJPEG .incbin metadata)\n")
        handle.write("#pragma once\n")
        handle.write("#include <stdint.h>\n")
        handle.write("#include <pgmspace.h>\n\n")
        handle.write(f'#define AV_TITLE           "{escaped}"\n')
        handle.write(f"#define AV_DURATION_MS     {int(duration_ms)}UL\n")
        handle.write(f"#define AV_AUDIO_LEN       {int(audio_len)}UL\n")
        handle.write(f"#define AV_AUDIO_BITRATE   {int(bitrate_kbps)}\n")
        handle.write(f"#define AV_AUDIO_SAMPLE_HZ {int(sample_rate)}\n")
        handle.write("#define AV_AUDIO_CHANNELS  1\n")
        handle.write(f"#define AV_VIDEO_WIDTH     {VIDEO_SIZE}\n")
        handle.write(f"#define AV_VIDEO_HEIGHT    {VIDEO_SIZE}\n")
        handle.write(f"#define AV_VIDEO_FPS       {int(fps)}\n")
        handle.write(f"#define AV_VIDEO_FRAMES    {len(jpegs)}UL\n")
        handle.write(f"#define AV_VIDEO_LEN       {int(video_len)}UL\n\n")
        handle.write('#ifdef __cplusplus\nextern "C" {\n#endif\n')
        handle.write("extern const uint8_t av_audio_mp3[];\n")
        handle.write("extern const uint8_t av_audio_mp3_end[];\n")
        handle.write("extern const uint8_t av_video_mjpeg[];\n")
        handle.write("extern const uint8_t av_video_mjpeg_end[];\n")
        handle.write("#ifdef __cplusplus\n}\n#endif\n\n")
        handle.write(
            "static const uint32_t av_video_offsets[AV_VIDEO_FRAMES + 1] PROGMEM = {\n"
        )
        for i in range(0, len(offsets), 12):
            chunk = ", ".join(str(x) for x in offsets[i : i + 12])
            handle.write(f"  {chunk},\n")
        handle.write("};\n")


def install_assets(sketch_dir, mp3_path, jpegs, title, duration_ms, bitrate_kbps,
                   sample_rate, fps):
    src_dir = os.path.join(sketch_dir, "src")
    os.makedirs(src_dir, exist_ok=True)
    dst_mp3 = os.path.join(src_dir, "av_audio.mp3")
    dst_mjpeg = os.path.join(src_dir, "av_video.mjpeg")
    dst_asm = os.path.join(src_dir, "av_blobs.S")
    dst_header = os.path.join(sketch_dir, "av_data.h")

    shutil.copy2(mp3_path, dst_mp3)
    write_mjpeg(dst_mjpeg, jpegs)

    with open(dst_mp3, "rb") as handle:
        audio_bytes = handle.read()
    with open(dst_mjpeg, "rb") as handle:
        video_bytes = handle.read()

    digest = write_blobs_asm(dst_asm, dst_mp3, dst_mjpeg, audio_bytes, video_bytes)
    write_header(
        dst_header,
        title,
        duration_ms,
        len(audio_bytes),
        bitrate_kbps,
        sample_rate,
        fps,
        jpegs,
        len(video_bytes),
    )
    return {
        "mp3": dst_mp3,
        "mjpeg": dst_mjpeg,
        "asm": dst_asm,
        "header": dst_header,
        "audio_len": len(audio_bytes),
        "video_len": len(video_bytes),
        "digest": digest,
    }


def build_parser():
    parser = argparse.ArgumentParser(
        description="Convert a video with audio to ESP32 flash-ready MP3 + MJPEG"
    )
    parser.add_argument("input", help="Input video file with an audio track")
    parser.add_argument("--title", default=None, help="Display title (default: cleaned filename)")
    parser.add_argument("--fps", type=int, default=DEFAULT_FPS,
                        help="Starting video FPS; auto-lowers to fit --max-kb (default: 10)")
    parser.add_argument("--quality", type=int, default=75,
                        help="Starting JPEG quality; auto-lowers to fit --max-kb (default: 75)")
    parser.add_argument("--bitrate", type=int, default=None,
                        help="MP3 bitrate in kbps (default: auto from clip length)")
    parser.add_argument("--sample-rate", type=int, default=None,
                        help="MP3 sample rate in Hz (default: auto from clip length)")
    parser.add_argument("--max-kb", type=int, default=DEFAULT_MAX_KB,
                        help="Max combined audio+video+offset table in KB (default: 2450)")
    parser.add_argument("--mode", choices=["crop", "letterbox"], default="crop",
                        help="crop = fill 128x128; letterbox = black bars (default: crop)")
    parser.add_argument("--start", type=float, default=None, help="Optional start offset in seconds")
    parser.add_argument("--duration", type=float, default=None, help="Optional clip duration in seconds")
    parser.add_argument("--install", action="store_true",
                        help="Install assets directly into this AVPlayer/ sketch folder")
    return parser


def main():
    args = build_parser().parse_args()
    if not os.path.isfile(args.input):
        raise SystemExit(f"Input file not found: {args.input}")
    if args.fps < 1:
        raise SystemExit("--fps must be >= 1")
    if args.quality < 1 or args.quality > 95:
        raise SystemExit("--quality must be in 1..95")
    if args.start is not None and args.start < 0:
        raise SystemExit("--start must be >= 0")
    if args.duration is not None and args.duration <= 0:
        raise SystemExit("--duration must be > 0")

    ffmpeg_exe = find_ffmpeg()
    probe = probe_media(ffmpeg_exe, args.input)
    if not probe["has_video"]:
        raise SystemExit(f"No video stream found in {args.input}")
    if not probe["has_audio"]:
        raise SystemExit(f"No audio stream found in {args.input}")

    start_sec = args.start or 0.0
    clip_sec = clip_duration_sec(probe["duration"], start_sec, args.duration)
    if clip_sec <= 0:
        raise SystemExit("Could not determine a positive clip duration")

    title = args.title or sanitize_title(args.input)
    max_bytes = int(args.max_kb) * 1024
    sketch_dir = os.path.dirname(os.path.abspath(__file__))

    print(
        f"Source: {args.input}\n"
        f"  duration {probe['duration']:.3f}s, clip {clip_sec:.3f}s, "
        f"budget {args.max_kb} KB"
    )

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_mp3 = os.path.join(tmpdir, "av_audio.mp3")
        bitrate_kbps, sample_rate, audio_len = choose_audio(
            ffmpeg_exe,
            args.input,
            tmp_mp3,
            clip_sec,
            max_bytes,
            args.bitrate,
            args.sample_rate,
            args.start,
            args.duration,
        )
        fitted = fit_video(
            ffmpeg_exe,
            args.input,
            audio_len,
            max_bytes,
            args.fps,
            args.quality,
            args.mode,
            args.start,
            args.duration,
        )

        duration_ms = int(round(clip_sec * 1000.0))
        installed = install_assets(
            sketch_dir,
            tmp_mp3,
            fitted["jpegs"],
            title,
            duration_ms,
            bitrate_kbps,
            sample_rate,
            fitted["fps"],
        )
        if not args.install:
            print("Wrote AVPlayer assets (pass --install to mark a sketch install)")

    total = combined_bytes(
        installed["audio_len"], installed["video_len"], len(fitted["jpegs"])
    )
    expected_frames = clip_sec * fitted["fps"]
    print(f"Installed to sketch: {sketch_dir}")
    print(f"  Title:    {title}")
    print(f"  Duration: {clip_sec:.3f}s ({duration_ms} ms)")
    print(
        f"  Audio:    {bitrate_kbps} kbps, {sample_rate} Hz, mono, "
        f"{installed['audio_len'] / 1024:.1f} KB"
    )
    print(
        f"  Video:    {fitted['fps']} fps, {len(fitted['jpegs'])} frames, "
        f"Q={fitted['quality']}, {installed['video_len'] / 1024:.1f} KB "
        f"(duration*fps ~= {expected_frames:.1f})"
    )
    print(
        f"  Offsets:  {offset_table_bytes(len(fitted['jpegs']))} B"
    )
    print(f"  Total:    {total / 1024:.1f} KB / {args.max_kb} KB")
    print(f"  Header:   {installed['header']}")
    print(f"  Blob:     {installed['asm']} (sha256={installed['digest']})")
    print(f"  MP3:      {installed['mp3']}")
    print(f"  MJPEG:    {installed['mjpeg']}")


if __name__ == "__main__":
    main()
