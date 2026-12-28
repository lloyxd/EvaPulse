"""Printable button caps and slider knob for the EvaPulse rear plateau.

`build_control_parts` places the four assembled parts in world coordinates
for collision checks. `build_printable_control_parts` returns the same
geometry oriented flat on Z = 0 for support-free printing.
"""

from __future__ import annotations

import os
import sys
from typing import Dict

_CAD_DIR = os.path.dirname(os.path.abspath(__file__))
if _CAD_DIR not in sys.path:
    sys.path.insert(0, _CAD_DIR)

import FreeCAD
import Part

from cad_utils import make_box_xy_centered, make_rounded_rect_prism, safe_cut, safe_fuse
from params import PARAMS

_EPS = 0.02

# One-piece drop-in plunger, sized to the plateau hole and tactile stem.
_CAP_HEAD_D = 8.80
_CAP_HEAD_TOP_ABOVE = 1.80
_CAP_HEAD_BOT_ABOVE = 0.30
_CAP_SHAFT_D = 3.40
_CAP_SHAFT_BOT_BELOW = 0.60
_CAP_HEAD_CHAMFER = 0.35

_KNOB_GAP_ABOVE = 0.25
_KNOB_RIB_H = 0.35
_KNOB_RIB_W = 0.70
_KNOB_SOCKET = 2.30
# Mock SS12D00G3 handle rises to OUTER_H + 2.10; 2.00 mm clears that stem.
_KNOB_SOCKET_DEPTH = 2.00
_KNOB_CORNER_R = 0.60


def _cylinder(radius: float, height: float, x: float, y: float, z0: float):
    solid = Part.makeCylinder(
        float(radius),
        float(height),
        FreeCAD.Vector(float(x), float(y), float(z0)),
        FreeCAD.Vector(0.0, 0.0, 1.0),
    )
    if solid.isNull() or not solid.isValid():
        raise RuntimeError("cylinder construction failed")
    return solid


def _cone_frustum(r1: float, r2: float, height: float, x: float, y: float, z0: float):
    solid = Part.makeCone(
        float(r1),
        float(r2),
        float(height),
        FreeCAD.Vector(float(x), float(y), float(z0)),
        FreeCAD.Vector(0.0, 0.0, 1.0),
    )
    if solid.isNull() or not solid.isValid():
        raise RuntimeError("cone construction failed")
    return solid


def _as_single_solid(shape, name: str):
    if shape.isNull() or not shape.isValid():
        raise RuntimeError(f"{name} is null or invalid")
    solids = list(shape.Solids)
    if len(solids) == 1:
        solid = solids[0]
    elif len(solids) > 1:
        solid = safe_fuse(solids)
        solids = list(solid.Solids)
        if len(solids) != 1:
            raise RuntimeError(f"{name} is not a single solid ({len(solids)} solids)")
        solid = solids[0]
    else:
        raise RuntimeError(f"{name} contains no solids")
    try:
        solid = solid.removeSplitter()
    except Exception:
        pass
    if not solid.isValid():
        raise RuntimeError(f"{name} solid is invalid")
    return solid


def _button_cap_at(cx: float, cy: float, outer_h: float, shaft_d: float):
    head_bot = float(outer_h) + _CAP_HEAD_BOT_ABOVE
    head_top = float(outer_h) + _CAP_HEAD_TOP_ABOVE
    shaft_bot = float(outer_h) - _CAP_SHAFT_BOT_BELOW
    head_h = head_top - head_bot
    shaft_h = head_bot - shaft_bot + _EPS
    head_r = 0.5 * _CAP_HEAD_D
    shaft_r = 0.5 * float(shaft_d)

    shaft = _cylinder(shaft_r, shaft_h, cx, cy, shaft_bot)
    head = _cylinder(head_r, head_h, cx, cy, head_bot)
    cap = safe_fuse([shaft, head])

    # Slight top chamfer so the assembled cap reads as a shallow dome / bevel.
    chamfer_h = min(_CAP_HEAD_CHAMFER, 0.45 * head_h)
    if chamfer_h > 0.05:
        cutter_outer = _cylinder(head_r + 0.40, chamfer_h + _EPS, cx, cy, head_top - chamfer_h)
        keep = _cone_frustum(
            head_r,
            max(0.40, head_r - chamfer_h),
            chamfer_h + _EPS,
            cx,
            cy,
            head_top - chamfer_h,
        )
        ring = safe_cut(cutter_outer, keep)
        cap = safe_cut(cap, ring)
    return _as_single_solid(cap, "button cap")


