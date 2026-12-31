#!/usr/bin/env python3
"""Benchmark packed TotoroBuddy sprites.rle against raw RGBA / RGB565 frames.

Reads sprites_meta.h + src/sprites.rle, reports per-character and per-animation
compression, average bytes/frame, the five largest animations, and verifies that
every frame offset sits inside the blob.
"""

from __future__ import annotations

import argparse
import re
import struct
import sys
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
DEFAULT_META = BUDDY_DIR / "sprites_meta.h"
DEFAULT_RLE = BUDDY_DIR / "src" / "sprites.rle"

CHAR_NAMES = ("big", "chu", "chibi")
ANIM_SLOT_NAMES = (
    "ANIM_IDLE",
    "ANIM_WALK",
    "ANIM_SIT",
    "ANIM_GRAB",
    "ANIM_FALL",
    "ANIM_LAND",
    "ANIM_PEEK",
    "ANIM_REACT",
    "ANIM_SLEEP",
    "ANIM_CURIOUS_INSPECT",
    "ANIM_CURIOUS_SCAN",
    "ANIM_JUMP_PRIMARY",
    "ANIM_JUMP_LEAF_DELAY",
    "ANIM_JUMP_LEAF_GRAB",
    "ANIM_PLAY_A",
    "ANIM_PLAY_B",
    "ANIM_PLAY_C",
    "ANIM_PLAY_D",
    "ANIM_WIND_FLOAT",
    "ANIM_PEEKABOO",
    "ANIM_LEAF_CHASE",
    "ANIM_SPECIAL_A",
    "ANIM_SPECIAL_B",
    "ANIM_SEED_DANCE",
    "ANIM_SPIN_DIZZY",
)


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Benchmark TotoroBuddy packed sprite compression")
    p.add_argument("--meta", type=Path, default=DEFAULT_META, help="Path to sprites_meta.h")
    p.add_argument("--rle", type=Path, default=DEFAULT_RLE, help="Path to sprites.rle")
    return p.parse_args(argv)


def _parse_int_list(text: str) -> List[int]:
    return [int(tok, 0) for tok in re.findall(r"0x[0-9A-Fa-f]+|\d+", text)]


def parse_sprites_meta(path: Path) -> dict:
    text = path.read_text(encoding="utf-8")

    def grab(name: str) -> int:
        m = re.search(rf"{name}\s*=\s*(\d+)", text)
        if not m:
            raise ValueError(f"Missing {name} in {path}")
        return int(m.group(1))

    pal_m = re.search(r"sprites_palette\[[^\]]*\]\s*=\s*\{(.*?)\};", text, re.S)
    chars_m = re.search(r"sprites_chars\[CHAR_COUNT\]\s*=\s*\{(.*?)\};", text, re.S)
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
    slot_count = len(ANIM_SLOT_NAMES)
    if len(anim_rows) != len(chars) * slot_count:
        raise ValueError(
            f"Expected {len(chars) * slot_count} anim descriptors, got {len(anim_rows)}"
        )
    anims: List[List[dict]] = []
    for c in range(len(chars)):
        row = []
        for s in range(slot_count):
            nums = anim_rows[c * slot_count + s]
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

    frames = []
    for block in re.findall(r"\{([^{}]+)\}", frames_m.group(1)):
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

    total_frames = grab("SPRITES_TOTAL_FRAMES")
    total_bytes = grab("SPRITES_TOTAL_BYTES")
    if len(frames) != total_frames:
        raise ValueError(f"Frame table has {len(frames)} entries, expected {total_frames}")

    return {
        "total_bytes": total_bytes,
        "total_frames": total_frames,
        "palette_total": grab("SPRITES_PALETTE_TOTAL"),
        "palette": palette,
        "chars": chars,
        "anims": anims,
        "frames": frames,
    }


def frame_span(frames: Sequence[dict], index: int, blob_len: int) -> Tuple[int, int]:
    start = int(frames[index]["data_offset"])
    if index + 1 < len(frames):
        end = int(frames[index + 1]["data_offset"])
    else:
        end = blob_len
    if end < start:
        end = start
    return start, end


def verify_frame_bounds(meta: dict, blob: bytes) -> List[str]:
    errors: List[str] = []
    frames = meta["frames"]
    blob_len = len(blob)
    if blob_len != meta["total_bytes"]:
        errors.append(
            f"sprites.rle size {blob_len} != SPRITES_TOTAL_BYTES {meta['total_bytes']}"
        )

    for i, fr in enumerate(frames):
        off = int(fr["data_offset"])
        row_table_off = int(fr["row_table_off"])
        bw = int(fr["bbox_w"])
        bh = int(fr["bbox_h"])
        if off < 0 or off > blob_len:
            errors.append(f"frame {i}: data_offset {off} outside blob 0..{blob_len}")
            continue
        if bw == 0 or bh == 0:
            continue
        table_at = off + row_table_off
        table_end = table_at + bh * 2
        if table_at < 0 or table_end > blob_len:
            errors.append(
                f"frame {i}: row table [{table_at}, {table_end}) outside blob {blob_len}"
            )
            continue
        start, end = frame_span(frames, i, blob_len)
        if end > blob_len:
            errors.append(f"frame {i}: span end {end} > blob {blob_len}")
        for y in range(bh):
            row_rel = struct.unpack_from("<H", blob, table_at + y * 2)[0]
            row_at = off + row_rel
            if row_at < off or row_at >= blob_len:
                errors.append(
                    f"frame {i} row {y}: row offset {row_rel} -> {row_at} out of bounds"
                )
                break
            if end > start and row_at >= end:
                errors.append(
                    f"frame {i} row {y}: row offset {row_at} past frame end {end}"
                )
                break
    return errors


