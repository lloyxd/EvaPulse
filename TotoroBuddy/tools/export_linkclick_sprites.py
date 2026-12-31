#!/usr/bin/env python3
"""Export LinkClick Totoro cel strips into row-indexed RLE blobs for TotoroBuddy."""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable

import numpy as np
from PIL import Image

# ---------------------------------------------------------------------------
# Paths / canonical sizes
# ---------------------------------------------------------------------------

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
DEFAULT_SOURCE = Path(r"C:\Users\const\Documents\GitProjects\LinkClick\characters")
DEFAULT_META = BUDDY_DIR / "sprites_meta.h"
DEFAULT_RLE = BUDDY_DIR / "src" / "sprites.rle"
DEFAULT_BLOB_S = BUDDY_DIR / "src" / "sprites_blob.S"

ALPHA_OPAQUE_MIN = 96
PALETTE_MAX_OPAQUE = 200
MAX_BLOB_BYTES = 1600 * 1024

CHAR_SPECS = (
    {
        "id": "CHAR_BIG",
        "folder": "totoro_cel",
        "frame_w": 116,
        "frame_h": 116,
        "slot_strips": {
            0: "idle",
            1: "walk",
            2: "sit",
            3: "grab",
            4: "fall",
            5: "land",
            6: "peek",
            7: "react",
            8: "sleep",
            9: "curious_inspect",
            10: "curious_scan",
            11: "bus_stop_jump",
            12: "jump_leaf_delay",
            13: "jump_leaf_grab",
            14: "umbrella_wonder",
            15: "umbrella_giggle",
            16: "umbrella_spin",
            17: "umbrella_balance",
            18: "umbrella_wind",
            19: "umbrella_peekaboo",
            20: "spin_hover",
            21: "roar_laugh",
            22: "belly_yawn",
            23: "seed_dance",
            24: "spin_hover",
        },
    },
    {
        "id": "CHAR_CHU",
        "folder": "chu_totoro_cel",
        "frame_w": 88,
        "frame_h": 88,
        "slot_strips": {
            0: "idle",
            1: "walk",
            2: "sit",
            3: "grab",
            4: "fall",
            5: "land",
            6: "peek",
            7: "react",
            8: "sleep",
            9: "curious_inspect",
            10: "curious_scan",
            11: "kid_jump",
            12: "jump_leaf_delay",
            13: "jump_leaf_grab",
            14: "ball_dribble",
            15: "ball_toss",
            16: "ball_balance",
            17: "ball_kick",
            18: "leaf_parachute",
            19: "leaf_hat",
            20: "leaf_chase",
            21: "ocarina_jig",
            22: "leaf_fan",
            23: "seed_dance",
            24: "dizzy_spin",
        },
    },
    {
        "id": "CHAR_CHIBI",
        "folder": "chibi_totoro_cel",
        "frame_w": 68,
        "frame_h": 68,
        "slot_strips": {
            0: "idle",
            1: "walk",
            2: "sit",
            3: "grab",
            4: "fall",
            5: "land",
            6: "peek",
            7: "react",
            8: "sleep",
            9: "curious_inspect",
            10: "curious_scan",
            11: "boing_hop",
            12: "jump_leaf_delay",
            13: "jump_leaf_grab",
            14: "ball_push",
            15: "ball_balance",
            16: "ball_boop",
            17: "ball_kick",
            18: "leaf_helicopter",
            19: "leaf_peekaboo",
            20: "leaf_chase",
            21: "acorn_juggle",
            22: "leaf_cushion",
            23: "seed_dance",
            24: "invisible_pop",
        },
    },
)

ANIM_SLOT_COUNT = 25
ANIM_IDLE = 0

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


# ---------------------------------------------------------------------------
# Codec helpers (imported by tests and the preview decoder)
# ---------------------------------------------------------------------------