def _slider_knob_at(cx: float, cy: float, outer_h: float, knob_l: float, knob_w: float, knob_h: float):
    z0 = float(outer_h) + _KNOB_GAP_ABOVE
    body = make_rounded_rect_prism(
        float(knob_l),
        float(knob_w),
        float(knob_h),
        _KNOB_CORNER_R,
        center_xy=(cx, cy),
        z0=z0,
    )

    ribs = []
    rib_span = float(knob_w) - 0.80
    pitch = float(knob_l) / 4.0
    for i in (-1, 0, 1):
        ribs.append(
            make_box_xy_centered(
                _KNOB_RIB_W,
                rib_span,
                _KNOB_RIB_H,
                z0=z0 + float(knob_h) - _EPS,
                cx=cx + i * pitch,
                cy=cy,
            )
        )
    knob = safe_fuse([body] + ribs)

    socket = make_box_xy_centered(
        _KNOB_SOCKET,
        _KNOB_SOCKET,
        _KNOB_SOCKET_DEPTH + _EPS,
        z0=z0 - _EPS,
        cx=cx,
        cy=cy,
    )
    knob = safe_cut(knob, socket)
    return _as_single_solid(knob, "slider knob")


def _place_on_bed_button(cap, cx: float, cy: float, outer_h: float):
    """Flip the assembled cap so the head lies on Z = 0, shaft pointing up."""
    head_top = float(outer_h) + _CAP_HEAD_TOP_ABOVE
    placed = cap.copy()
    placed.translate(FreeCAD.Vector(-cx, -cy, -head_top))
    placed.rotate(FreeCAD.Vector(0.0, 0.0, 0.0), FreeCAD.Vector(1.0, 0.0, 0.0), 180.0)
    bb = placed.BoundBox
    placed.translate(FreeCAD.Vector(0.0, 0.0, -bb.ZMin))
    return _as_single_solid(placed, "printable button cap")


def _place_on_bed_knob(knob, cx: float, cy: float, outer_h: float):
    z0 = float(outer_h) + _KNOB_GAP_ABOVE
    placed = knob.copy()
    placed.translate(FreeCAD.Vector(-cx, -cy, -z0))
    bb = placed.BoundBox
    placed.translate(FreeCAD.Vector(0.0, 0.0, -bb.ZMin))
    return _as_single_solid(placed, "printable slider knob")


def build_control_parts(params=PARAMS) -> Dict[str, Part.Shape]:
    """Return the four control parts in assembled world coordinates."""
    outer_h = float(params["enclosure"]["outer_h"])
    parts: Dict[str, Part.Shape] = {}
    for btn in params["buttons"]:
        key = f"button_cap_{int(btn['id'])}"
        cx, cy, _cz = btn["center"]
        shaft_d = float(btn.get("cap_shaft_d", _CAP_SHAFT_D))
        parts[key] = _button_cap_at(float(cx), float(cy), outer_h, shaft_d)

    slider = params["slider"]
    sx, sy, _sz = slider["center"]
    parts["slider_knob"] = _slider_knob_at(
        float(sx),
        float(sy),
        outer_h,
        float(slider["knob_l"]),
        float(slider["knob_w"]),
        float(slider["knob_h"]),
    )
    return parts


def build_printable_control_parts(params=PARAMS) -> Dict[str, Part.Shape]:
    """Return one button cap and one slider knob oriented for printing."""
    assembled = build_control_parts(params)
    outer_h = float(params["enclosure"]["outer_h"])
    btn = params["buttons"][0]
    cx, cy, _cz = btn["center"]
    slider = params["slider"]
    sx, sy, _sz = slider["center"]
    return {
        "button_cap": _place_on_bed_button(assembled["button_cap_1"], float(cx), float(cy), outer_h),
        "slider_knob": _place_on_bed_knob(assembled["slider_knob"], float(sx), float(sy), outer_h),
    }


