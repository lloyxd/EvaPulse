"""
Convert one or more video files into an ESP32-ready baseline MJPEG bundle
(.mjpeg) plus a lightweight frame-index header (.h) for instant Arduino
compilation.

Supports both square displays (e.g. 128x128 ST7735S) and rectangular displays
(e.g. 240x320 / 320x240 ST7789V).

Uses OpenCV (cv2) which is already installed in this Python environment.

Usage:
  python convert_video.py <input_video> [input_video ...] [options]

Examples:
  python convert_video.py "../VideoFile/myclip.mp4" --name myclip --install
  python convert_video.py clip1.mp4 clip2.mp4 clip3.mp4 --width 320 --height 240 --name pack --install
  python convert_video.py a.mp4 b.mp4 --name pack --clip-trim 1=3 --clip-trim 2=1.5:4
  python convert_video.py a.mp4 b.mp4 --name pack --clip-fps 1=8 --clip-fps 2=4
  python convert_video.py a.mp4 b.mp4 --clip-crop 1=120,40,200 --clip-crop 2=10,20,80,60
"""

import argparse
import hashlib
import os
import re
import shutil
import cv2


def sampling_step(src_fps, target_fps):
    return src_fps / target_fps if target_fps < src_fps else 1.0


def classify_source_frame(src_idx, next_idx, step, end_frame):
    """Decide whether a source frame is kept, skipped, or past the trim end.

    `end_frame` is exclusive. None means read until the decoder returns EOF,
    which is the untrimmed path.
    """
    if end_frame is not None and src_idx >= end_frame:
        return "stop", next_idx
    if src_idx + 1e-6 >= next_idx:
        return "keep", next_idx + step
    return "skip", next_idx


def trim_bounds(src_fps, total_src, start_sec, duration_sec, video_path):
    """Map a trim in seconds onto an exclusive source-frame window.

    A missing duration runs through EOF. A duration that runs past the file
    simply stops when the decoder runs out of frames. A start past a known
    frame count is rejected.
    """
    start_frame = 0 if not start_sec else int(round(start_sec * src_fps))
    if start_frame < 0:
        start_frame = 0
    end_frame = None
    if duration_sec is not None:
        span = max(1, int(round(duration_sec * src_fps)))
        end_frame = start_frame + span
    if total_src > 0 and start_frame >= total_src:
        length = total_src / src_fps if src_fps > 0 else 0.0
        raise RuntimeError(
            f"Trim start {start_sec:g}s is past the end of {video_path} "
            f"({length:.3f}s, {total_src} frames)"
        )
    return start_frame, end_frame


def reported_duration(trimmed, src_fps, total_src, frames_consumed, start_frame, end_frame):
    """Seconds shown in the clip summary.

    Untrimmed clips keep the historical container length (`frame_count / fps`)
    even when the decoder returns a different number of frames. Trimmed clips
    report the source span that was actually visited.
    """
    if not trimmed:
        return total_src / src_fps if src_fps > 0 else 0.0
    if src_fps <= 0:
        return 0.0
    window_end = frames_consumed if end_frame is None else min(frames_consumed, end_frame)
    used = max(0, window_end - start_frame)
    return used / src_fps


def clamp_crop_box(x, y, w, h, frame_w, frame_h):
    """Fit a source crop inside the frame.

    The requested size is kept when it fits: a box that hangs off an edge slides
    back inside. A box larger than the frame shrinks to the frame.
    """
    if frame_w < 1 or frame_h < 1:
        raise ValueError(f"invalid frame size {frame_w}x{frame_h}")
    x, y, w, h = int(x), int(y), int(w), int(h)
    if w < 1 or h < 1:
        raise ValueError(f"crop size must be positive, got {w}x{h}")
    w = min(w, frame_w)
    h = min(h, frame_h)
    x = max(0, min(x, frame_w - w))
    y = max(0, min(y, frame_h - h))
    return x, y, w, h