def rgb888_to_rgb565_be(r: int, g: int, b: int) -> int:
    """Pack RGB888 into a little-endian uint16 whose bytes are big-endian RGB565."""
    c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return ((c >> 8) & 0xFF) | ((c & 0xFF) << 8)


def rgb565_be_to_rgb888(be: int) -> tuple[int, int, int]:
    c = ((be >> 8) & 0xFF) | ((be & 0xFF) << 8)
    r = (c >> 8) & 0xF8
    g = (c >> 3) & 0xFC
    b = (c << 3) & 0xF8
    return r, g, b


def tight_bbox(indexed: np.ndarray) -> tuple[int, int, int, int]:
    """Return (x, y, w, h) of opaque pixels. Empty frames yield (0, 0, 0, 0)."""
    opaque = indexed != 0
    if not np.any(opaque):
        return 0, 0, 0, 0
    rows = np.any(opaque, axis=1)
    cols = np.any(opaque, axis=0)
    y0 = int(np.argmax(rows))
    y1 = int(len(rows) - np.argmax(rows[::-1]))
    x0 = int(np.argmax(cols))
    x1 = int(len(cols) - np.argmax(cols[::-1]))
    return x0, y0, x1 - x0, y1 - y0


def encode_row_rle(pixels: Iterable[int]) -> bytes:
    """Encode one bbox row. Trailing transparent pixels are omitted before 0x00."""
    pix = [int(p) for p in pixels]
    n = len(pix)
    out = bytearray()
    x = 0
    while x < n:
        if pix[x] == 0:
            run = 1
            while x + run < n and pix[x + run] == 0 and run < 127:
                run += 1
            if x + run >= n:
                break
            out.append(run)
            x += run
            continue

        ident = 1
        color = pix[x]
        while x + ident < n and pix[x + ident] == color and ident < 64:
            ident += 1
        if ident >= 2:
            out.append(0x80 + ident - 1)
            out.append(color)
            x += ident
            continue

        lit: list[int] = []
        while x < n and pix[x] != 0 and len(lit) < 64:
            look = 1
            c = pix[x]
            while x + look < n and pix[x + look] == c and look < 64:
                look += 1
            if look >= 2 and lit:
                break
            if look >= 2 and not lit:
                break
            lit.append(c)
            x += 1
        if not lit:
            # Identical run of length >= 2 handled above; length 1 falls here only
            # if the look-ahead path broke immediately. Emit a 1-pixel solid.
            out.append(0x80)
            out.append(pix[x])
            x += 1
            continue
        out.append(0xC0 + len(lit) - 1)
        out.extend(lit)
    out.append(0x00)
    return bytes(out)


def decode_row_rle(data: bytes, offset: int, width: int) -> tuple[list[int], int]:
    """Decode one row. Returns (pixels, next_offset). Raises ValueError on bad streams."""
    pixels = [0] * width
    x = 0
    i = offset
    n = len(data)
    while True:
        if i >= n:
            raise ValueError("RLE row truncated before end marker")
        op = data[i]
        i += 1
        if op == 0x00:
            break
        if 0x01 <= op <= 0x7F:
            x += op
            if x > width:
                raise ValueError("RLE skip overruns row width")
            continue
        if 0x80 <= op <= 0xBF:
            count = (op - 0x80) + 1
            if i >= n:
                raise ValueError("RLE solid run missing color index")
            color = data[i]
            i += 1
            if color == 0:
                raise ValueError("RLE solid run used transparent index 0")
            if x + count > width:
                raise ValueError("RLE solid run overruns row width")
            for k in range(count):
                pixels[x + k] = color
            x += count
            continue
        if 0xC0 <= op <= 0xFF:
            count = (op - 0xC0) + 1
            if i + count > n:
                raise ValueError("RLE literal run truncated")
            if x + count > width:
                raise ValueError("RLE literal run overruns row width")
            for k in range(count):
                pixels[x + k] = data[i + k]
            i += count
            x += count
            continue
        raise ValueError(f"Unknown RLE opcode 0x{op:02X}")
    return pixels, i


