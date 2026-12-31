#!/usr/bin/env python3
"""Compile a temporary host C++17 RoboEyes renderer and stitch an 8-panel gallery.

Generates the renderer into tempfile.TemporaryDirectory(), builds it against
RoboEyesBuddy/eyes/robo_eyes_engine.h and RoboEyesBuddy/gfx/eyes_renderer.h,
renders 8 iconic 320x240 mood frames, verifies they are non-blank and distinct,
then writes RoboEyesBuddy/preview_out/roboeyes_gallery.png as a labeled 4x2 PNG.
Self-contained: Python stdlib only (no Pillow).
"""

from __future__ import annotations

import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

TOOLS_DIR = Path(__file__).resolve().parent
BUDDY_DIR = TOOLS_DIR.parent
REPO_ROOT = BUDDY_DIR.parent
ENGINE_H = BUDDY_DIR / "eyes" / "robo_eyes_engine.h"
RENDERER_H = BUDDY_DIR / "gfx" / "eyes_renderer.h"
TYPES_H = BUDDY_DIR / "eyes_types.h"
PINS_H = BUDDY_DIR / "board_pins.h"
OUT_DIR = BUDDY_DIR / "preview_out"
GALLERY_PATH = OUT_DIR / "roboeyes_gallery.png"

FRAME_W = 320
FRAME_H = 240
COLS = 4
ROWS = 2
LABEL_H = 28
PAD = 10
BG = (10, 12, 16)
LABEL_BG = (18, 24, 32)
LABEL_FG = (220, 236, 255)
MIN_UNIQUE = 8
MIN_NONEMPTY = (FRAME_W * FRAME_H) // 20

PANELS: Tuple[Tuple[str, str], ...] = (
    ("DEFAULT", "default"),
    ("HAPPY / LAUGH", "happy"),
    ("ANGRY", "angry"),
    ("TIRED / SLEEPY", "sleepy"),
    ("SURPRISED / PICKED UP", "surprised"),
    ("DIZZY / SHAKEN", "dizzy"),
    ("LOVE / ROCKED", "love"),
    ("SCARED / UPSIDE DOWN", "scared"),
)