def resize_frame(frame, size=128, mode="crop", crop=None, width=None, height=None):
    out_w = size if width is None else width
    out_h = size if height is None else height
    h, w = frame.shape[:2]
    if crop is not None:
        x, y, cw, ch = clamp_crop_box(crop[0], crop[1], crop[2], crop[3], w, h)
        cropped = frame[y : y + ch, x : x + cw]
        return cv2.resize(cropped, (out_w, out_h), interpolation=cv2.INTER_AREA)
    if mode == "letterbox":
        scale = min(out_w / w, out_h / h)
        nw, nh = max(1, int(round(w * scale))), max(1, int(round(h * scale)))
        resized = cv2.resize(frame, (nw, nh), interpolation=cv2.INTER_AREA)
        canvas = cv2.resize(frame[0:1, 0:1], (out_w, out_h))
        canvas[:] = 0
        x0 = (out_w - nw) // 2
        y0 = (out_h - nh) // 2
        canvas[y0 : y0 + nh, x0 : x0 + nw] = resized
        return canvas
    target_ar = out_w / out_h
    src_ar = w / h
    if src_ar > target_ar:
        crop_h = h
        crop_w = max(1, int(round(h * target_ar)))
    else:
        crop_w = w
        crop_h = max(1, int(round(w / target_ar)))
    x0 = (w - crop_w) // 2
    y0 = (h - crop_h) // 2
    cropped = frame[y0 : y0 + crop_h, x0 : x0 + crop_w]
    return cv2.resize(cropped, (out_w, out_h), interpolation=cv2.INTER_AREA)


def jpeg_encode_params(quality):
    return [
        int(cv2.IMWRITE_JPEG_QUALITY),
        int(quality),
        int(cv2.IMWRITE_JPEG_PROGRESSIVE),
        0,  # Baseline JPEG only (required by ESP32 decoders)
        int(cv2.IMWRITE_JPEG_OPTIMIZE),
        1,
    ]


def encode_jpegs(frames, quality):
    encode_params = jpeg_encode_params(quality)
    jpegs = []
    for src_idx, frame in enumerate(frames):
        ok, buf = cv2.imencode(".jpg", frame, encode_params)
        if not ok:
            raise RuntimeError(f"JPEG encode failed at frame {src_idx}")
        jpegs.append(buf.tobytes())
    return jpegs


def decode_resized_frames(
    video_path,
    target_fps,
    size,
    mode,
    start_sec=0.0,
    duration_sec=None,
    crop=None,
    trimmed=None,
    width=None,
    height=None,
):
    """Decode a clip once and return BGR frames resized to (width, height).

    Quality retries re-encode this list; they do not open the file again.
    """
    cap = cv2.VideoCapture(video_path)
    if not cap.isOpened():
        raise RuntimeError(f"Could not open video: {video_path}")

    try:
        src_fps = cap.get(cv2.CAP_PROP_FPS) or 30.0
        total_src = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
        if trimmed is None:
            trimmed = bool(start_sec) or duration_sec is not None
        start_frame, end_frame = trim_bounds(
            src_fps, total_src, start_sec, duration_sec, video_path
        )
        step = sampling_step(src_fps, target_fps)
        next_idx = float(start_frame)
        src_idx = 0
        frames = []

        while True:
            action, next_idx = classify_source_frame(src_idx, next_idx, step, end_frame)
            if action == "stop":
                break
            ret, frame = cap.read()
            if not ret:
                break
            if action == "keep":
                frames.append(
                    resize_frame(
                        frame, size=size, mode=mode, crop=crop, width=width, height=height
                    )
                )
            src_idx += 1

        if trimmed and not frames:
            raise RuntimeError(
                f"Trim {start_sec:g}s produced no frames from {video_path}"
            )
        duration = reported_duration(
            trimmed, src_fps, total_src, src_idx, start_frame, end_frame
        )
        return frames, src_fps, duration
    finally:
        cap.release()


def encode_frames(
    video_path,
    target_fps,
    quality,
    size,
    mode,
    start_sec=0.0,
    duration_sec=None,
    crop=None,
    width=None,
    height=None,
):
    """One-shot decode + encode. The quality loop uses the split helpers instead."""
    frames, src_fps, duration = decode_resized_frames(
        video_path,
        target_fps,
        size,
        mode,
        start_sec=start_sec,
        duration_sec=duration_sec,
        crop=crop,
        width=width,
        height=height,
    )
    return encode_jpegs(frames, quality), src_fps, duration


def write_mjpeg(path, jpegs):
    with open(path, "wb") as f:
        for jpg in jpegs:
            f.write(jpg)