def encode_frame_rle(indexed: np.ndarray) -> tuple[bytes, tuple[int, int, int, int]]:
    """Encode a full canonical indexed frame. Returns (blob, bbox)."""
    bbox_x, bbox_y, bbox_w, bbox_h = tight_bbox(indexed)
    if bbox_w == 0 or bbox_h == 0:
        return b"", (0, 0, 0, 0)

    crop = indexed[bbox_y : bbox_y + bbox_h, bbox_x : bbox_x + bbox_w]
    rows = [encode_row_rle(crop[y, :]) for y in range(bbox_h)]
    table_bytes = bbox_h * 2
    offsets: list[int] = []
    cursor = table_bytes
    body = bytearray()
    for row in rows:
        offsets.append(cursor)
        body.extend(row)
        cursor += len(row)
        if cursor > 0xFFFF:
            raise ValueError("Frame RLE exceeds 16-bit row offset range")
    table = b"".join(struct.pack("<H", off) for off in offsets)
    return table + bytes(body), (bbox_x, bbox_y, bbox_w, bbox_h)


def decode_frame_rle(
    blob: bytes,
    data_offset: int,
    bbox_w: int,
    bbox_h: int,
    row_table_off: int = 0,
) -> np.ndarray:
    """Decode one packed frame into a bbox_h x bbox_w indexed array."""
    if bbox_w == 0 or bbox_h == 0:
        return np.zeros((0, 0), dtype=np.uint8)
    table_at = data_offset + row_table_off
    frame = np.zeros((bbox_h, bbox_w), dtype=np.uint8)
    for y in range(bbox_h):
        off_pos = table_at + y * 2
        if off_pos + 2 > len(blob):
            raise ValueError("Row table truncated")
        row_rel = struct.unpack_from("<H", blob, off_pos)[0]
        pixels, _ = decode_row_rle(blob, data_offset + row_rel, bbox_w)
        frame[y, :] = pixels
    return frame


def downsample_premultiplied(frame: Image.Image, width: int, height: int) -> np.ndarray:
    """High-quality premultiplied-alpha resize. Returns RGBA uint8 after un-premultiply."""
    src = np.asarray(frame.convert("RGBA"), dtype=np.float32)
    alpha = src[..., 3:4]
    premul_rgb = src[..., :3] * (alpha / 255.0)
    premul = np.concatenate([premul_rgb, alpha], axis=-1)
    premul_u8 = np.clip(np.rint(premul), 0, 255).astype(np.uint8)
    resized = Image.fromarray(premul_u8, "RGBA").resize(
        (width, height), Image.Resampling.LANCZOS
    )
    out = np.asarray(resized, dtype=np.float32)
    a = out[..., 3]
    rgb = out[..., :3]
    nz = a > 0.5
    rgb = rgb.copy()
    rgb[nz] = np.clip(rgb[nz] * 255.0 / a[nz, None], 0.0, 255.0)
    rgba = np.zeros((height, width, 4), dtype=np.uint8)
    rgba[..., :3] = np.clip(np.rint(rgb), 0, 255).astype(np.uint8)
    rgba[..., 3] = np.clip(np.rint(a), 0, 255).astype(np.uint8)
    return rgba


def threshold_opaque(rgba: np.ndarray, min_alpha: int = ALPHA_OPAQUE_MIN) -> np.ndarray:
    """Return a boolean mask of pixels treated as opaque."""
    return rgba[..., 3] >= min_alpha


# ---------------------------------------------------------------------------
# Character packing
# ---------------------------------------------------------------------------

@dataclass
class PackedFrame:
    data_offset: int
    row_table_off: int
    bbox_x: int
    bbox_y: int
    bbox_w: int
    bbox_h: int


@dataclass
class PackedAnim:
    start_frame: int
    frame_count: int
    fps_x2: int
    loop: int
    directional: int
    chain_next: int


