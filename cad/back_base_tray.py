"""Screw-on lower base plate and ESP32-S3 tray for the EvaPulse enclosure.

The plate is the Z = 0 .. BASE_T slice of PROFILE_OUTER_YZ, so the 15 deg
reclined front edge continues to the desk. An alignment lip, M3 holes,
desk-foot recesses, ESP32 cradle, amp-bay locators, and vents complete
the printable solid.
"""

from __future__ import annotations

import os
import sys
from typing import Dict, List, Sequence, Tuple

_CAD_DIR = os.path.dirname(os.path.abspath(__file__))
if _CAD_DIR not in sys.path:
    sys.path.insert(0, _CAD_DIR)

import FreeCAD
import Part

from cad_utils import (
    check_interference,
    make_box_xy_centered,
    make_stadium_slot,
    safe_cut,
    safe_fuse,
)
from params import PARAMS, PROFILE_INNER_YZ, PROFILE_OUTER_YZ

Vec2 = Tuple[float, float]

_EPS = 0.05
_FILLET_TOL = 0.08


def _p(params: Dict, *keys, default=None):
    node = params
    for key in keys:
        node = node[key]
    return default if node is None else node


def _front_y_at_z(z: float, params: Dict) -> float:
    y_top = float(params["enclosure"]["y_front_top"])
    z_top = float(params["enclosure"]["z_front_top"])
    if z_top <= 1.0e-12:
        return 0.0
    return float(z) * (y_top / z_top)


def _inner_front_y_at_z(z: float) -> float:
    y0, z0 = PROFILE_INNER_YZ[0]
    y1, z1 = PROFILE_INNER_YZ[4]
    dz = z1 - z0
    if abs(dz) <= 1.0e-12:
        return float(y0)
    t = (float(z) - z0) / dz
    return float(y0) + t * (float(y1) - float(y0))


def _yz_wire_at_x(points_yz: Sequence[Vec2], x: float) -> Part.Wire:
    vectors = [FreeCAD.Vector(float(x), float(y), float(z)) for y, z in points_yz]
    vectors.append(vectors[0])
    wire = Part.makePolygon(vectors)
    if not wire.isClosed():
        raise RuntimeError("YZ profile wire is not closed")
    return wire


def _extrude_yz_profile(points_yz: Sequence[Vec2], x0: float, width: float):
    wire = _yz_wire_at_x(points_yz, x0)
    face = Part.Face(wire)
    solid = face.extrude(FreeCAD.Vector(float(width), 0.0, 0.0))
    if solid.isNull() or not solid.isValid():
        raise RuntimeError("YZ profile extrusion failed")
    return solid


def _corner_fillet_edges(shape, half_w: float, outer_d: float, y_front_top: float) -> List:
    """Return the 4 outer side-corner edges of the full enclosure extrusion."""
    edges = []
    for edge in shape.Edges:
        verts = edge.Vertexes
        if len(verts) < 2:
            continue
        p0 = verts[0].Point
        p1 = verts[-1].Point
        if abs(abs(p0.x) - half_w) > _FILLET_TOL or abs(abs(p1.x) - half_w) > _FILLET_TOL:
            continue
        if abs(p0.x - p1.x) > _FILLET_TOL:
            continue
        on_rear = abs(p0.y - outer_d) <= _FILLET_TOL and abs(p1.y - outer_d) <= _FILLET_TOL
        on_front = (
            min(p0.y, p1.y) <= _FILLET_TOL
            and max(p0.y, p1.y) <= y_front_top + 0.20
            and abs(p0.z - p1.z) > 1.0
        )
        if not (on_rear or on_front):
            continue
        # Skip edges that run along Y on a constant-Z rim.
        if abs(p0.z - p1.z) <= _FILLET_TOL and abs(p0.y - p1.y) > _FILLET_TOL:
            continue
        if edge.Length < 1.0:
            continue
        edges.append(edge)
    return edges