def sanitize_clip_name(path, fallback_index):
    stem = os.path.splitext(os.path.basename(path))[0]
    cleaned = re.sub(r'[^A-Za-z0-9._ -]+', '_', stem).strip()
    if len(cleaned) > 40:
        cleaned = cleaned[:40].rstrip()
    return cleaned or f"clip_{fallback_index}"


def write_index_header(path, jpegs, clips, fps, width, height):
    total_bytes = sum(len(j) for j in jpegs)
    offsets = []
    pos = 0
    for j in jpegs:
        offsets.append(pos)
        pos += len(j)
    offsets.append(pos)

    with open(path, "w", encoding="utf-8") as f:
        f.write(f"// Auto-generated by convert_video.py ({width}x{height} baseline MJPEG index)\n")
        f.write("#pragma once\n")
        f.write("#include <stdint.h>\n")
        f.write("#include <pgmspace.h>\n\n")
        f.write(f"#define VIDEO_WIDTH       {width}\n")
        f.write(f"#define VIDEO_HEIGHT      {height}\n")
        f.write(f"#define VIDEO_FPS         {fps}\n")
        f.write(f"#define VIDEO_CLIP_COUNT  {len(clips)}\n")
        f.write(f"#define VIDEO_FRAME_COUNT {len(jpegs)}\n")
        f.write(f"#define VIDEO_TOTAL_BYTES {total_bytes}\n\n")
        f.write("typedef struct {\n")
        f.write("  uint32_t startFrame;\n")
        f.write("  uint32_t frameCount;\n")
        f.write("  uint16_t fps;\n")
        f.write("  const char *name;\n")
        f.write("} VideoClip;\n\n")
        f.write("const VideoClip video_clips[VIDEO_CLIP_COUNT] = {\n")
        for clip in clips:
            escaped = clip["name"].replace("\\", "\\\\").replace('"', '\\"')
            f.write(
                f'  {{ {clip["startFrame"]}, {clip["frameCount"]}, '
                f'{clip["fps"]}, "{escaped}" }},\n'
            )
        f.write("};\n\n")
        f.write('#ifdef __cplusplus\nextern "C" {\n#endif\n')
        f.write("extern const uint8_t video_mjpeg[];\n")
        f.write("#ifdef __cplusplus\n}\n#endif\n\n")
        f.write("const uint32_t video_frame_offsets[VIDEO_FRAME_COUNT + 1] PROGMEM = {\n")
        for i in range(0, len(offsets), 12):
            chunk = ", ".join(str(x) for x in offsets[i : i + 12])
            f.write(f"  {chunk},\n")
        f.write("};\n")


def install_to_sketch(mjpeg_path, header_path, sketch_dir):
    src_dir = os.path.join(sketch_dir, "src")
    os.makedirs(src_dir, exist_ok=True)
    dst_mjpeg = os.path.join(src_dir, "video.mjpeg")
    dst_header = os.path.join(sketch_dir, "video_data.h")
    dst_asm = os.path.join(src_dir, "video_blob.S")

    shutil.copy2(mjpeg_path, dst_mjpeg)
    shutil.copy2(header_path, dst_header)
    with open(dst_mjpeg, "rb") as mf:
        mjpeg_bytes = mf.read()
    digest = hashlib.sha256(mjpeg_bytes).hexdigest()[:16]
    inc_path = os.path.abspath(dst_mjpeg).replace("\\", "/")
    with open(dst_asm, "w", encoding="ascii") as f:
        # Embed hash/size comment so Arduino's incremental build always
        # re-assembles video_blob.S whenever video.mjpeg changes.
        f.write(f"/* mjpeg_bytes={len(mjpeg_bytes)} sha256={digest} */\n")
        f.write(".section .rodata\n")
        f.write(".balign 4\n")
        f.write(".global video_mjpeg\n")
        f.write("video_mjpeg:\n")
        f.write(f'    .incbin "{inc_path}"\n')
        f.write(".global video_mjpeg_end\n")
        f.write("video_mjpeg_end:\n")
    print(f"Installed to sketch: {sketch_dir}")


def _parse_clip_index(text):
    text = text.strip()
    if not re.fullmatch(r"\d+", text):
        raise ValueError(f"clip index must be a positive integer, got {text!r}")
    index = int(text)
    if index < 1:
        raise ValueError("clip index is 1-based and must be >= 1")
    return index - 1