@dataclass
class PackedChar:
    frame_w: int
    frame_h: int
    foot_y: int
    body_half_w: int
    body_h: int
    palette_len: int
    palette_off: int
    blob_bytes: int = 0


@dataclass
class ExportResult:
    blob: bytes
    palette: list[int]
    chars: list[PackedChar]
    anims: list[list[PackedAnim]]
    frames: list[PackedFrame]
    sha256: str
    per_char_bytes: list[int] = field(default_factory=list)


def _load_character_json(folder: Path) -> dict:
    with (folder / "character.json").open("r", encoding="utf-8") as fh:
        return json.load(fh)


def _all_states(meta: dict) -> dict:
    states = dict(meta.get("states") or {})
    custom = ((meta.get("extensions") or {}).get("custom_states")) or {}
    states.update(custom)
    return states


def _strip_to_slot_map(slot_strips: dict[int, str]) -> dict[str, int]:
    mapping: dict[str, int] = {}
    for slot, name in slot_strips.items():
        mapping.setdefault(name, slot)
    return mapping


def _chain_next_slot(chain_name: str | None, name_to_slot: dict[str, int]) -> int:
    if not chain_name:
        return ANIM_IDLE
    return int(name_to_slot.get(chain_name, ANIM_IDLE))


def _scale_anchor(value: float, src: int, dst: int) -> int:
    return int(round(value * dst / src))


def _slice_strip(path: Path, frames: int, src_w: int, src_h: int) -> list[Image.Image]:
    im = Image.open(path).convert("RGBA")
    expected_w = src_w * frames
    if im.size[1] != src_h or im.size[0] < expected_w:
        raise ValueError(f"{path} size {im.size} does not match {frames} frames of {src_w}x{src_h}")
    out = []
    for i in range(frames):
        out.append(im.crop((i * src_w, 0, (i + 1) * src_w, src_h)))
    return out


def _quantize_character(opaque_rgb: np.ndarray) -> tuple[list[tuple[int, int, int]], np.ndarray]:
    """Median-cut quantize opaque RGB pixels to <= PALETTE_MAX_OPAQUE colors.

    Returns (palette_rgb starting at index 1, and a dummy unused array).
    """
    if opaque_rgb.size == 0:
        return [(0, 0, 0)], np.zeros((0, 3), dtype=np.uint8)

    n = opaque_rgb.shape[0]
    width = 256
    height = (n + width - 1) // width
    canvas = np.empty((height, width, 3), dtype=np.uint8)
    flat = canvas.reshape(-1, 3)
    flat[:n] = opaque_rgb
    if n < flat.shape[0]:
        # Pad with a real sprite color so MEDIANCUT does not invent a black slot.
        flat[n:] = opaque_rgb[0]
    img = Image.fromarray(canvas, "RGB")
    colors = min(PALETTE_MAX_OPAQUE, max(1, len(np.unique(opaque_rgb.reshape(-1, 3), axis=0))))
    quantized = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = quantized.getpalette() or []
    indices = np.asarray(quantized, dtype=np.uint8).reshape(-1)[:n]
    max_idx = int(indices.max()) if n else 0
    rgb_pal: list[tuple[int, int, int]] = []
    for i in range(max_idx + 1):
        base = i * 3
        rgb_pal.append((pal[base], pal[base + 1], pal[base + 2]))
    return rgb_pal, indices


def _map_rgba_to_indices(
    rgba: np.ndarray,
    opaque_mask: np.ndarray,
    pal_rgb: list[tuple[int, int, int]],
) -> np.ndarray:
    h, w = opaque_mask.shape
    indexed = np.zeros((h, w), dtype=np.uint8)
    if not pal_rgb:
        return indexed
    pal = np.asarray(pal_rgb, dtype=np.int32)
    ys, xs = np.nonzero(opaque_mask)
    if ys.size == 0:
        return indexed
    pix = rgba[ys, xs, :3].astype(np.int32)
    # Nearest palette color in RGB888. Distances must be int32: 255^2 * 3 overflows int16.
    delta = pix[:, None, :] - pal[None, :, :]
    dist = np.sum(delta * delta, axis=2)
    nearest = np.argmin(dist, axis=1).astype(np.uint8) + 1
    indexed[ys, xs] = nearest
    return indexed