def _fillet_outer_corners(shape, radius: float, half_w: float, outer_d: float, y_front_top: float):
    edges = _corner_fillet_edges(shape, half_w, outer_d, y_front_top)
    if len(edges) != 4:
        raise RuntimeError(f"expected 4 outer corner edges, found {len(edges)}")
    try:
        filleted = shape.makeFillet(float(radius), edges)
    except Exception:
        filleted = shape.makeFillet(float(radius) * 0.92, edges)
    if filleted.isNull() or not filleted.isValid():
        raise RuntimeError("outer corner fillet failed")
    return filleted


def _clip_solid_to_base(shape, half_w: float, outer_d: float, base_t: float):
    clip = Part.makeBox(
        2.0 * half_w + 4.0,
        outer_d + 4.0,
        float(base_t),
        FreeCAD.Vector(-half_w - 2.0, -2.0, 0.0),
    )
    clipped = shape.common(clip)
    if clipped.isNull() or not clipped.isValid():
        raise RuntimeError("base-plane clip failed")
    return clipped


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


def _lip_yz_ring(
    y_front_outer: float,
    y_rear_outer: float,
    y_front_inner: float,
    y_rear_inner: float,
    z0: float,
    height: float,
    x_outer: float,
    x_inner: float,
):
    """Vertical alignment-lip ring with a rectangular Y span."""
    outer = make_box_xy_centered(
        2.0 * x_outer,
        y_rear_outer - y_front_outer,
        height,
        z0=z0,
        cx=0.0,
        cy=0.5 * (y_front_outer + y_rear_outer),
    )
    inner = make_box_xy_centered(
        2.0 * x_inner,
        y_rear_inner - y_front_inner,
        height + 2.0 * _EPS,
        z0=z0 - _EPS,
        cx=0.0,
        cy=0.5 * (y_front_inner + y_rear_inner),
    )
    return safe_cut(outer, inner)


def _build_alignment_lip(params: Dict):
    enclosure = params["enclosure"]
    print_cfg = params["print"]
    screws = params["screws"]
    esp = params["esp32"]

    wall = float(enclosure["wall"])
    base_t = float(enclosure["base_t"])
    half_w = 0.5 * float(enclosure["outer_w"])
    outer_d = float(enclosure["outer_d"])
    tol = float(print_cfg["tolerance_mm"])
    inset = wall + tol
    lip_w = 1.60
    lip_h = 1.50
    z0 = base_t
    lip_top = z0 + lip_h

    x_outer = half_w - inset
    x_inner = x_outer - lip_w
    y_rear_outer = outer_d - inset
    y_rear_inner = y_rear_outer - lip_w

    # Keep the lip inside the shell cavity through the full lip height.
    # The reclined inner front is tightest at the lip top.
    y_front_spec = _front_y_at_z(base_t, params) + inset
    y_front_clear = _inner_front_y_at_z(lip_top) + tol
    y_front_outer = max(y_front_spec, y_front_clear)
    y_front_inner = y_front_outer + lip_w

    lip = _lip_yz_ring(
        y_front_outer,
        y_rear_outer,
        y_front_inner,
        y_rear_inner,
        z0,
        lip_h,
        x_outer,
        x_inner,
    )

    boss_keep_r = 0.5 * float(screws["boss_od"]) + 1.20
    notch_h = lip_h + 2.0 * _EPS
    notches = []
    for x, y in screws["boss_xy"]:
        notches.append(_cylinder(boss_keep_r, notch_h, float(x), float(y), z0 - _EPS))

    usb_half = 0.5 * float(esp["usb_window_w"]) + 2.0
    usb_notch = make_box_xy_centered(
        2.0 * usb_half,
        (y_rear_outer - y_rear_inner) + 2.0,
        notch_h,
        z0=z0 - _EPS,
        cx=0.0,
        cy=0.5 * (y_rear_inner + y_rear_outer),
    )
    notches.append(usb_notch)

    # Front bosses carry gussets that run forward to the reclined inner wall.
    # A circular boss keep-out does not reach the front lip, so open a slot.
    outer_d = float(params["enclosure"]["outer_d"])
    gusset_slot_w = float(screws["boss_od"]) + 2.40
    for x, y in screws["boss_xy"]:
        if float(y) >= 0.5 * outer_d:
            continue
        slot_y0 = y_front_outer - 0.40
        slot_y1 = float(y) + 0.5 * float(screws["boss_od"]) + 1.20
        notches.append(
            make_box_xy_centered(
                gusset_slot_w,
                slot_y1 - slot_y0,
                notch_h,
                z0=z0 - _EPS,
                cx=float(x),
                cy=0.5 * (slot_y0 + slot_y1),
            )
        )
    return safe_cut(lip, notches)