def _parse_seconds(text, label):
    text = text.strip()
    if not re.fullmatch(r"\d+(?:\.\d+)?", text):
        raise ValueError(f"{label} must be a number of seconds, got {text!r}")
    return float(text)


def parse_clip_trim(spec):
    """Parse INDEX=DURATION or INDEX=START:DURATION.

    INDEX is 1-based. DURATION alone keeps that many seconds from 0.
    START:DURATION keeps DURATION seconds beginning at START.
    START: (empty duration) keeps from START through the end of the file.
    Returns (zero_based_index, start_sec, duration_sec_or_None).
    """
    text = spec.strip()
    if "=" not in text:
        raise ValueError("expected INDEX=DURATION or INDEX=START:DURATION")
    index_s, rest = text.split("=", 1)
    index = _parse_clip_index(index_s)
    rest = rest.strip()
    if not rest:
        raise ValueError("missing trim value")
    if ":" in rest:
        start_s, dur_s = rest.split(":", 1)
        start = _parse_seconds(start_s, "start") if start_s.strip() else 0.0
        duration = _parse_seconds(dur_s, "duration") if dur_s.strip() else None
    else:
        start = 0.0
        duration = _parse_seconds(rest, "duration")
    if start < 0:
        raise ValueError("start must be >= 0")
    if duration is not None and duration <= 0:
        raise ValueError("duration must be greater than 0")
    return index, start, duration


def parse_clip_crop(spec):
    """Parse INDEX=X,Y,SIZE or INDEX=X,Y,W,H in source pixels.

    Returns (zero_based_index, (x, y, w, h)).
    """
    text = spec.strip()
    if "=" not in text:
        raise ValueError("expected INDEX=X,Y,SIZE or INDEX=X,Y,W,H")
    index_s, rest = text.split("=", 1)
    index = _parse_clip_index(index_s)
    parts = [p.strip() for p in rest.split(",")]
    if len(parts) not in (3, 4):
        raise ValueError("expected X,Y,SIZE or X,Y,W,H")
    nums = []
    for part in parts:
        if not re.fullmatch(r"-?\d+", part):
            raise ValueError(f"crop values must be integers, got {part!r}")
        nums.append(int(part))
    if len(nums) == 3:
        x, y, size = nums
        w = h = size
    else:
        x, y, w, h = nums
    if w < 1 or h < 1:
        raise ValueError("crop width and height must be >= 1")
    return index, (x, y, w, h)


def assign_indexed_option(table, index, value, n_inputs, flag):
    if index >= n_inputs:
        raise ValueError(
            f"{flag} index {index + 1} is out of range for {n_inputs} input video(s)"
        )
    if index in table:
        raise ValueError(f"{flag} specified more than once for clip {index + 1}")
    table[index] = value


def clip_option_note(trimmed, start_sec, duration_sec, crop):
    if not trimmed and crop is None:
        return ""
    parts = []
    if trimmed:
        if duration_sec is None:
            parts.append(f"trim {start_sec:g}s-end")
        elif start_sec:
            parts.append(f"trim {start_sec:g}s+{duration_sec:g}s")
        else:
            parts.append(f"trim 0-{duration_sec:g}s")
    if crop is not None:
        x, y, w, h = crop
        if w == h:
            parts.append(f"crop {x},{y},{w}")
        else:
            parts.append(f"crop {x},{y},{w}x{h}")
    return " [" + ", ".join(parts) + "]"


def collect_clip_trims(specs, n_inputs):
    trims = {}
    for spec in specs:
        try:
            index, start, duration = parse_clip_trim(spec)
        except ValueError as exc:
            raise ValueError(f"--clip-trim {spec!r}: {exc}") from exc
        assign_indexed_option(trims, index, (start, duration), n_inputs, "--clip-trim")
    return trims


def collect_clip_crops(specs, n_inputs):
    crops = {}
    for spec in specs:
        try:
            index, box = parse_clip_crop(spec)
        except ValueError as exc:
            raise ValueError(f"--clip-crop {spec!r}: {exc}") from exc
        assign_indexed_option(crops, index, box, n_inputs, "--clip-crop")
    return crops


