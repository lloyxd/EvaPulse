#!/usr/bin/env python3
"""TotoroBuddy Flash & SRAM budget analyzer.

Parses TotoroBuddy/sprites_meta.h, estimates static SRAM (strip buffers,
audio DMA, particle pool, task stacks), and prints a budget table against
the ESP32 Huge APP partition (3,145,728 B flash / 327,680 B SRAM).

Exit 0 when the tables print cleanly and both budgets fit.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
DEFAULT_META = BUDDY_DIR / "sprites_meta.h"
DEFAULT_RLE = BUDDY_DIR / "src" / "sprites.rle"
DEFAULT_PINS = BUDDY_DIR / "board_pins.h"

HUGE_APP_FLASH = 3_145_728
ESP32_SRAM = 327_680

# Live COM5 Huge APP compile snapshot (sprite blob already linked).
COM5_COMPILE_FLASH = 1_029_395
COM5_COMPILE_BLOB = 604_627

SCREEN_W = 320
SCREEN_H = 240
STRIP_H = 16
STRIP_SLOTS = 2
PARTICLE_SLOTS = 40
I2S_DMA_DESC = 6
I2S_DMA_FRAMES = 256
AUDIO_STACK = 4096
MOTION_STACK = 6144
STRIP_STACK = 4096
LOOP_STACK = 8192
CHAR_COUNT = 3
ANIM_SLOT_COUNT = 25
SFX_COUNT = 20  # matches totoro::SFX_COUNT in app_types.h


@dataclass
class SpriteMeta:
    total_bytes: int
    total_frames: int
    palette_total: int
    palette_entries: int
    char_count: int
    anim_count: int
    frame_count: int
    chars: list[dict]


def _parse_int_list(text: str) -> list[int]:
    return [int(tok, 0) for tok in re.findall(r"0x[0-9A-Fa-f]+|\d+", text)]


def parse_sprites_meta(path: Path) -> SpriteMeta:
    text = path.read_text(encoding="utf-8")

    def grab(name: str) -> int:
        match = re.search(rf"{name}\s*=\s*(\d+)", text)
        if not match:
            raise ValueError(f"Missing {name} in {path}")
        return int(match.group(1))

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

    chars: list[dict] = []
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
    frame_blocks = re.findall(r"\{([^{}]+)\}", frames_m.group(1))

    return SpriteMeta(
        total_bytes=grab("SPRITES_TOTAL_BYTES"),
        total_frames=grab("SPRITES_TOTAL_FRAMES"),
        palette_total=grab("SPRITES_PALETTE_TOTAL"),
        palette_entries=len(palette),
        char_count=len(chars),
        anim_count=len(anim_blocks),
        frame_count=len(frame_blocks),
        chars=chars,
    )


def parse_screen(pins_path: Path) -> tuple[int, int]:
    if not pins_path.is_file():
        return SCREEN_W, SCREEN_H
    text = pins_path.read_text(encoding="utf-8")
    w = re.search(r"#define\s+SCREEN_W\s+(\d+)", text)
    h = re.search(r"#define\s+SCREEN_H\s+(\d+)", text)
    return (
        int(w.group(1)) if w else SCREEN_W,
        int(h.group(1)) if h else SCREEN_H,
    )


def fmt_bytes(n: int) -> str:
    return f"{n:,} B"


def pct(part: int, whole: int) -> str:
    if whole <= 0:
        return "n/a"
    value = 100.0 * part / whole
    if 0.0 < value < 0.1:
        return "  <0.1%"
    return f"{value:5.1f}%"


def row(name: str, size: int, budget: int, note: str) -> str:
    return f"  {name:<28} {size:>12,}  {pct(size, budget):>7}  {note}"


def estimate_sram(screen_w: int, screen_h: int) -> list[tuple[str, int, str]]:
    strip = STRIP_SLOTS * screen_w * STRIP_H * 2
    dma = I2S_DMA_DESC * I2S_DMA_FRAMES * 2 * 2
    # Particle: bool + type + pad + 10 floats ≈ 44 B on ESP32 ABI.
    particles = PARTICLE_SLOTS * 44
    # SceneBackground integer LUTs.
    sky = screen_h * 2
    hills = screen_w * 2 * 2
    grass = screen_w * 2
    clouds = 4 * 64
    sparks = 18 * 8
    scene = sky + hills + grass + clouds + sparks
    # AudioMixer voices / queue / dup-guard atomics.
    voices = 4 * 96
    queue = 16 * 12
    triggers = SFX_COUNT * 4
    mixer = voices + queue + triggers
    # InteractionDirector + physics bodies + actors + render states.
    director = 3 * 64 + 3 * 32 + 3 * 40 + 256
    motion = 512  # driver + filter + detector + snapshot
    stacks = AUDIO_STACK + MOTION_STACK + STRIP_STACK + LOOP_STACK
    globals_misc = 1024
    return [
        ("Strip ping-pong buffers", strip, f"{STRIP_SLOTS} x {screen_w}x{STRIP_H} RGB565"),
        ("SceneBackground LUTs", scene, "sky/hill/grass + clouds/sparks"),
        ("Particle pool (40)", particles, "zero-heap slots"),
        ("AudioMixer voices/queue", mixer, "4 voices, 16-slot ring"),
        ("Director / physics / actors", director, "3 bodies + render state"),
        ("MotionEngine state", motion, "filter + detector + snapshot"),
        ("I2S DMA descriptors", dma, f"{I2S_DMA_DESC} x {I2S_DMA_FRAMES} stereo frames"),
        ("Task stack watermarks", stacks, "audio 4096 + motion 6144 + strip 4096 + loop 8192"),
        ("Firmware globals / misc", globals_misc, "HUD, CLI, compositor shake"),
    ]


def estimate_flash(meta: SpriteMeta, rle_path: Path) -> list[tuple[str, int, str]]:
    blob = meta.total_bytes
    rle_note = "sprites_meta.h SPRITES_TOTAL_BYTES"
    if rle_path.is_file():
        disk = rle_path.stat().st_size
        if disk != blob:
            rle_note = f"WARNING disk {disk} != meta {blob}"
        else:
            rle_note = "src/sprites.rle matches meta"
        blob = disk

    palette = meta.palette_entries * 2
    chars = meta.char_count * 8
    anims = meta.anim_count * 8
    frames = meta.frame_count * 12  # PackedFrameDesc padded to 12 B
    tables = palette + chars + anims + frames
    firmware = max(COM5_COMPILE_FLASH - COM5_COMPILE_BLOB, 0)
    return [
        ("Sprite RLE blob", blob, rle_note),
        ("Palette RGB565-BE", palette, f"{meta.palette_entries} entries"),
        ("Char / anim / frame tables", tables, f"{meta.frame_count} frames, {meta.anim_count} anims"),
        ("Firmware + Arduino libs", firmware, "COM5 Huge APP compile minus blob"),
    ]


def print_table(title: str, rows: list[tuple[str, int, str]], budget: int) -> int:
    used = sum(size for _, size, _ in rows)
    print(title)
    print(f"  {'Item':<28} {'Bytes':>12}  {'Share':>7}  Notes")
    print(f"  {'-' * 28} {'-' * 12}  {'-' * 7}  {'-' * 36}")
    for name, size, note in rows:
        print(row(name, size, budget, note))
    print(f"  {'-' * 28} {'-' * 12}  {'-' * 7}  {'-' * 36}")
    print(row("TOTAL USED", used, budget, ""))
    print(row("BUDGET", budget, budget, ""))
    print(row("HEADROOM", budget - used, budget, "OK" if used <= budget else "OVER"))
    print()
    return used


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--meta", type=Path, default=DEFAULT_META)
    parser.add_argument("--rle", type=Path, default=DEFAULT_RLE)
    parser.add_argument("--pins", type=Path, default=DEFAULT_PINS)
    args = parser.parse_args(argv)

    if not args.meta.is_file():
        print(f"ERROR: missing {args.meta}", file=sys.stderr)
        return 1

    try:
        meta = parse_sprites_meta(args.meta)
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    problems: list[str] = []
    if meta.palette_entries != meta.palette_total:
        problems.append(
            f"palette entries {meta.palette_entries} != SPRITES_PALETTE_TOTAL {meta.palette_total}"
        )
    if meta.frame_count != meta.total_frames:
        problems.append(
            f"parsed frames {meta.frame_count} != SPRITES_TOTAL_FRAMES {meta.total_frames}"
        )
    if meta.char_count != CHAR_COUNT:
        problems.append(f"char count {meta.char_count} != {CHAR_COUNT}")
    if meta.anim_count != CHAR_COUNT * ANIM_SLOT_COUNT:
        problems.append(
            f"anim count {meta.anim_count} != {CHAR_COUNT * ANIM_SLOT_COUNT}"
        )

    screen_w, screen_h = parse_screen(args.pins)

    print("EvaPulse TotoroBuddy - Flash & SRAM budget")
    print(f"meta: {args.meta}")
    print(
        f"sprites: frames={meta.total_frames} bytes={meta.total_bytes} "
        f"palette={meta.palette_total}"
    )
    if meta.chars:
        labels = ("Big", "Chu", "Chibi")
        bits = []
        for label, ch in zip(labels, meta.chars):
            bits.append(f"{label} {ch['frame_w']}x{ch['frame_h']} pal={ch['palette_len']}")
        print("chars: " + " | ".join(bits))
    print(f"Huge APP flash budget: {fmt_bytes(HUGE_APP_FLASH)}")
    print(f"ESP32 SRAM budget:     {fmt_bytes(ESP32_SRAM)}")
    print()

    flash_used = print_table(
        "FLASH  (Huge APP 3,145,728 B)",
        estimate_flash(meta, args.rle),
        HUGE_APP_FLASH,
    )
    sram_used = print_table(
        "SRAM   (ESP32 327,680 B)",
        estimate_sram(screen_w, screen_h),
        ESP32_SRAM,
    )

    if problems:
        print("PARSE WARNINGS:")
        for item in problems:
            print(f"  - {item}")
        print()

    flash_ok = flash_used <= HUGE_APP_FLASH
    sram_ok = sram_used <= ESP32_SRAM
    parse_ok = not problems
    if flash_ok and sram_ok and parse_ok:
        print("RESULT: PASS  flash and SRAM fit Huge APP / ESP32 budgets")
        return 0

    print("RESULT: FAIL")
    if not flash_ok:
        print(f"  flash overflow: {flash_used} > {HUGE_APP_FLASH}")
    if not sram_ok:
        print(f"  SRAM overflow: {sram_used} > {ESP32_SRAM}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