def _screw_cuts(params: Dict) -> List:
    screws = params["screws"]
    base_t = float(params["enclosure"]["base_t"])
    hole_r = 0.5 * float(screws["clearance_hole_d"])
    cb_r = 0.5 * float(screws["head_cbore_d"])
    cb_h = float(screws["head_cbore_h"])
    cuts = []
    for x, y in screws["boss_xy"]:
        cuts.append(_cylinder(hole_r, base_t + 2.0 * _EPS, float(x), float(y), -_EPS))
        cuts.append(_cylinder(cb_r, cb_h + _EPS, float(x), float(y), -_EPS))
    return cuts


def _foot_cuts(params: Dict) -> List:
    enclosure = params["enclosure"]
    recess_d = 8.40
    recess_h = 0.60
    cuts = []
    for x, y in enclosure["foot_xy"]:
        cuts.append(
            _cylinder(0.5 * recess_d, recess_h + _EPS, float(x), float(y), -_EPS)
        )
    return cuts


def _esp_keepout(params: Dict, inflate_xy: float = 0.0, z_extra: float = 0.0):
    esp = params["esp32"]
    pcb_w = float(esp["pcb_w"])
    y_min = float(esp["pcb_y_min"]) - inflate_xy
    y_max = float(esp["pcb_y_max"]) + inflate_xy
    z0 = float(esp["pcb_z_bottom"])
    z1 = float(esp["header_z_top"]) + z_extra
    return make_box_xy_centered(
        pcb_w + 2.0 * inflate_xy,
        y_max - y_min,
        z1 - z0,
        z0=z0,
        cx=0.0,
        cy=0.5 * (y_min + y_max),
    )


def _usb_overhang_keepout(params: Dict):
    esp = params["esp32"]
    enclosure = params["enclosure"]
    y0 = float(esp["pcb_y_max"])
    y1 = float(enclosure["outer_d"]) + 1.0
    z0 = float(esp["pcb_z_bottom"])
    z1 = float(esp["header_z_top"]) + 2.0
    return make_box_xy_centered(
        float(esp["pcb_w"]) + 1.0,
        y1 - y0,
        z1 - z0,
        z0=z0,
        cx=0.0,
        cy=0.5 * (y0 + y1),
    )


def _amp_obb(params: Dict, inflate: float = 0.0):
    amp = params["amp_bay"]
    pos = amp["pos"]
    return make_box_xy_centered(
        float(amp["w"]) + 2.0 * inflate,
        float(amp["l"]) + 2.0 * inflate,
        float(amp["h"]) + 2.0 * inflate,
        z0=float(pos[2]) - 0.5 * float(amp["h"]) - inflate,
        cx=float(pos[0]),
        cy=float(pos[1]),
    )


def _standoff_centers(params: Dict) -> List[Tuple[float, float]]:
    esp = params["esp32"]
    half_w = 0.5 * float(esp["pcb_w"])
    y_min = float(esp["pcb_y_min"])
    y_max = float(esp["pcb_y_max"])
    inset_x = 3.20
    inset_y = 4.00
    xs = (-(half_w - inset_x), half_w - inset_x)
    ys = (y_min + inset_y, y_max - inset_y)
    return [(x, y) for x in xs for y in ys]