def _collapse_palette_rgb565(
    pal_rgb: list[tuple[int, int, int]],
) -> tuple[list[tuple[int, int, int]], list[int]]:
    """Convert MEDIANCUT RGB888 colors to RGB565 and drop duplicates."""
    palette_be = [0x0000]
    collapsed_rgb: list[tuple[int, int, int]] = []
    seen: dict[int, int] = {}
    for r, g, b in pal_rgb:
        be = rgb888_to_rgb565_be(int(r), int(g), int(b))
        if be == 0x0000:
            # Opaque black must not collide with the transparent sentinel.
            be = rgb888_to_rgb565_be(0, 0, 8)
        if be in seen:
            continue
        seen[be] = len(palette_be)
        palette_be.append(be)
        rr, gg, bb = rgb565_be_to_rgb888(be)
        collapsed_rgb.append((rr, gg, bb))
    if len(palette_be) > 255:
        raise ValueError(f"Palette length {len(palette_be)} exceeds 255")
    return collapsed_rgb, palette_be


def pack_all(source_root: Path) -> ExportResult:
    blob = bytearray()
    palette: list[int] = []
    chars: list[PackedChar] = []
    anims: list[list[PackedAnim]] = []
    frames: list[PackedFrame] = []
    per_char_bytes: list[int] = []

    for spec in CHAR_SPECS:
        folder = source_root / spec["folder"]
        meta = _load_character_json(folder)
        src_w, src_h = meta["frame_size"]
        states = _all_states(meta)
        slot_strips: dict[int, str] = spec["slot_strips"]
        name_to_slot = _strip_to_slot_map(slot_strips)
        dst_w = spec["frame_w"]
        dst_h = spec["frame_h"]
        anchors = meta.get("anchors") or {}

        unique_names: list[str] = []
        for slot in range(ANIM_SLOT_COUNT):
            name = slot_strips[slot]
            if name not in unique_names:
                unique_names.append(name)

        scaled_rgba: dict[str, list[np.ndarray]] = {}
        opaque_pixels: list[np.ndarray] = []
        for name in unique_names:
            if name not in states:
                raise KeyError(f"{spec['folder']} missing state '{name}'")
            st = states[name]
            strip_path = folder / st["sprite"]
            raw_frames = _slice_strip(strip_path, int(st["frames"]), src_w, src_h)
            scaled_list: list[np.ndarray] = []
            for raw in raw_frames:
                rgba = downsample_premultiplied(raw, dst_w, dst_h)
                mask = threshold_opaque(rgba)
                rgba = rgba.copy()
                rgba[~mask] = 0
                scaled_list.append(rgba)
                if np.any(mask):
                    opaque_pixels.append(rgba[mask][:, :3])
            scaled_rgba[name] = scaled_list

        if opaque_pixels:
            stacked = np.concatenate(opaque_pixels, axis=0)
        else:
            stacked = np.zeros((0, 3), dtype=np.uint8)
        pal_rgb, _ = _quantize_character(stacked)
        pal_rgb, char_palette = _collapse_palette_rgb565(pal_rgb)
        palette_off = len(palette)
        palette.extend(char_palette)

        char_start = len(blob)
        strip_first_frame: dict[str, int] = {}
        strip_frame_count: dict[str, int] = {}

        for name in unique_names:
            strip_first_frame[name] = len(frames)
            indexed_frames = []
            for rgba in scaled_rgba[name]:
                mask = threshold_opaque(rgba)
                indexed_frames.append(_map_rgba_to_indices(rgba, mask, pal_rgb))
            for indexed in indexed_frames:
                encoded, bbox = encode_frame_rle(indexed)
                # Round-trip check while packing.
                decoded = decode_frame_rle(encoded, 0, bbox[2], bbox[3], 0) if bbox[2] else np.zeros((0, 0), dtype=np.uint8)
                if bbox[2]:
                    crop = indexed[bbox[1] : bbox[1] + bbox[3], bbox[0] : bbox[0] + bbox[2]]
                    if not np.array_equal(decoded, crop):
                        raise RuntimeError(f"RLE roundtrip failed for {spec['folder']} {name}")
                frames.append(
                    PackedFrame(
                        data_offset=len(blob),
                        row_table_off=0,
                        bbox_x=bbox[0],
                        bbox_y=bbox[1],
                        bbox_w=bbox[2],
                        bbox_h=bbox[3],
                    )
                )
                blob.extend(encoded)
            strip_frame_count[name] = len(indexed_frames)

        char_anims: list[PackedAnim] = []
        for slot in range(ANIM_SLOT_COUNT):
            name = slot_strips[slot]
            st = states[name]
            fps = float(st.get("fps", 6))
            fps_x2 = int(round(fps * 2.0))
            if fps_x2 < 1:
                fps_x2 = 1
            if fps_x2 > 255:
                fps_x2 = 255
            char_anims.append(
                PackedAnim(
                    start_frame=strip_first_frame[name],
                    frame_count=strip_frame_count[name],
                    fps_x2=fps_x2,
                    loop=1 if st.get("loop") else 0,
                    directional=1 if st.get("directional") else 0,
                    chain_next=_chain_next_slot(st.get("chain_next"), name_to_slot),
                )
            )
        anims.append(char_anims)

        char_bytes = len(blob) - char_start
        per_char_bytes.append(char_bytes)
        chars.append(
            PackedChar(
                frame_w=dst_w,
                frame_h=dst_h,
                foot_y=_scale_anchor(float(anchors.get("foot_y", src_h - 1)), src_h, dst_h),
                body_half_w=_scale_anchor(float(anchors.get("body_half_width", src_w // 4)), src_w, dst_w),
                body_h=_scale_anchor(float(anchors.get("body_height", src_h // 2)), src_h, dst_h),
                palette_len=len(char_palette),
                palette_off=palette_off,
                blob_bytes=char_bytes,
            )
        )

    blob_bytes = bytes(blob)
    if len(blob_bytes) >= MAX_BLOB_BYTES:
        raise RuntimeError(
            f"Packed blob is {len(blob_bytes)} bytes; must stay under {MAX_BLOB_BYTES}"
        )
    sha = hashlib.sha256(blob_bytes).hexdigest()
    return ExportResult(
        blob=blob_bytes,
        palette=palette,
        chars=chars,
        anims=anims,
        frames=frames,
        sha256=sha,
        per_char_bytes=per_char_bytes,
    )


def _c_array_u16(name: str, values: list[int], per_line: int = 12) -> str:
    lines = [f"inline const uint16_t {name}[] = {{"]
    for i in range(0, len(values), per_line):
        chunk = ", ".join(f"0x{v:04X}" for v in values[i : i + per_line])
        comma = "," if i + per_line < len(values) else ""
        lines.append(f"  {chunk}{comma}")
    lines.append("};")
    return "\n".join(lines)


def write_sprites_meta(path: Path, result: ExportResult) -> None:
    pal_total = len(result.palette)
    frame_total = len(result.frames)
    lines = [
        "/* Auto-generated by TotoroBuddy/tools/export_linkclick_sprites.py. Do not edit. */",
        "#pragma once",
        "",
        '#include <stdint.h>',
        '#include "app_types.h"',
        "",
        'extern "C" {',
        "extern const uint8_t sprites_rle_blob[];",
        "extern const uint8_t sprites_rle_blob_end[];",
        "}",
        "",
        "namespace totoro {",
        "",
        f"inline constexpr uint32_t SPRITES_TOTAL_BYTES = {len(result.blob)}u;",
        f"inline constexpr uint16_t SPRITES_TOTAL_FRAMES = {frame_total};",
        f"inline constexpr uint16_t SPRITES_PALETTE_TOTAL = {pal_total};",
        "",
        _c_array_u16("sprites_palette", result.palette),
        "",
        "inline const PackedCharDesc sprites_chars[CHAR_COUNT] = {",
    ]
    for ch in result.chars:
        lines.append(
            "  {"
            f"{ch.frame_w}, {ch.frame_h}, {ch.foot_y}, {ch.body_half_w}, {ch.body_h}, "
            f"{ch.palette_len}, {ch.palette_off}"
            "},"
        )
    lines.append("};")
    lines.append("")
    lines.append("inline const PackedAnimDesc sprites_anims[CHAR_COUNT][ANIM_SLOT_COUNT] = {")
    for char_anims in result.anims:
        lines.append("  {")
        for anim in char_anims:
            lines.append(
                "    {"
                f"{anim.start_frame}, {anim.frame_count}, {anim.fps_x2}, {anim.loop}, "
                f"{anim.directional}, {anim.chain_next}, 0"
                "},"
            )
        lines.append("  },")
    lines.append("};")
    lines.append("")
    lines.append("inline const PackedFrameDesc sprites_frames[SPRITES_TOTAL_FRAMES] = {")
    for fr in result.frames:
        lines.append(
            "  {"
            f"{fr.data_offset}u, {fr.row_table_off}, {fr.bbox_x}, {fr.bbox_y}, "
            f"{fr.bbox_w}, {fr.bbox_h}"
            "},"
        )
    lines.append("};")
    lines.append("")
    lines.append("}  // namespace totoro")
    lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def write_blob_s(path: Path, rle_path: Path, sha256: str) -> None:
    incbin = rle_path.resolve().as_posix()
    text = "\n".join(
        [
            f"/* SHA-256: {sha256} */",
            "/* Auto-generated by TotoroBuddy/tools/export_linkclick_sprites.py. Do not edit. */",
            "    .section .rodata",
            "    .balign 4",
            "    .global sprites_rle_blob",
            "    .global sprites_rle_blob_end",
            "sprites_rle_blob:",
            f'    .incbin "{incbin}"',
            "sprites_rle_blob_end:",
            "",
        ]
    )
    path.write_text(text, encoding="utf-8", newline="\n")


def export(
    source_root: Path = DEFAULT_SOURCE,
    meta_path: Path = DEFAULT_META,
    rle_path: Path = DEFAULT_RLE,
    blob_s_path: Path = DEFAULT_BLOB_S,
) -> ExportResult:
    result = pack_all(source_root)
    rle_path.parent.mkdir(parents=True, exist_ok=True)
    rle_path.write_bytes(result.blob)
    write_sprites_meta(meta_path, result)
    write_blob_s(blob_s_path, rle_path, result.sha256)
    return result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--meta", type=Path, default=DEFAULT_META)
    parser.add_argument("--rle", type=Path, default=DEFAULT_RLE)
    parser.add_argument("--blob-s", type=Path, default=DEFAULT_BLOB_S)
    args = parser.parse_args(argv)

    result = export(args.source, args.meta, args.rle, args.blob_s)
    print(f"Wrote {args.rle} ({len(result.blob)} bytes, {len(result.blob) / 1024:.1f} KB)")
    print(f"Wrote {args.meta}")
    print(f"Wrote {args.blob_s}")
    print(f"Frames: {len(result.frames)}  Palette entries: {len(result.palette)}")
    print(f"SHA-256: {result.sha256}")
    names = ("CHAR_BIG", "CHAR_CHU", "CHAR_CHIBI")
    for name, nbytes, ch in zip(names, result.per_char_bytes, result.chars):
        print(
            f"  {name}: {nbytes} bytes ({nbytes / 1024:.1f} KB), "
            f"palette_len={ch.palette_len}, canvas={ch.frame_w}x{ch.frame_h}"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
