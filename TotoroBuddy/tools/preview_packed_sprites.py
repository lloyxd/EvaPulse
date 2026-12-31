#!/usr/bin/env python3
"""Decode packed TotoroBuddy sprites.rle back to PNG contact sheets."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
sys.path.insert(0, str(TOOLS_DIR))

from export_linkclick_sprites import (  # noqa: E402
    ANIM_SLOT_COUNT,
    ANIM_SLOT_NAMES,
    decode_frame_rle,
    rgb565_be_to_rgb888,
)

DEFAULT_META = BUDDY_DIR / "sprites_meta.h"
DEFAULT_RLE = BUDDY_DIR / "src" / "sprites.rle"
DEFAULT_OUT = BUDDY_DIR / "preview_out"

CHAR_NAMES = ("big", "chu", "chibi")


def _parse_int_list(text: str) -> list[int]:
    return [int(tok, 0) for tok in re.findall(r"0x[0-9A-Fa-f]+|\d+", text)]


def parse_sprites_meta(path: Path) -> dict:
    text = path.read_text(encoding="utf-8")

    def grab_define(name: str) -> int:
        m = re.search(rf"{name}\s*=\s*(\d+)", text)
        if not m:
            raise ValueError(f"Missing {name} in {path}")
        return int(m.group(1))

    pal_m = re.search(
        r"sprites_palette\[[^\]]*\]\s*=\s*\{(.*?)\};", text, re.S
    )
    chars_m = re.search(
        r"sprites_chars\[CHAR_COUNT\]\s*=\s*\{(.*?)\};", text, re.S
    )
    anims_m = re.search(
        r"sprites_anims\[CHAR_COUNT\]\[ANIM_SLOT_COUNT\]\s*=\s*\{(.*?)\n\};",
        text,
        re.S,
    )
    frames_m = re.search(
        r"sprites_frames\[SPRITES_TOTAL_FRAMES\]\s*=\s*\{(.*?)\};", text, re.S
    )
    if not (pal_m and chars_m and anims_m and frames_m):
        raise ValueError(f"Failed to parse packed tables from {path}")

    palette = _parse_int_list(pal_m.group(1))
    char_nums = _parse_int_list(chars_m.group(1))
    if len(char_nums) % 7 != 0:
        raise ValueError("sprites_chars field count is not a multiple of 7")
    chars = []
    for i in range(0, len(char_nums), 7):
        chars.append(
            {
                "frame_w": char_nums[i],
                "frame_h": char_nums[i + 1],
                "foot_y": char_nums[i + 2],
                "body_half_w": char_nums[i + 3],
                "body_h": char_nums[i + 4],
                "palette_len": char_nums[i + 5],
                "palette_off": char_nums[i + 6],
            }
        )

    anim_blocks = re.findall(r"\{([^{}]+)\}", anims_m.group(1))
    anim_rows = [_parse_int_list(block) for block in anim_blocks]
    if len(anim_rows) != len(chars) * ANIM_SLOT_COUNT:
        raise ValueError(
            f"Expected {len(chars) * ANIM_SLOT_COUNT} anim descriptors, got {len(anim_rows)}"
        )
    anims = []
    for c in range(len(chars)):
        row = []
        for s in range(ANIM_SLOT_COUNT):
            nums = anim_rows[c * ANIM_SLOT_COUNT + s]
            if len(nums) < 6:
                raise ValueError("PackedAnimDesc is missing fields")
            row.append(
                {
                    "start_frame": nums[0],
                    "frame_count": nums[1],
                    "fps_x2": nums[2],
                    "loop": nums[3],
                    "directional": nums[4],
                    "chain_next": nums[5],
                }
            )
        anims.append(row)

    frame_blocks = re.findall(r"\{([^{}]+)\}", frames_m.group(1))
    frames = []
    for block in frame_blocks:
        nums = _parse_int_list(block)
        if len(nums) < 6:
            raise ValueError("PackedFrameDesc is missing fields")
        frames.append(
            {
                "data_offset": nums[0],
                "row_table_off": nums[1],
                "bbox_x": nums[2],
                "bbox_y": nums[3],
                "bbox_w": nums[4],
                "bbox_h": nums[5],
            }
        )

    total_frames = grab_define("SPRITES_TOTAL_FRAMES")
    if len(frames) != total_frames:
        raise ValueError(f"Frame table length {len(frames)} != {total_frames}")

    return {
        "total_bytes": grab_define("SPRITES_TOTAL_BYTES"),
        "total_frames": total_frames,
        "palette_total": grab_define("SPRITES_PALETTE_TOTAL"),
        "palette": palette,
        "chars": chars,
        "anims": anims,
        "frames": frames,
    }


def indexed_to_rgba(
    indexed: np.ndarray,
    palette: list[int],
    palette_off: int,
    palette_len: int,
) -> np.ndarray:
    h, w = indexed.shape
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    for y in range(h):
        for x in range(w):
            idx = int(indexed[y, x])
            if idx == 0:
                continue
            if idx >= palette_len:
                raise ValueError(f"Color index {idx} exceeds palette_len {palette_len}")
            be = palette[palette_off + idx]
            r, g, b = rgb565_be_to_rgb888(be)
            rgba[y, x] = (r, g, b, 255)
    return rgba


def decode_full_frame(blob: bytes, meta: dict, char_id: int, frame_index: int) -> np.ndarray:
    ch = meta["chars"][char_id]
    fr = meta["frames"][frame_index]
    canvas = np.zeros((ch["frame_h"], ch["frame_w"], 4), dtype=np.uint8)
    if fr["bbox_w"] == 0 or fr["bbox_h"] == 0:
        return canvas
    indexed = decode_frame_rle(
        blob,
        fr["data_offset"],
        fr["bbox_w"],
        fr["bbox_h"],
        fr["row_table_off"],
    )
    rgba = indexed_to_rgba(indexed, meta["palette"], ch["palette_off"], ch["palette_len"])
    y0 = fr["bbox_y"]
    x0 = fr["bbox_x"]
    canvas[y0 : y0 + fr["bbox_h"], x0 : x0 + fr["bbox_w"]] = rgba
    return canvas


def _contact_sheet(frames: list[np.ndarray], cols: int = 8, pad: int = 2) -> Image.Image:
    if not frames:
        return Image.new("RGBA", (1, 1), (0, 0, 0, 0))
    h, w = frames[0].shape[:2]
    rows = (len(frames) + cols - 1) // cols
    sheet = Image.new(
        "RGBA",
        (cols * (w + pad) + pad, rows * (h + pad) + pad),
        (32, 32, 40, 255),
    )
    for i, fr in enumerate(frames):
        r, c = divmod(i, cols)
        tile = Image.fromarray(fr, "RGBA")
        sheet.paste(tile, (pad + c * (w + pad), pad + r * (h + pad)), tile)
    return sheet


def preview(
    meta_path: Path = DEFAULT_META,
    rle_path: Path = DEFAULT_RLE,
    out_dir: Path = DEFAULT_OUT,
) -> int:
    meta = parse_sprites_meta(meta_path)
    blob = rle_path.read_bytes()
    if len(blob) != meta["total_bytes"]:
        raise ValueError(
            f"Blob size {len(blob)} != SPRITES_TOTAL_BYTES {meta['total_bytes']}"
        )
    if len(meta["palette"]) != meta["palette_total"]:
        raise ValueError("Palette length mismatch")

    out_dir.mkdir(parents=True, exist_ok=True)
    errors = 0
    decoded_frames = 0

    for char_id, char_name in enumerate(CHAR_NAMES):
        unique_indices: list[int] = []
        seen = set()
        for slot in range(ANIM_SLOT_COUNT):
            anim = meta["anims"][char_id][slot]
            slot_frames = []
            for fi in range(anim["frame_count"]):
                idx = anim["start_frame"] + fi
                try:
                    canvas = decode_full_frame(blob, meta, char_id, idx)
                except Exception as exc:  # noqa: BLE001
                    errors += 1
                    print(f"DECODE ERROR {char_name} slot {slot} frame {fi}: {exc}")
                    continue
                decoded_frames += 1
                slot_frames.append(canvas)
                if idx not in seen:
                    seen.add(idx)
                    unique_indices.append(idx)
            if slot_frames:
                sheet = _contact_sheet(slot_frames, cols=min(8, len(slot_frames)))
                slot_name = ANIM_SLOT_NAMES[slot].lower()
                sheet.save(out_dir / f"{char_name}_{slot:02d}_{slot_name}.png")

        unique_canvases = []
        for idx in unique_indices:
            unique_canvases.append(decode_full_frame(blob, meta, char_id, idx))
        _contact_sheet(unique_canvases, cols=8).save(out_dir / f"{char_name}_all.png")

    print(f"Decoded {decoded_frames} animation frames with {errors} errors")
    print(f"Wrote contact sheets to {out_dir}")
    return 1 if errors else 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--meta", type=Path, default=DEFAULT_META)
    parser.add_argument("--rle", type=Path, default=DEFAULT_RLE)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args(argv)
    return preview(args.meta, args.rle, args.out)


if __name__ == "__main__":
    sys.exit(main())