def _build_esp_cradle(params: Dict):
    enclosure = params["enclosure"]
    print_cfg = params["print"]
    esp = params["esp32"]

    base_t = float(enclosure["base_t"])
    tol = float(print_cfg["tolerance_mm"])
    pcb_w = float(esp["pcb_w"])
    y_min = float(esp["pcb_y_min"])
    y_max = float(esp["pcb_y_max"])
    z_pcb = float(esp["pcb_z_bottom"])
    wall_top = z_pcb + 2.20
    wall_h = wall_top - base_t
    standoff_h = z_pcb - base_t
    half_pcb = 0.5 * pcb_w

    parts = []
    pad_x = 5.00
    pad_y = 6.00
    for x, y in _standoff_centers(params):
        parts.append(
            make_box_xy_centered(pad_x, pad_y, standoff_h, z0=base_t, cx=x, cy=y)
        )

    wall_t = 2.00
    inner_x = half_pcb + tol
    wall_y0 = y_min
    wall_y1 = y_max
    wall_len = wall_y1 - wall_y0
    wall_cy = 0.5 * (wall_y0 + wall_y1)

    # +X cradle wall stays continuous; -X wall is split around the amp bay.
    parts.append(
        make_box_xy_centered(
            wall_t,
            wall_len,
            wall_h,
            z0=base_t,
            cx=inner_x + 0.5 * wall_t,
            cy=wall_cy,
        )
    )

    amp = params["amp_bay"]
    amp_y = float(amp["pos"][1])
    amp_half_l = 0.5 * float(amp["l"])
    neighbor = float(print_cfg["neighbor_clearance_mm"])
    gap_y0 = amp_y - amp_half_l - neighbor
    gap_y1 = amp_y + amp_half_l + neighbor
    left_cx = -(inner_x + 0.5 * wall_t)

    front_len = max(0.0, gap_y0 - wall_y0)
    if front_len >= 2.0:
        parts.append(
            make_box_xy_centered(
                wall_t,
                front_len,
                wall_h,
                z0=base_t,
                cx=left_cx,
                cy=wall_y0 + 0.5 * front_len,
            )
        )
    rear_len = max(0.0, wall_y1 - gap_y1)
    if rear_len >= 2.0:
        parts.append(
            make_box_xy_centered(
                wall_t,
                rear_len,
                wall_h,
                z0=base_t,
                cx=left_cx,
                cy=gap_y1 + 0.5 * rear_len,
            )
        )

    backstop_t = 2.20
    backstop_front_face = y_min - tol
    backstop_cy = backstop_front_face - 0.5 * backstop_t
    backstop_w = 2.0 * (inner_x + wall_t)
    parts.append(
        make_box_xy_centered(
            backstop_w,
            backstop_t,
            wall_h,
            z0=base_t,
            cx=0.0,
            cy=backstop_cy,
        )
    )
    return safe_fuse(parts)


def _locator_block(lx: float, ly: float, height: float, cx: float, cy: float, z0: float):
    return make_box_xy_centered(lx, ly, height, z0=z0, cx=cx, cy=cy)


def _build_amp_locators(params: Dict):
    print_cfg = params["print"]
    amp = params["amp_bay"]
    enclosure = params["enclosure"]
    screws = params["screws"]

    base_t = float(enclosure["base_t"])
    tol = float(print_cfg["tolerance_mm"])
    neighbor = float(print_cfg["neighbor_clearance_mm"])
    loc_t = 2.00
    loc_h = 2.40
    loc_arm = 5.00

    cx = float(amp["pos"][0])
    cy = float(amp["pos"][1])
    half_w = 0.5 * float(amp["w"])
    half_l = 0.5 * float(amp["l"])
    x_min = cx - half_w
    x_max = cx + half_w
    y_min = cy - half_l
    y_max = cy + half_l

    # Stay outside the reserved amp OBB, with print clearance.
    left = x_min - tol
    right = x_max + tol
    front = y_min - tol
    rear = y_max + tol

    cradle_left_outer = -(0.5 * float(params["esp32"]["pcb_w"]) + tol + loc_t)
    right_limit = cradle_left_outer - neighbor

    parts = []

    def add_l(x_edge: float, y_edge: float, sx: float, sy: float, allow_x_arm: bool):
        # sx/sy are outward signs: -1 toward -axis, +1 toward +axis.
        x_arm_cx = x_edge + sx * 0.5 * loc_t
        y_arm_cy = y_edge + sy * 0.5 * loc_t
        if allow_x_arm:
            parts.append(
                _locator_block(
                    loc_t,
                    loc_arm,
                    loc_h,
                    x_arm_cx,
                    y_edge - sy * 0.5 * loc_arm,
                    base_t,
                )
            )
        parts.append(
            _locator_block(
                loc_arm,
                loc_t,
                loc_h,
                x_edge - sx * 0.5 * loc_arm,
                y_arm_cy,
                base_t,
            )
        )

    # Left-side corners face away from the ESP32, so both L arms fit.
    add_l(left, front, -1.0, -1.0, True)
    add_l(left, rear, -1.0, 1.0, True)

    # Right-side corners face the ESP32 cradle. Keep only the Y-edge tabs
    # and clamp them left of the cradle by the neighbor clearance.
    for y_edge, sy in ((front, -1.0), (rear, 1.0)):
        tab_right = min(right, right_limit)
        tab_left = tab_right - loc_arm
        tab_cx = 0.5 * (tab_left + tab_right)
        parts.append(
            _locator_block(
                loc_arm,
                loc_t,
                loc_h,
                tab_cx,
                y_edge + sy * 0.5 * loc_t,
                base_t,
            )
        )

    fused = safe_fuse(parts)

    # Drop any locator material that would violate boss or amp keep-outs.
    cuts = [_amp_obb(params, inflate=tol)]
    boss_r = 0.5 * float(screws["boss_od"]) + neighbor
    for x, y in screws["boss_xy"]:
        cuts.append(_cylinder(boss_r, loc_h + 2.0 * _EPS, float(x), float(y), base_t - _EPS))
    return safe_cut(fused, cuts)