# Minimal 5x7 glyphs for gallery labels (A-Z, 0-9, space, /, -).
_FONT_5X7: Dict[str, Tuple[int, ...]] = {
    " ": (0, 0, 0, 0, 0, 0, 0),
    "-": (0, 0, 0, 0x1F, 0, 0, 0),
    "/": (0x01, 0x02, 0x04, 0x08, 0x10, 0, 0),
    "0": (0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E),
    "1": (0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E),
    "2": (0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F),
    "3": (0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E),
    "4": (0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02),
    "5": (0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E),
    "6": (0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E),
    "7": (0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08),
    "8": (0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E),
    "9": (0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C),
    "A": (0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    "B": (0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E),
    "C": (0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E),
    "D": (0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E),
    "E": (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F),
    "F": (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10),
    "G": (0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E),
    "H": (0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    "I": (0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
    "J": (0x01, 0x01, 0x01, 0x01, 0x11, 0x11, 0x0E),
    "K": (0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11),
    "L": (0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F),
    "M": (0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11),
    "N": (0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11),
    "O": (0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "P": (0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10),
    "Q": (0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D),
    "R": (0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11),
    "S": (0x0E, 0x11, 0x10, 0x0E, 0x01, 0x11, 0x0E),
    "T": (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
    "U": (0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "V": (0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04),
    "W": (0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11),
    "X": (0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11),
    "Y": (0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04),
    "Z": (0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F),
}


def run_cmd(args: Sequence[str], cwd: Path, timeout: float) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        list(args),
        cwd=str(cwd),
        text=True,
        capture_output=True,
        timeout=timeout,
        check=False,
    )


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def header_has(text: str, pattern: str) -> bool:
    return re.search(pattern, text) is not None


def begin_call(src: str, obj: str) -> str:
    """Return a begin() invocation matching the header arity, or empty if absent."""
    m = re.search(r"\bbegin\s*\((.*?)\)", src, flags=re.DOTALL)
    if not m:
        return ""
    args = re.sub(r"\s+", " ", m.group(1)).strip()
    if not args or args == "void":
        return f"  {obj}.begin();\n"
    if args.count(",") >= 1:
        return f"  {obj}.begin(SCREEN_W, SCREEN_H);\n"
    return f"  {obj}.begin();\n"


def detect_apis(engine_src: str, renderer_src: str) -> Dict[str, object]:
    render_decl = ""
    m = re.search(r"renderFullFrame\s*\((.*?)\)", renderer_src, flags=re.DOTALL)
    if m:
        render_decl = re.sub(r"\s+", " ", m.group(1)).strip()
    takes_state = "EyeFrameState" in render_decl or "state" in render_decl.lower()
    takes_wh = bool(re.search(r"\b(width|height|SCREEN_W|SCREEN_H)\b", render_decl)) and (
        render_decl.count(",") >= 2
    )
    return {
        "engine_begin_call": begin_call(engine_src, "engine"),
        "renderer_begin_call": begin_call(renderer_src, "renderer"),
        "set_hud": header_has(renderer_src, r"setHudEnabled\s*\("),
        "set_fps": header_has(renderer_src, r"setFps\s*\("),
        "set_status": header_has(renderer_src, r"setStatusText\s*\("),
        "set_tilt": header_has(renderer_src, r"setTilt\s*\("),
        "has_state": header_has(engine_src, r"\bstate\s*\("),
        "takes_state": takes_state,
        "takes_wh": takes_wh,
        "anim_laugh": header_has(engine_src, r"\banimLaugh\s*\("),
        "anim_confused": header_has(engine_src, r"\banimConfused\s*\("),
        "anim_dizzy": header_has(engine_src, r"\banimDizzy\s*\("),
        "anim_startled": header_has(engine_src, r"\banimStartled\s*\("),
        "set_sweat": header_has(engine_src, r"setSweat\s*\("),
        "set_hflicker": header_has(engine_src, r"setHFlicker\s*\("),
        "set_vflicker": header_has(engine_src, r"setVFlicker\s*\("),
        "set_curiosity": header_has(engine_src, r"setCuriosity\s*\("),
        "set_theme": header_has(engine_src, r"setTheme\s*\("),
        "set_autoblink": header_has(engine_src, r"setAutoblinker\s*\("),
        "set_idle": header_has(engine_src, r"setIdleMode\s*\("),
        "set_analog": header_has(engine_src, r"setAnalogGaze\s*\("),
        "set_inertia": header_has(engine_src, r"setInertiaOffset\s*\("),
    }


def generate_renderer_cpp(apis: Dict[str, object]) -> str:
    engine_begin = str(apis["engine_begin_call"])
    renderer_begin = str(apis["renderer_begin_call"])
    hud = ""
    if apis["set_hud"]:
        hud += "  renderer.setHudEnabled(true);\n"
    if apis["set_fps"]:
        hud += "  renderer.setFps(30.0f);\n"
    if apis["set_status"]:
        hud += "  renderer.setStatusText(spec.status);\n"
    if apis["set_tilt"]:
        hud += "  renderer.setTilt(spec.gazeX, spec.gazeY);\n"

    if apis["takes_state"] and apis["has_state"]:
        if apis["takes_wh"]:
            render_call = "    renderer.renderFullFrame(frame.data(), SCREEN_W, SCREEN_H, engine.state());"
        else:
            render_call = "    renderer.renderFullFrame(frame.data(), engine.state());"
    elif apis["takes_wh"]:
        render_call = "    renderer.renderFullFrame(frame.data(), SCREEN_W, SCREEN_H);"
    else:
        render_call = "    renderer.renderFullFrame(frame.data());"

    extras = []
    if apis["set_autoblink"]:
        extras.append("    engine.setAutoblinker(false);")
    if apis["set_idle"]:
        extras.append("    engine.setIdleMode(false);")
    if apis["set_theme"]:
        extras.append("    engine.setTheme(THEME_CYAN_NEON);")
    extras_src = "\n".join(extras)

    laugh = "    engine.animLaugh();\n" if apis["anim_laugh"] else ""
    dizzy = "    engine.animDizzy();\n" if apis["anim_dizzy"] else ""
    startled = "    engine.animStartled();\n" if apis["anim_startled"] else ""
    sweat_on = "    engine.setSweat(true);\n" if apis["set_sweat"] else ""
    hflick = "    engine.setHFlicker(true, 6.0f);\n" if apis["set_hflicker"] else ""
    vflick = "    engine.setVFlicker(true, 5.0f);\n" if apis["set_vflicker"] else ""
    analog = (
        "    engine.setAnalogGaze(spec.gazeX, spec.gazeY);\n" if apis["set_analog"] else ""
    )
    inertia = (
        "    engine.setInertiaOffset(spec.inertiaX, spec.inertiaY);\n"
        if apis["set_inertia"]
        else ""
    )
    curiosity = "    engine.setCuriosity(spec.curious);\n" if apis["set_curiosity"] else ""

    return f"""/*
  Temporary host C++17 RoboEyes gallery renderer (generated).
  Drives RoboEyesEngine + EyesRenderer and writes 8 PPM frames.
*/
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "board_pins.h"
#include "eyes_types.h"
#include "eyes/robo_eyes_engine.h"
#include "gfx/eyes_renderer.h"

using namespace roboeyes;

namespace {{

constexpr float kDt = 1.0f / 30.0f;
constexpr int kWarmup = 36;
constexpr int kPanelCount = 8;

struct PanelSpec {{
  EyeMood mood;
  const char *status;
  bool laugh;
  bool dizzy;
  bool startled;
  bool sweat;
  bool hflick;
  bool vflick;
  bool curious;
  float gazeX;
  float gazeY;
  float inertiaX;
  float inertiaY;
}};

constexpr PanelSpec kPanels[kPanelCount] = {{
    {{MOOD_DEFAULT, "DEFAULT", false, false, false, false, false, false, false, 0.0f, 0.0f, 0.0f, 0.0f}},
    {{MOOD_HAPPY, "HAPPY", true, false, false, false, false, false, false, 0.0f, 0.0f, 0.0f, 0.0f}},
    {{MOOD_ANGRY, "ANGRY", false, false, false, false, false, false, false, 0.0f, 0.0f, 0.0f, 0.0f}},
    {{MOOD_SLEEPY, "SLEEPY", false, false, false, false, false, false, false, 0.0f, 0.15f, 0.0f, 0.0f}},
    {{MOOD_SURPRISED, "PICKED UP!", false, false, true, true, false, true, true, 0.0f, -0.35f, 0.0f, -6.0f}},
    {{MOOD_DIZZY, "DIZZY!", false, true, false, true, true, false, false, 0.4f, 0.0f, 8.0f, 2.0f}},
    {{MOOD_LOVE, "LOVE", false, false, false, false, false, false, false, 0.0f, 0.0f, 0.0f, 0.0f}},
    {{MOOD_SCARED, "SCARED!", false, false, false, true, false, true, false, 0.0f, 0.55f, 0.0f, 4.0f}},
}};

void rgb565BeToRgb888(uint16_t be, uint8_t &r, uint8_t &g, uint8_t &b) {{
  const uint16_t c = static_cast<uint16_t>((be >> 8) | (be << 8));
  r = static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31);
  g = static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63);
  b = static_cast<uint8_t>((c & 0x1F) * 255 / 31);
}}

bool writePpm(const std::string &path, const uint16_t *frameBE) {{
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  out << "P6\\n" << SCREEN_W << " " << SCREEN_H << "\\n255\\n";
  std::vector<uint8_t> rgb(static_cast<size_t>(SCREEN_W) * SCREEN_H * 3u);
  const int n = SCREEN_W * SCREEN_H;
  for (int i = 0; i < n; ++i) {{
    uint8_t r = 0, g = 0, b = 0;
    rgb565BeToRgb888(frameBE[i], r, g, b);
    rgb[static_cast<size_t>(i) * 3u + 0u] = r;
    rgb[static_cast<size_t>(i) * 3u + 1u] = g;
    rgb[static_cast<size_t>(i) * 3u + 2u] = b;
  }}
  out.write(reinterpret_cast<const char *>(rgb.data()),
            static_cast<std::streamsize>(rgb.size()));
  return static_cast<bool>(out);
}}

struct FrameStats {{
  int unique = 0;
  int nonzero = 0;
}};

FrameStats analyzeFrame(const uint16_t *frame) {{
  FrameStats s{{}};
  std::vector<uint8_t> seen(65536, 0);
  const int n = SCREEN_W * SCREEN_H;
  for (int i = 0; i < n; ++i) {{
    const uint16_t c = frame[i];
    if (!seen[c]) {{
      seen[c] = 1;
      ++s.unique;
    }}
    if (c != 0) ++s.nonzero;
  }}
  return s;
}}

bool renderPanel(int index, const std::string &outDir) {{
  const PanelSpec &spec = kPanels[index];
  RoboEyesEngine engine;
  EyesRenderer renderer;
{engine_begin}{renderer_begin}{extras_src}
  engine.setMood(spec.mood);
  (void)spec.status;
  (void)spec.curious;
  (void)spec.gazeX;
  (void)spec.gazeY;
  (void)spec.inertiaX;
  (void)spec.inertiaY;
{curiosity}{analog}{inertia}  if (spec.laugh) {{
{laugh}  }}
  if (spec.dizzy) {{
{dizzy}  }}
  if (spec.startled) {{
{startled}  }}
  if (spec.sweat) {{
{sweat_on}  }}
  if (spec.hflick) {{
{hflick}  }}
  if (spec.vflick) {{
{vflick}  }}

  for (int i = 0; i < kWarmup; ++i) {{
    engine.update(kDt);
  }}

{hud}  std::vector<uint16_t> frame(static_cast<size_t>(SCREEN_W) * SCREEN_H, 0);
{render_call}

  const FrameStats stats = analyzeFrame(frame.data());
  if (stats.unique < 4 || stats.nonzero < (SCREEN_W * SCREEN_H) / 40) {{
    std::fprintf(stderr, "FAIL: panel %d %s rendered a blank/near-blank frame\\n",
                 index, spec.status);
    return false;
  }}

  char path[512];
  std::snprintf(path, sizeof(path), "%s/eyes_%d.ppm", outDir.c_str(), index);
  if (!writePpm(path, frame.data())) {{
    std::fprintf(stderr, "FAIL: could not write %s\\n", path);
    return false;
  }}
  std::printf("PANEL %d %s unique=%d nonzero=%d -> %s\\n",
              index, spec.status, stats.unique, stats.nonzero, path);
  return true;
}}

}}  // namespace

int main(int argc, char **argv) {{
  if (argc < 2) {{
    std::fprintf(stderr, "usage: render_eyes_gallery <out_dir>\\n");
    return 2;
  }}
  const char *outDir = argv[1];
  for (int i = 0; i < kPanelCount; ++i) {{
    if (!renderPanel(i, outDir)) return 1;
  }}
  std::printf("SNAPSHOT_RESULT panels=%d ok=1\\n", kPanelCount);
  return 0;
}}
"""


def compile_renderer(tmpdir: Path, src: Path) -> Path:
    exe = tmpdir / ("render_eyes_gallery.exe" if os.name == "nt" else "render_eyes_gallery")
    cmd = [
        "g++",
        "-std=c++17",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        str(BUDDY_DIR),
        str(src),
        "-o",
        str(exe),
    ]
    compiled = run_cmd(cmd, REPO_ROOT, timeout=120)
    if compiled.returncode != 0:
        detail = (compiled.stdout or "") + (compiled.stderr or "")
        raise RuntimeError(detail.strip() or "g++ compile failed")
    return exe


def render_panels(exe: Path, ppm_dir: Path) -> None:
    ran = run_cmd([str(exe), str(ppm_dir)], REPO_ROOT, timeout=60)
    output = (ran.stdout or "") + (ran.stderr or "")
    if output.strip():
        print(output.rstrip())
    if ran.returncode != 0:
        raise RuntimeError(output.strip() or "render_eyes_gallery failed")


def read_ppm(path: Path) -> Tuple[int, int, bytes]:
    data = path.read_bytes()
    if not data.startswith(b"P6"):
        raise RuntimeError(f"{path.name} is not a P6 PPM")
    # Parse header tokens, skipping comments.
    tokens: List[bytes] = []
    i = 2
    while len(tokens) < 3:
        while i < len(data) and data[i] in b" \t\r\n":
            i += 1
        if i < len(data) and data[i] == ord("#"):
            while i < len(data) and data[i] not in b"\n":
                i += 1
            continue
        start = i
        while i < len(data) and data[i] not in b" \t\r\n":
            i += 1
        tokens.append(data[start:i])
    width = int(tokens[0])
    height = int(tokens[1])
    maxval = int(tokens[2])
    if maxval != 255:
        raise RuntimeError(f"{path.name} maxval {maxval} != 255")
    if i < len(data) and data[i] in b" \t\r":
        i += 1
    if i < len(data) and data[i] == ord("\n"):
        i += 1
    rgb = data[i:]
    expected = width * height * 3
    if len(rgb) < expected:
        raise RuntimeError(f"{path.name} truncated ({len(rgb)} < {expected})")
    return width, height, rgb[:expected]


def unique_colors(rgb: bytes) -> int:
    seen = set()
    for i in range(0, len(rgb), 3):
        seen.add(rgb[i : i + 3])
        if len(seen) >= 256:
            break
    return len(seen)


def nonempty_pixels(rgb: bytes) -> int:
    n = 0
    for i in range(0, len(rgb), 3):
        if rgb[i] | rgb[i + 1] | rgb[i + 2]:
            n += 1
    return n


def load_panel_frames(ppm_dir: Path) -> List[Tuple[int, int, bytes]]:
    frames: List[Tuple[int, int, bytes]] = []
    hashes: List[str] = []
    for i, (label, _key) in enumerate(PANELS):
        path = ppm_dir / f"eyes_{i}.ppm"
        if not path.is_file():
            raise RuntimeError(f"missing rendered frame: {path}")
        width, height, rgb = read_ppm(path)
        if (width, height) != (FRAME_W, FRAME_H):
            raise RuntimeError(f"{path.name} size {(width, height)} != {(FRAME_W, FRAME_H)}")
        unique = unique_colors(rgb)
        lit = nonempty_pixels(rgb)
        if unique < MIN_UNIQUE or lit < MIN_NONEMPTY:
            raise RuntimeError(
                f"{path.name} ({label}) is blank/near-blank unique={unique} lit={lit}"
            )
        digest = hashlib.sha256(rgb).hexdigest()
        hashes.append(digest)
        frames.append((width, height, rgb))
    if len(set(hashes)) != len(PANELS):
        raise RuntimeError("gallery frames are not distinct across the 8 moods")
    return frames


def _put_pixel(buf: bytearray, stride: int, x: int, y: int, color: Tuple[int, int, int]) -> None:
    off = y * stride + x * 3
    buf[off] = color[0]
    buf[off + 1] = color[1]
    buf[off + 2] = color[2]


def _fill_rect(
    buf: bytearray,
    stride: int,
    x0: int,
    y0: int,
    x1: int,
    y1: int,
    color: Tuple[int, int, int],
) -> None:
    for y in range(y0, y1):
        for x in range(x0, x1):
            _put_pixel(buf, stride, x, y, color)


def _draw_text(
    buf: bytearray,
    stride: int,
    x: int,
    y: int,
    text: str,
    color: Tuple[int, int, int],
    scale: int = 2,
) -> int:
    cx = x
    for ch in text.upper():
        glyph = _FONT_5X7.get(ch, _FONT_5X7[" "])
        for row in range(7):
            bits = glyph[row]
            for col in range(5):
                if bits & (1 << (4 - col)):
                    for sy in range(scale):
                        for sx in range(scale):
                            _put_pixel(buf, stride, cx + col * scale + sx, y + row * scale + sy, color)
        cx += 6 * scale
    return cx - x


def stitch_gallery(frames: Sequence[Tuple[int, int, bytes]]) -> Tuple[int, int, bytes]:
    cell_w = FRAME_W
    cell_h = FRAME_H + LABEL_H
    width = PAD + COLS * (cell_w + PAD)
    height = PAD + ROWS * (cell_h + PAD)
    stride = width * 3
    buf = bytearray(width * height * 3)
    _fill_rect(buf, stride, 0, 0, width, height, BG)

    for i, (_w, _h, rgb) in enumerate(frames):
        col = i % COLS
        row = i // COLS
        x = PAD + col * (cell_w + PAD)
        y = PAD + row * (cell_h + PAD)
        _fill_rect(buf, stride, x, y, x + cell_w, y + LABEL_H, LABEL_BG)
        label = PANELS[i][0]
        text_w = len(label) * 12
        tx = x + max(6, (cell_w - text_w) // 2)
        ty = y + max(2, (LABEL_H - 14) // 2)
        _draw_text(buf, stride, tx, ty, label, LABEL_FG, scale=2)
        for fy in range(FRAME_H):
            src = fy * FRAME_W * 3
            dst = (y + LABEL_H + fy) * stride + x * 3
            buf[dst : dst + FRAME_W * 3] = rgb[src : src + FRAME_W * 3]
    return width, height, bytes(buf)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        raw.extend(rgb[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def parse_args(argv: Optional[Sequence[str]] = None):
    import argparse

    p = argparse.ArgumentParser(
        description="Render the RoboEyesBuddy 8-mood 4x2 PNG showcase gallery."
    )
    p.add_argument(
        "--out",
        default=str(GALLERY_PATH),
        help="Output PNG path (default: RoboEyesBuddy/preview_out/roboeyes_gallery.png)",
    )
    return p.parse_args(argv)


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    out_path = Path(args.out)

    missing = [p for p in (ENGINE_H, RENDERER_H, TYPES_H, PINS_H) if not p.is_file()]
    if missing:
        for path in missing:
            print(f"FAIL: missing {path}", file=sys.stderr)
        return 1

    apis = detect_apis(read_text(ENGINE_H), read_text(RENDERER_H))
    try:
        with tempfile.TemporaryDirectory(prefix="roboeyes_gallery_") as tmp:
            tmpdir = Path(tmp)
            src = tmpdir / "render_eyes_gallery.cpp"
            src.write_text(generate_renderer_cpp(apis), encoding="utf-8")
            ppm_dir = tmpdir / "ppm"
            ppm_dir.mkdir()
            exe = compile_renderer(tmpdir, src)
            render_panels(exe, ppm_dir)
            frames = load_panel_frames(ppm_dir)
            width, height, rgb = stitch_gallery(frames)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            write_png(out_path, width, height, rgb)
    except Exception as exc:  # noqa: BLE001 - CLI tool reports any failure
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1

    if not out_path.is_file() or out_path.stat().st_size <= 0:
        print(f"FAIL: gallery not written: {out_path}", file=sys.stderr)
        return 1

    print(f"GALLERY_OK path={out_path} panels={len(PANELS)} size={width}x{height}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