def ratio(raw: int, packed: int) -> float:
    if packed <= 0:
        return 0.0
    return raw / packed


def fmt_bytes(n: int) -> str:
    return f"{n:,}"


def unique_frame_indices(anims_for_char: Sequence[dict], frame_count: int) -> List[int]:
    seen = set()
    ordered: List[int] = []
    for anim in anims_for_char:
        start = int(anim["start_frame"])
        count = int(anim["frame_count"])
        for i in range(start, start + count):
            if 0 <= i < frame_count and i not in seen:
                seen.add(i)
                ordered.append(i)
    return ordered


def packed_bytes_for_frames(meta: dict, indices: Sequence[int], blob_len: int) -> int:
    total = 0
    frames = meta["frames"]
    for i in indices:
        start, end = frame_span(frames, i, blob_len)
        total += max(0, end - start)
    return total


def run_benchmark(meta_path: Path, rle_path: Path) -> int:
    meta = parse_sprites_meta(meta_path)
    blob = rle_path.read_bytes()
    blob_len = len(blob)
    errors = verify_frame_bounds(meta, blob)

    print("TotoroBuddy sprite compression benchmark")
    print(f"  meta : {meta_path}")
    print(f"  rle  : {rle_path}  ({fmt_bytes(blob_len)} bytes)")
    print(f"  frames={meta['total_frames']}  palette={meta['palette_total']} RGB565 entries")
    print()

    header = (
        f"{'scope':<28} {'frames':>6} {'rawRGBA':>10} {'raw565':>10} "
        f"{'packed':>10} {'vsRGBA':>8} {'vs565':>8} {'B/frame':>8}"
    )
    print(header)
    print("-" * len(header))

    anim_rows: List[Tuple[int, str, int, int]] = []
    grand_rgba = 0
    grand_565 = 0
    grand_packed_unique = 0
    grand_frames_unique = 0

    for c, ch in enumerate(meta["chars"]):
        name = CHAR_NAMES[c] if c < len(CHAR_NAMES) else f"char{c}"
        fw = int(ch["frame_w"])
        fh = int(ch["frame_h"])
        rgba_one = fw * fh * 4
        rgb_one = fw * fh * 2
        uniq = unique_frame_indices(meta["anims"][c], meta["total_frames"])
        packed = packed_bytes_for_frames(meta, uniq, blob_len)
        n = len(uniq)
        rgba = rgba_one * n
        rgb = rgb_one * n
        avg = (packed / n) if n else 0.0
        print(
            f"{'char ' + name:<28} {n:6d} {fmt_bytes(rgba):>10} {fmt_bytes(rgb):>10} "
            f"{fmt_bytes(packed):>10} {ratio(rgba, packed):7.2f}x {ratio(rgb, packed):7.2f}x "
            f"{avg:8.1f}"
        )
        grand_rgba += rgba
        grand_565 += rgb
        grand_packed_unique += packed
        grand_frames_unique += n

        for s, anim in enumerate(meta["anims"][c]):
            start = int(anim["start_frame"])
            count = int(anim["frame_count"])
            indices = [i for i in range(start, start + count) if 0 <= i < meta["total_frames"]]
            packed_a = packed_bytes_for_frames(meta, indices, blob_len)
            n_a = len(indices)
            rgba_a = rgba_one * n_a
            rgb_a = rgb_one * n_a
            avg_a = (packed_a / n_a) if n_a else 0.0
            slot = ANIM_SLOT_NAMES[s] if s < len(ANIM_SLOT_NAMES) else f"slot{s}"
            label = f"{name}/{slot}"
            print(
                f"  {label:<26} {n_a:6d} {fmt_bytes(rgba_a):>10} {fmt_bytes(rgb_a):>10} "
                f"{fmt_bytes(packed_a):>10} {ratio(rgba_a, packed_a):7.2f}x "
                f"{ratio(rgb_a, packed_a):7.2f}x {avg_a:8.1f}"
            )
            anim_rows.append((packed_a, label, n_a, rgba_a))

    print("-" * len(header))
    avg_all = (grand_packed_unique / grand_frames_unique) if grand_frames_unique else 0.0
    print(
        f"{'ALL unique frames':<28} {grand_frames_unique:6d} {fmt_bytes(grand_rgba):>10} "
        f"{fmt_bytes(grand_565):>10} {fmt_bytes(grand_packed_unique):>10} "
        f"{ratio(grand_rgba, grand_packed_unique):7.2f}x "
        f"{ratio(grand_565, grand_packed_unique):7.2f}x {avg_all:8.1f}"
    )
    print()
    print(f"Average packed bytes/frame: {avg_all:.2f}")
    print(
        f"Overall compression: RGBA {ratio(grand_rgba, grand_packed_unique):.2f}x   "
        f"RGB565 {ratio(grand_565, grand_packed_unique):.2f}x"
    )
    print()
    print("Top-5 largest animations (packed RLE bytes):")
    for packed_a, label, n_a, _rgba in sorted(anim_rows, key=lambda r: r[0], reverse=True)[:5]:
        print(f"  {label:<28} {fmt_bytes(packed_a):>10} bytes  ({n_a} frames)")

    print()
    if errors:
        print(f"BOUNDS FAIL: {len(errors)} problem(s)")
        for err in errors[:20]:
            print(f"  - {err}")
        if len(errors) > 20:
            print(f"  ... {len(errors) - 20} more")
        return 1

    print(
        f"BOUNDS OK: 100% of {meta['total_frames']} frame offsets are within "
        f"the {fmt_bytes(blob_len)}-byte blob"
    )
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    try:
        return run_benchmark(args.meta, args.rle)
    except Exception as exc:  # noqa: BLE001
        print(f"benchmark_sprites.py failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