def _vent_cuts(params: Dict) -> List:
    enclosure = params["enclosure"]
    esp = params["esp32"]
    base_t = float(enclosure["base_t"])
    y_c = 0.5 * (float(esp["pcb_y_min"]) + float(esp["pcb_y_max"]))
    slot_l = 14.0
    slot_w = 2.0
    depth = base_t + 2.0 * _EPS
    ys = (y_c - 18.0, y_c - 6.0, y_c + 6.0, y_c + 18.0)
    cuts = []
    for y in ys:
        slot = make_stadium_slot(slot_l, slot_w, depth)
        slot.translate(FreeCAD.Vector(0.0, float(y), -_EPS))
        cuts.append(slot)
    return cuts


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
    if not solid.isValid():
        raise RuntimeError(f"{name} solid is invalid")
    try:
        solid = solid.removeSplitter()
    except Exception:
        pass
    return solid


def build_base_tray(params=PARAMS) -> Part.Shape:
    """Return the watertight screw-on base plate and ESP32-S3 tray solid."""
    enclosure = params["enclosure"]
    half_w = 0.5 * float(enclosure["outer_w"])
    outer_d = float(enclosure["outer_d"])
    base_t = float(enclosure["base_t"])
    fillet_r = float(enclosure["corner_fillet"])

    # Fillet the full enclosure corners first so the 2.50 mm radius matches
    # the upper shell, then clip to the base-plate Z band. Filleting the
    # short clipped front edges directly is unstable on a 2.80 mm plate.
    full_outer = _extrude_yz_profile(PROFILE_OUTER_YZ, -half_w, 2.0 * half_w)
    full_outer = _fillet_outer_corners(
        full_outer,
        fillet_r,
        half_w,
        outer_d,
        float(enclosure["y_front_top"]),
    )
    plate = _clip_solid_to_base(full_outer, half_w, outer_d, base_t)
    plate = _as_single_solid(plate, "base plate")

    body = safe_fuse(
        [
            plate,
            _build_alignment_lip(params),
            _build_esp_cradle(params),
            _build_amp_locators(params),
        ]
    )

    cuts = []
    cuts.extend(_screw_cuts(params))
    cuts.extend(_foot_cuts(params))
    cuts.extend(_vent_cuts(params))
    body = safe_cut(body, cuts)

    # Guarantee the ESP32 PCB and USB-C overhang volumes stay empty.
    keepouts = [
        _esp_keepout(params, inflate_xy=0.0, z_extra=0.40),
        _usb_overhang_keepout(params),
        _amp_obb(params, inflate=0.0),
    ]
    body = safe_cut(body, keepouts)
    return _as_single_solid(body, "base tray")