def _assert(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def _almost(actual: float, expected: float, tol: float) -> bool:
    return abs(float(actual) - float(expected)) <= float(tol)


def _check_solid(name: str, shape, xmin, xmax, ymin, ymax, zmin, zmax, tol: float = 0.08):
    _assert(shape.isValid(), f"{name} is invalid")
    _assert(len(shape.Solids) == 1, f"{name} is not a single solid")
    _assert(shape.Volume > 1.0, f"{name} volume is too small")
    bb = shape.BoundBox
    print(
        f"{name} bbox "
        f"X[{bb.XMin:.3f},{bb.XMax:.3f}] "
        f"Y[{bb.YMin:.3f},{bb.YMax:.3f}] "
        f"Z[{bb.ZMin:.3f},{bb.ZMax:.3f}] "
        f"vol={shape.Volume:.2f}"
    )
    _assert(_almost(bb.XMin, xmin, tol), f"{name} XMin {bb.XMin:.3f} != {xmin:.3f}")
    _assert(_almost(bb.XMax, xmax, tol), f"{name} XMax {bb.XMax:.3f} != {xmax:.3f}")
    _assert(_almost(bb.YMin, ymin, tol), f"{name} YMin {bb.YMin:.3f} != {ymin:.3f}")
    _assert(_almost(bb.YMax, ymax, tol), f"{name} YMax {bb.YMax:.3f} != {ymax:.3f}")
    _assert(_almost(bb.ZMin, zmin, tol), f"{name} ZMin {bb.ZMin:.3f} != {zmin:.3f}")
    _assert(_almost(bb.ZMax, zmax, tol), f"{name} ZMax {bb.ZMax:.3f} != {zmax:.3f}")


def _run_self_test() -> None:
    print("FreeCAD", ".".join(FreeCAD.Version()[:3]))
    outer_h = float(PARAMS["enclosure"]["outer_h"])
    assembled = build_control_parts(PARAMS)
    _assert(
        set(assembled) == {"button_cap_1", "button_cap_2", "button_cap_3", "slider_knob"},
        "assembled key set",
    )

    head_r = 0.5 * _CAP_HEAD_D
    shaft_bot = outer_h - _CAP_SHAFT_BOT_BELOW
    head_top = outer_h + _CAP_HEAD_TOP_ABOVE
    for btn in PARAMS["buttons"]:
        name = f"button_cap_{int(btn['id'])}"
        cx, cy, _cz = btn["center"]
        _check_solid(
            name,
            assembled[name],
            cx - head_r,
            cx + head_r,
            cy - head_r,
            cy + head_r,
            shaft_bot,
            head_top,
        )

    slider = PARAMS["slider"]
    sx, sy, _sz = slider["center"]
    knob_l = float(slider["knob_l"])
    knob_w = float(slider["knob_w"])
    knob_h = float(slider["knob_h"])
    _check_solid(
        "slider_knob",
        assembled["slider_knob"],
        sx - 0.5 * knob_l,
        sx + 0.5 * knob_l,
        sy - 0.5 * knob_w,
        sy + 0.5 * knob_w,
        outer_h + _KNOB_GAP_ABOVE,
        outer_h + _KNOB_GAP_ABOVE + knob_h + _KNOB_RIB_H,
    )

    printable = build_printable_control_parts(PARAMS)
    _assert(set(printable) == {"button_cap", "slider_knob"}, "printable key set")
    cap_h = _CAP_HEAD_TOP_ABOVE + _CAP_SHAFT_BOT_BELOW
    _check_solid(
        "printable button_cap",
        printable["button_cap"],
        -head_r,
        head_r,
        -head_r,
        head_r,
        0.0,
        cap_h,
    )
    _check_solid(
        "printable slider_knob",
        printable["slider_knob"],
        -0.5 * knob_l,
        0.5 * knob_l,
        -0.5 * knob_w,
        0.5 * knob_w,
        0.0,
        knob_h + _KNOB_RIB_H,
    )
    print("PASS  controls_parts")


if __name__ == "__main__":
    _run_self_test()