def parse_clip_fps(spec):
    """Parse INDEX=FPS (1-based clip index and positive integer FPS)."""
    text = spec.strip()
    if "=" not in text:
        raise ValueError("expected INDEX=FPS")
    index_s, fps_s = text.split("=", 1)
    index = _parse_clip_index(index_s)
    fps_s = fps_s.strip()
    if not re.fullmatch(r"\d+", fps_s):
        raise ValueError(f"fps must be a positive integer, got {fps_s!r}")
    fps_val = int(fps_s)
    if fps_val < 1:
        raise ValueError("fps must be >= 1")
    return index, fps_val


def collect_clip_fps(specs, n_inputs):
    fps_map = {}
    for spec in specs:
        try:
            index, fps_val = parse_clip_fps(spec)
        except ValueError as exc:
            raise ValueError(f"--clip-fps {spec!r}: {exc}") from exc
        assign_indexed_option(fps_map, index, fps_val, n_inputs, "--clip-fps")
    return fps_map


def encode_until_budget(prepared, fps, quality, max_kb, min_quality=25):
    """JPEG-encode prepared frames, dropping quality until the bundle fits.

    `prepared` holds already-resized frames. This never opens a video file.
    """
    all_jpegs = []
    clips = []
    clip_stats = []
    while True:
        all_jpegs = []
        clips = []
        clip_stats = []
        for item in prepared:
            clip_fps = item.get("fps", fps)
            clip_jpegs = encode_jpegs(item["frames"], quality)
            clips.append({
                "startFrame": len(all_jpegs),
                "frameCount": len(clip_jpegs),
                "fps": clip_fps,
                "name": item["label"],
            })
            clip_stats.append((
                item["label"],
                len(clip_jpegs),
                sum(len(j) for j in clip_jpegs),
                item["src_fps"],
                item["duration"],
                item["note"],
                clip_fps,
            ))
            all_jpegs.extend(clip_jpegs)

        total_kb = sum(len(j) for j in all_jpegs) / 1024.0
        print(
            f"Encoded {len(clips)} clip(s), {len(all_jpegs)} frames, "
            f"Q={quality} -> {total_kb:.1f} KB"
        )
        if total_kb <= max_kb or quality <= min_quality:
            break
        quality = max(min_quality, quality - 5)
    return all_jpegs, clips, clip_stats, quality


def build_parser():
    ap = argparse.ArgumentParser(description="Convert video(s) to ESP32 baseline MJPEG")
    ap.add_argument("inputs", nargs="+", help="One or more input video files (.mp4, .mov, .gif, etc.)")
    ap.add_argument("-o", "--out-dir", default=os.path.dirname(os.path.abspath(__file__)),
                    help="Output directory (default: FormattedVideos folder)")
    ap.add_argument("-n", "--name", default="video", help="Base output name (default: video)")
    ap.add_argument("--clip-names", nargs="*", default=None,
                    help="Optional display names for each input clip (defaults to sanitized filenames)")
    ap.add_argument("--clip-trim", action="append", default=None, metavar="INDEX=SPEC",
                    help="Trim one input before sampling. INDEX is the 1-based clip number. "
                         "SPEC is DURATION (seconds from 0) or START:DURATION. "
                         "START: with an empty duration keeps from START through EOF. "
                         "Repeat per clip. Example: --clip-trim 1=3 --clip-trim 2=1.5:4")
    ap.add_argument("--clip-crop", action="append", default=None, metavar="INDEX=X,Y,W,H",
                    help="Focus-crop one input in source pixels, overriding --mode for that clip. "
                         "Use X,Y,W,H or X,Y,SIZE (square). The box is clamped inside the frame, "
                         "then resized to the output dimensions. Repeat per clip. "
                         "Example: --clip-crop 1=120,40,200 --clip-crop 2=10,20,80,60")
    ap.add_argument("--clip-fps", action="append", default=None, metavar="INDEX=FPS",
                    help="Override target FPS for one 1-based clip index. Example: --clip-fps 2=4")
    ap.add_argument("--size", type=int, default=128, help="Output square size when --width/--height omitted (default: 128)")
    ap.add_argument("--width", type=int, default=None, help="Output frame width in pixels (default: --size)")
    ap.add_argument("--height", type=int, default=None, help="Output frame height in pixels (default: --size)")
    ap.add_argument("--fps", type=int, default=15, help="Default target FPS (default: 15)")
    ap.add_argument("--quality", type=int, default=75, help="Initial JPEG quality 10-95 (default: 75)")
    ap.add_argument("--min-quality", type=int, default=25, help="Lowest JPEG quality during auto-fit (default: 25)")
    ap.add_argument("--max-kb", type=int, default=2200,
                    help="Auto-lower JPEG quality if total exceeds this KB (default: 2200 for Huge APP)")
    ap.add_argument("--mode", choices=["crop", "letterbox"], default="crop",
                    help="crop = aspect-preserving center fill; letterbox = black bars (default: crop)")
    ap.add_argument("--install", action="store_true",
                    help="Also install into ../VideoPlayer/ for immediate Arduino upload")
    ap.add_argument("--sketch-dir", default=None,
                    help="Custom Arduino sketch directory for --install (default: ../VideoPlayer)")
    return ap