def _shell_cavity_proxy(params: Dict):
    """Inner cavity used only to verify the alignment lip self-centers."""
    enclosure = params["enclosure"]
    half_inner = 0.5 * float(enclosure["inner_w"])
    outer_h = float(enclosure["outer_h"])
    # Extrude the inner YZ profile through the lip band and a little above.
    wire = _yz_wire_at_x(PROFILE_INNER_YZ, -half_inner)
    cavity = Part.Face(wire).extrude(FreeCAD.Vector(2.0 * half_inner, 0.0, 0.0))
    # Keep only the lower cavity that the lip actually enters.
    clip = make_box_xy_centered(
        float(enclosure["outer_w"]) + 4.0,
        float(enclosure["outer_d"]) + 4.0,
        outer_h,
        z0=float(enclosure["base_t"]),
        cx=0.0,
        cy=0.5 * float(enclosure["outer_d"]),
    )
    return cavity.common(clip)


def _assert(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def _almost(actual: float, expected: float, tol: float) -> bool:
    return abs(float(actual) - float(expected)) <= float(tol)


def _optimal_bbox(shape):
    try:
        return shape.optimalBoundingBox()
    except Exception:
        return shape.BoundBox


def _run_self_test() -> None:
    print("FreeCAD", ".".join(FreeCAD.Version()[:3]))
    tray = build_base_tray(PARAMS)
    bb = _optimal_bbox(tray)
    enclosure = PARAMS["enclosure"]
    esp = PARAMS["esp32"]
    outer_w = float(enclosure["outer_w"])
    outer_d = float(enclosure["outer_d"])
    base_t = float(enclosure["base_t"])
    wall_top = float(esp["pcb_z_bottom"]) + 2.20

    print(
        "base tray bbox "
        f"X[{bb.XMin:.3f},{bb.XMax:.3f}] "
        f"Y[{bb.YMin:.3f},{bb.YMax:.3f}] "
        f"Z[{bb.ZMin:.3f},{bb.ZMax:.3f}] "
        f"vol={tray.Volume:.2f}"
    )

    _assert(tray.isValid(), "base tray is not valid")
    _assert(len(tray.Solids) == 1, f"expected 1 solid, got {len(tray.Solids)}")
    _assert(tray.Volume > 1000.0, "base tray volume is unexpectedly small")
    _assert(_almost(bb.XMin, -0.5 * outer_w, 0.05), "XMin")
    _assert(_almost(bb.XMax, 0.5 * outer_w, 0.05), "XMax")
    _assert(_almost(bb.YMin, 0.0, 0.05), "YMin")
    _assert(_almost(bb.YMax, outer_d, 0.05), "YMax")
    _assert(_almost(bb.ZMin, 0.0, 0.05), "ZMin")
    _assert(_almost(bb.ZMax, wall_top, 0.08), "ZMax")
    _assert(bb.ZMax > base_t + 1.40, "alignment lip / cradle missing")

    pcb_keep = _esp_keepout(PARAMS)
    hit, vol = check_interference(tray, pcb_keep, tol_mm3=0.01)
    _assert((not hit) and vol <= 0.01, f"ESP32 PCB keep-out collision {vol:.4f} mm^3")

    usb_keep = _usb_overhang_keepout(PARAMS)
    hit, vol = check_interference(tray, usb_keep, tol_mm3=0.01)
    _assert((not hit) and vol <= 0.01, f"USB-C overhang collision {vol:.4f} mm^3")

    amp_keep = _amp_obb(PARAMS)
    hit, vol = check_interference(tray, amp_keep, tol_mm3=0.01)
    _assert((not hit) and vol <= 0.01, f"amp bay collision {vol:.4f} mm^3")

    cavity = _shell_cavity_proxy(PARAMS)
    lip_band = make_box_xy_centered(
        outer_w + 2.0,
        outer_d + 2.0,
        1.50,
        z0=base_t,
        cx=0.0,
        cy=0.5 * outer_d,
    )
    lip_only = tray.common(lip_band)
    # Lip must sit inside the shell cavity; leftover outside is a collision.
    if lip_only.Volume > 1.0:
        outside = lip_only.cut(cavity)
        outside_vol = abs(float(outside.Volume)) if not outside.isNull() else 0.0
        _assert(outside_vol <= 0.20, f"alignment lip collides with shell cavity ({outside_vol:.3f} mm^3)")

    print("PASS  build_base_tray")


if __name__ == "__main__":
    _run_self_test()
