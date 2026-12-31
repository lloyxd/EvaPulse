#!/usr/bin/env python3
"""Compile the host scene renderer and stitch 8 iconic TotoroBuddy frames.

Builds TotoroBuddy/tools/render_scene_snapshots.cpp in a TemporaryDirectory,
renders 8 mid-action 320x240 scenes from the real sprites.rle pack, then
writes a labeled 4x2 PNG to TotoroBuddy/preview_out/scenes_gallery.png.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
REPO_ROOT = BUDDY_DIR.parent
RENDER_SRC = TOOLS_DIR / "render_scene_snapshots.cpp"
RLE_PATH = BUDDY_DIR / "src" / "sprites.rle"
OUT_DIR = BUDDY_DIR / "preview_out"
GALLERY_PATH = OUT_DIR / "scenes_gallery.png"

SCENE_LABELS = (
    "PARADE",
    "UMBRELLA RAIN",
    "BELLY BOUNCE",
    "SEED DANCE",
    "EARTHQUAKE",
    "PEEKABOO CHAIN",
    "UPSIDE-DOWN FLOAT",
    "COZY NAP",
)

FRAME_W = 320
FRAME_H = 240
COLS = 4
ROWS = 2
LABEL_H = 28
PAD = 10
BG = (18, 22, 20)
LABEL_BG = (28, 36, 32)
LABEL_FG = (236, 244, 230)
MIN_UNIQUE = 8


def run_cmd(args: list[str], cwd: Path, timeout: float) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        args,
        cwd=str(cwd),
        text=True,
        capture_output=True,
        timeout=timeout,
        check=False,
    )


def compile_renderer(tmpdir: Path) -> Path:
    exe = tmpdir / ("render_scene_snapshots.exe" if os.name == "nt" else "render_scene_snapshots")
    cmd = [
        "g++",
        "-std=c++17",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        "TotoroBuddy",
        str(RENDER_SRC.relative_to(REPO_ROOT)),
        "-o",
        str(exe),
    ]
    compiled = run_cmd(cmd, REPO_ROOT, timeout=120)
    if compiled.returncode != 0:
        detail = (compiled.stdout or "") + (compiled.stderr or "")
        raise RuntimeError(detail.strip() or "g++ compile failed")
    return exe


def render_scenes(exe: Path, ppm_dir: Path) -> None:
    ran = run_cmd(
        [str(exe), str(ppm_dir), str(RLE_PATH)],
        REPO_ROOT,
        timeout=120,
    )
    output = (ran.stdout or "") + (ran.stderr or "")
    if output.strip():
        print(output.rstrip())
    if ran.returncode != 0:
        raise RuntimeError(output.strip() or "render_scene_snapshots failed")


def load_scene_frames(ppm_dir: Path) -> list[Image.Image]:
    frames: list[Image.Image] = []
    for i in range(len(SCENE_LABELS)):
        path = ppm_dir / f"scene_{i}.ppm"
        if not path.is_file():
            raise RuntimeError(f"missing rendered frame: {path}")
        img = Image.open(path).convert("RGB")
        if img.size != (FRAME_W, FRAME_H):
            raise RuntimeError(f"{path.name} size {img.size} != {(FRAME_W, FRAME_H)}")
        colors = img.getcolors(maxcolors=FRAME_W * FRAME_H)
        unique = 0 if colors is None else len(colors)
        if unique < MIN_UNIQUE:
            raise RuntimeError(f"{path.name} is blank/near-blank (unique={unique})")
        frames.append(img)
    return frames


def stitch_gallery(frames: list[Image.Image]) -> Image.Image:
    cell_w = FRAME_W
    cell_h = FRAME_H + LABEL_H
    width = PAD + COLS * (cell_w + PAD)
    height = PAD + ROWS * (cell_h + PAD)
    canvas = Image.new("RGB", (width, height), BG)
    draw = ImageDraw.Draw(canvas)
    try:
        font = ImageFont.truetype("arial.ttf", 16)
    except OSError:
        font = ImageFont.load_default()

    for i, frame in enumerate(frames):
        col = i % COLS
        row = i // COLS
        x = PAD + col * (cell_w + PAD)
        y = PAD + row * (cell_h + PAD)
        draw.rectangle((x, y, x + cell_w - 1, y + LABEL_H - 1), fill=LABEL_BG)
        label = SCENE_LABELS[i]
        bbox = draw.textbbox((0, 0), label, font=font)
        tw = bbox[2] - bbox[0]
        th = bbox[3] - bbox[1]
        tx = x + max(6, (cell_w - tw) // 2)
        ty = y + max(2, (LABEL_H - th) // 2)
        draw.text((tx, ty), label, fill=LABEL_FG, font=font)
        canvas.paste(frame, (x, y + LABEL_H))
    return canvas


def main() -> int:
    if not RENDER_SRC.is_file():
        print(f"FAIL: missing {RENDER_SRC}", file=sys.stderr)
        return 1
    if not RLE_PATH.is_file():
        print(f"FAIL: missing {RLE_PATH}", file=sys.stderr)
        return 1

    try:
        with tempfile.TemporaryDirectory(prefix="totoro_scene_gallery_") as tmp:
            tmpdir = Path(tmp)
            ppm_dir = tmpdir / "ppm"
            ppm_dir.mkdir()
            exe = compile_renderer(tmpdir)
            render_scenes(exe, ppm_dir)
            frames = load_scene_frames(ppm_dir)
            gallery = stitch_gallery(frames)
            OUT_DIR.mkdir(parents=True, exist_ok=True)
            gallery.save(GALLERY_PATH, format="PNG")
    except Exception as exc:  # noqa: BLE001 - CLI tool reports any failure
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1

    if not GALLERY_PATH.is_file() or GALLERY_PATH.stat().st_size <= 0:
        print(f"FAIL: gallery not written: {GALLERY_PATH}", file=sys.stderr)
        return 1

    print(f"GALLERY_OK path={GALLERY_PATH} scenes={len(SCENE_LABELS)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