def main():
    ap = build_parser()
    args = ap.parse_args()

    out_w = args.size if args.width is None else args.width
    out_h = args.size if args.height is None else args.height
    if out_w < 1 or out_h < 1:
        ap.error("--width and --height must be positive integers")

    if args.clip_names is not None and len(args.clip_names) != len(args.inputs):
        ap.error("--clip-names must provide the same number of names as input videos")

    try:
        trims = collect_clip_trims(args.clip_trim or [], len(args.inputs))
        crops = collect_clip_crops(args.clip_crop or [], len(args.inputs))
        clip_fps_map = collect_clip_fps(args.clip_fps or [], len(args.inputs))
    except ValueError as exc:
        ap.error(str(exc))

    os.makedirs(args.out_dir, exist_ok=True)

    # Decode and resize each clip once. Quality retries only re-encode JPEG.
    prepared = []
    for idx, video_path in enumerate(args.inputs):
        start_sec, duration_sec = trims.get(idx, (0.0, None))
        crop = crops.get(idx)
        trimmed = idx in trims
        clip_fps = clip_fps_map.get(idx, args.fps)
        frames, src_fps, duration = decode_resized_frames(
            video_path,
            clip_fps,
            args.size,
            args.mode,
            start_sec=start_sec,
            duration_sec=duration_sec,
            crop=crop,
            trimmed=trimmed,
            width=out_w,
            height=out_h,
        )
        label = (
            args.clip_names[idx]
            if args.clip_names is not None
            else sanitize_clip_name(video_path, idx + 1)
        )
        prepared.append({
            "frames": frames,
            "label": label,
            "src_fps": src_fps,
            "duration": duration,
            "fps": clip_fps,
            "note": clip_option_note(trimmed, start_sec, duration_sec, crop),
        })

    all_jpegs, clips, clip_stats, _quality = encode_until_budget(
        prepared, args.fps, args.quality, args.max_kb, min_quality=args.min_quality
    )

    base = f"{args.name}_{out_w}x{out_h}_{args.fps}fps"
    mjpeg_path = os.path.join(args.out_dir, f"{base}.mjpeg")
    header_path = os.path.join(args.out_dir, f"{base}.h")

    write_mjpeg(mjpeg_path, all_jpegs)
    write_index_header(header_path, all_jpegs, clips, args.fps, out_w, out_h)

    if args.install:
        vp_dir = (
            os.path.abspath(args.sketch_dir)
            if args.sketch_dir
            else os.path.normpath(
                os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "VideoPlayer")
            )
        )
        install_to_sketch(mjpeg_path, header_path, vp_dir)

    total_bytes = sum(len(j) for j in all_jpegs)
    avg_frame = total_bytes / max(1, len(all_jpegs))
    for i, (label, nframes, nbytes, src_fps, duration, note, clip_fps) in enumerate(clip_stats, 1):
        print(
            f"  Clip {i} [{label}]: {duration:.2f}s @ {src_fps:.1f} fps -> "
            f"{nframes} frames @ {clip_fps} fps ({nbytes / 1024:.1f} KB){note}"
        )
    print(f"Saved:  {mjpeg_path} ({total_bytes / 1024:.1f} KB, avg {avg_frame:.0f} B/frame)")
    print(f"Saved:  {header_path} ({os.path.getsize(header_path) / 1024:.1f} KB)")


if __name__ == "__main__":
    main()
