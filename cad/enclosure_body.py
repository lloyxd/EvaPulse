"""Upper main enclosure shell for the EvaPulse desk-buddy.

Builds a single watertight, 3D-printable solid for the shell that mates
with the screw-on base plate at Z = BASE_T.
"""

from __future__ import annotations

import math
import os
import sys
from typing import Dict, List, Sequence, Tuple

# Allow `python cad/enclosure_body.py` from the repo root and FreeCAD's interpreter.
_CAD_DIR = os.path.dirname(os.path.abspath(__file__))
if _CAD_DIR not in sys.path:
    sys.path.insert(0, _CAD_DIR)

import FreeCAD
import Part

from cad_utils import (
    make_box_centered,
    make_placement_from_frame,
    make_rounded_rect_prism,
    make_stadium_slot,
    safe_cut,
    safe_fuse,
)
from params import PARAMS, PROFILE_INNER_YZ, PROFILE_OUTER_YZ

Vec3 = Tuple[float, float, float]
Vec2 = Tuple[float, float]

_EPS = 1.0e-7
_CUT_OVERSHOOT = 1.20
_FUSE_OVERLAP = 0.40
_CHAMFER_DEPTH = 0.70
_RAIL_T = 2.00


def _v(xyz: Sequence[float]) -> FreeCAD.Vector:
    return FreeCAD.Vector(float(xyz[0]), float(xyz[1]), float(xyz[2]))


def _as_single_solid(shape, operation: str):
    if shape is None or shape.isNull():
        raise RuntimeError(f"{operation} produced a null shape")
    solids = list(shape.Solids)
    if len(solids) == 1:
        solid = solids[0]
    elif len(solids) > 1:
        solid = solids[0]
        for extra in solids[1:]:
            solid = solid.fuse(extra)
        try:
            solid = solid.removeSplitter()
        except Exception:
            pass
        if len(solid.Solids) != 1:
            raise RuntimeError(
                f"{operation} produced {len(solid.Solids)} solids; expected 1"
            )
        solid = solid.Solids[0]
    else:
        raise RuntimeError(f"{operation} produced no solids")
    if not solid.isValid():
        raise RuntimeError(f"{operation} produced an invalid solid")
    if float(solid.Volume) <= 0.0:
        raise RuntimeError(f"{operation} produced a non-positive volume")
    return solid


def _refine_solid(shape, operation: str):
    try:
        refined = shape.removeSplitter()
        if refined is not None and (not refined.isNull()) and refined.isValid():
            shape = refined
    except Exception:
        pass
    return _as_single_solid(shape, operation)


def _extrude_yz_profile(profile: Sequence[Vec2], x0: float, width: float):
    if len(profile) < 3:
        raise ValueError("YZ profile needs at least 3 points")
    points = [FreeCAD.Vector(float(x0), float(y), float(z)) for y, z in profile]
    if (points[0] - points[-1]).Length > _EPS:
        points.append(points[0])
    wire = Part.makePolygon(points)
    face = Part.Face(wire)
    solid = face.extrude(FreeCAD.Vector(float(width), 0.0, 0.0))
    return _as_single_solid(solid, "extrude_yz_profile")


def _extend_inner_profile_down(profile: Sequence[Vec2], z_floor: float) -> List[Vec2]:
    """Drop the inner cavity floor below Z=0 while keeping the reclined front wall."""
    pts = [(float(y), float(z)) for y, z in profile]
    # PROFILE_INNER_YZ is CCW: front-bottom, rear-bottom, rear-top, plateau, front-top.
    y_fb, z_fb = pts[0]
    y_ft, z_ft = pts[-1]
    dz = z_ft - z_fb
    if abs(dz) < _EPS:
        y_front = y_fb
    else:
        t = (float(z_floor) - z_fb) / dz
        y_front = y_fb + t * (y_ft - y_fb)
    extended = [(y_front, float(z_floor)), (pts[1][0], float(z_floor))]
    extended.extend(pts[2:])
    return extended


def _edge_direction(edge) -> FreeCAD.Vector:
    p0 = edge.Vertexes[0].Point
    p1 = edge.Vertexes[-1].Point
    delta = p1 - p0
    if delta.Length < _EPS:
        return FreeCAD.Vector(0.0, 0.0, 0.0)
    delta.normalize()
    return delta


def _fillet_outer_corners(solid, radius: float, half_w: float):
    """Fillet outer side-wall corner edges; fall back if OCC rejects the set."""
    radius = float(radius)
    candidates = []
    for edge in solid.Edges:
        if len(edge.Vertexes) < 2:
            continue
        xs = [v.Point.x for v in edge.Vertexes]
        if min(abs(abs(x) - half_w) for x in xs) > 0.08:
            continue
        if max(abs(x) for x in xs) < half_w - 0.08:
            continue
        direction = _edge_direction(edge)
        # Corner edges run in YZ (front tilt or rear vertical), not along X.
        if abs(direction.x) > 0.25:
            continue
        if edge.Length < 4.0:
            continue
        candidates.append(edge)

    attempts = [candidates]
    # Rear verticals only, then each edge alone, then skip fillets.
    rear = []
    for edge in candidates:
        ys = [v.Point.y for v in edge.Vertexes]
        if min(ys) > 80.0:
            rear.append(edge)
    if rear:
        attempts.append(rear)
    for edge in candidates:
        attempts.append([edge])
    attempts.append([])

    last_error = None
    for edges in attempts:
        if not edges:
            return solid, 0.0, 0
        try:
            filleted = solid.makeFillet(radius, edges)
            if filleted.isValid() and len(filleted.Solids) == 1:
                return filleted, radius, len(edges)
        except Exception as exc:
            last_error = exc
        try:
            filleted = solid.makeFillet(max(1.20, radius * 0.6), edges)
            if filleted.isValid() and len(filleted.Solids) == 1:
                return filleted, max(1.20, radius * 0.6), len(edges)
        except Exception as exc:
            last_error = exc
    if last_error is not None:
        print(f"warning: outer corner fillets skipped ({last_error})")
    return solid, 0.0, 0


def _cut_below_z(solid, z_min: float, outer_w: float, outer_d: float):
    pad = 12.0
    z0 = float(z_min) - 20.0
    cutter = Part.makeBox(
        float(outer_w) + 2.0 * pad,
        float(outer_d) + 2.0 * pad,
        float(z_min) - z0,
        FreeCAD.Vector(-0.5 * float(outer_w) - pad, -pad, z0),
    )
    return _refine_solid(safe_cut(solid, cutter), "cut_below_base")


def _place_on_frame(shape, origin: Vec3, normal: Vec3, u_axis: Vec3):
    """Map a shape built in a local frame onto a world plane frame."""
    placed = shape.copy()
    frame = make_placement_from_frame(origin, normal, u_axis)
    placed.Placement = frame.multiply(placed.Placement)
    return placed


def _local_box(lx: float, ly: float, lz: float, center_local: Vec3, origin, normal, u_axis):
    box = make_box_centered(lx, ly, lz, center=center_local)
    return _place_on_frame(box, origin, normal, u_axis)


def _rect_wire_xy(hx: float, hy: float, z: float):
    pts = [
        FreeCAD.Vector(-hx, -hy, z),
        FreeCAD.Vector(hx, -hy, z),
        FreeCAD.Vector(hx, hy, z),
        FreeCAD.Vector(-hx, hy, z),
        FreeCAD.Vector(-hx, -hy, z),
    ]
    return Part.makePolygon(pts)


def _display_window_cutter(params: Dict):
    display = params["display"]
    plane = display["plane"]
    wall = float(params["enclosure"]["wall"])
    window_w = float(display["window_w"])
    window_h = float(display["window_h"])
    depth = wall + 2.0 * _CUT_OVERSHOOT
    cutter = make_box_centered(window_w, window_h, depth, center=(0.0, 0.0, 0.0))
    return _place_on_frame(cutter, plane["origin"], plane["normal"], plane["u_axis"])


def _display_chamfer_cutter(params: Dict):
    display = params["display"]
    plane = display["plane"]
    window_w = float(display["window_w"])
    window_h = float(display["window_h"])
    chamfer = _CHAMFER_DEPTH
    # 45 deg bevel: at the outer face the aperture is window + 2*chamfer.
    inner = _rect_wire_xy(0.5 * window_w, 0.5 * window_h, -chamfer)
    outer = _rect_wire_xy(
        0.5 * window_w + chamfer + _CUT_OVERSHOOT,
        0.5 * window_h + chamfer + _CUT_OVERSHOOT,
        _CUT_OVERSHOOT,
    )
    loft = Part.makeLoft([inner, outer], True, True)
    loft = _as_single_solid(loft, "display_chamfer_loft")
    return _place_on_frame(loft, plane["origin"], plane["normal"], plane["u_axis"])


def _display_cradle(params: Dict):
    """Stepped inward glass + PCB retention rails on the 15 deg front wall."""
    display = params["display"]
    inner_center = display["inner_center"]
    plane = display["plane"]
    origin = inner_center
    normal = plane["normal"]
    u_axis = plane["u_axis"]

    glass_w = float(display["glass_pocket_w"])
    glass_h = float(display["glass_pocket_h"])
    glass_d = float(display["glass_pocket_d"])
    glass_t = float(display["glass_t"])
    pcb_w = float(display["pcb_pocket_w"])
    pcb_h = float(display["pcb_pocket_h"])
    pcb_d = float(display["pcb_pocket_d"])
    pcb_t = float(display["pcb_t"])
    pcb_x = float(display["pcb_x_center"])

    # The physical PCB sits immediately behind the 2.10 mm glass, so glass-pocket
    # rails stop at glass_t, with a short rearward overlap into the PCB rails.
    # The 2.25 mm pocket depth is kept as clearance void into the stepped seat.
    # Local +Z is outward; inward is -Z.
    glass_rail_d = min(glass_d, glass_t)
    glass_outer = _local_box(
        glass_w + 2.0 * _RAIL_T,
        glass_h + 2.0 * _RAIL_T,
        glass_rail_d + _FUSE_OVERLAP,
        (0.0, 0.0, 0.5 * (_FUSE_OVERLAP - glass_rail_d)),
        origin,
        normal,
        u_axis,
    )
    glass_void = _local_box(
        glass_w,
        glass_h,
        glass_d + _FUSE_OVERLAP + 0.40,
        (0.0, 0.0, 0.5 * (_FUSE_OVERLAP - glass_d) - 0.10),
        origin,
        normal,
        u_axis,
    )
    glass_rails = safe_cut(glass_outer, glass_void)

    # PCB rails begin at the glass back so they cannot grow a skin into the
    # glass or PCB keep-out. The pocket void punches fully through those rails.
    pcb_z_front = -glass_t
    pcb_rail_h = pcb_d + 0.20
    pcb_outer = _local_box(
        pcb_w + 2.0 * _RAIL_T,
        pcb_h + 2.0 * _RAIL_T,
        pcb_rail_h,
        (pcb_x, 0.0, pcb_z_front - 0.5 * pcb_rail_h),
        origin,
        normal,
        u_axis,
    )
    pcb_void_front = -glass_t + 0.02
    pcb_void_back = pcb_z_front - pcb_rail_h - 0.30
    pcb_void = _local_box(
        pcb_w,
        pcb_h,
        pcb_void_front - pcb_void_back,
        (pcb_x, 0.0, 0.5 * (pcb_void_front + pcb_void_back)),
        origin,
        normal,
        u_axis,
    )
    pcb_rails = safe_cut(pcb_outer, pcb_void)

    # Open the +X header edge for wire routing, including a keep-out slot.
    header_cut = _local_box(
        _RAIL_T + 3.20,
        pcb_h + 2.0 * _RAIL_T + 1.00,
        pcb_d + glass_d + 2.0 * _CUT_OVERSHOOT,
        (
            pcb_x + 0.5 * pcb_w + 0.5 * _RAIL_T + 0.40,
            0.0,
            -0.5 * (glass_t + pcb_d),
        ),
        origin,
        normal,
        u_axis,
    )
    pcb_rails = safe_cut(pcb_rails, header_cut)

    # Snap ribs sit behind the PCB in the remaining pocket depth so they retain
    # the board without occupying the glass/PCB keep-out.
    clip_h = max(0.20, pcb_d - pcb_t - 0.04)
    clip_t = 1.10
    clip_z = -(glass_t + pcb_t + 0.5 * clip_h + 0.02)
    clips = []
    clip_specs = (
        (pcb_x - 0.5 * pcb_w + 0.15, 0.0, clip_t, 6.0),
        (pcb_x, 0.5 * pcb_h - 0.15, 7.0, clip_t),
        (pcb_x, -0.5 * pcb_h + 0.15, 7.0, clip_t),
    )
    for cx, cy, lx, ly in clip_specs:
        clips.append(
            _local_box(
                lx,
                ly,
                clip_h,
                (cx, cy, clip_z),
                origin,
                normal,
                u_axis,
            )
        )

    cradle = safe_fuse([glass_rails, pcb_rails] + clips)
    return _as_single_solid(cradle, "display_cradle")


def _hex_grille_centers(field_d: float, hole_d: float, pitch: float) -> List[Vec2]:
    r_max = 0.5 * float(field_d) - 0.5 * float(hole_d) - 0.05
    pitch = float(pitch)
    n = int(math.ceil((0.5 * field_d) / pitch)) + 2
    centers: List[Vec2] = []
    sqrt3_2 = math.sqrt(3.0) / 2.0
    for q in range(-n, n + 1):
        for r in range(-n, n + 1):
            x = pitch * (q + 0.5 * r)
            y = pitch * sqrt3_2 * r
            if x * x + y * y <= r_max * r_max + 1.0e-9:
                centers.append((x, y))
    if not centers:
        raise RuntimeError("speaker grille produced no hole centers")
    return centers


def _speaker_grille_cutters(params: Dict):
    speaker = params["speaker"]
    plane = speaker["plane"]
    wall = float(params["enclosure"]["wall"])
    hole_d = float(speaker["grille_hole_d"])
    centers = _hex_grille_centers(
        float(speaker["grille_d"]),
        hole_d,
        float(speaker["grille_pitch"]),
    )
    cutters = []
    height = wall + 2.0 * _CUT_OVERSHOOT
    radius = 0.5 * hole_d
    normal = _v(plane["normal"])
    origin = _v(plane["origin"])
    u_axis = _v(plane["u_axis"])
    v_axis = _v(plane["v_axis"])
    start_offset = -wall - _CUT_OVERSHOOT
    for cx, cy in centers:
        base = origin + u_axis * cx + v_axis * cy + normal * start_offset
        cyl = Part.makeCylinder(radius, height, base, normal)
        cutters.append(cyl)
    return cutters, centers


def _speaker_cradle(params: Dict):
    speaker = params["speaker"]
    plane = speaker["plane"]
    inner = _v(speaker["inner_center"])
    normal = _v(plane["normal"])
    inward = FreeCAD.Vector(-normal.x, -normal.y, -normal.z)
    cradle_id = float(speaker["cradle_id"])
    cradle_od = 45.40
    depth = 6.80
    overlap = _FUSE_OVERLAP

    outer_base = inner + normal * overlap
    inner_base = inner + normal * (overlap + 0.20)
    outer_cyl = Part.makeCylinder(
        0.5 * cradle_od,
        depth + overlap,
        outer_base,
        inward,
    )
    inner_cyl = Part.makeCylinder(
        0.5 * cradle_id,
        depth + overlap + 0.80,
        inner_base,
        inward,
    )
    ring = safe_cut(outer_cyl, inner_cyl)

    # Two retention ears on local +/-X, overlapping the speaker back rim.
    u_axis = _v(plane["u_axis"])
    v_axis = _v(plane["v_axis"])
    ear_depth = 0.30
    ear_thick = 1.60
    ear_reach = 1.10
    ears = []
    # Sit the ears at the back of the 6.80 mm cradle so a 6.50 mm speaker
    # can enter, then catch on the rear rim.
    ear_origin = inner + inward * (depth - 0.5 * ear_depth)
    for sign in (-1.0, 1.0):
        ear_center = (
            ear_origin
            + u_axis * (sign * (0.5 * cradle_id - 0.5 * ear_reach))
        )
        ear = make_box_centered(
            ear_reach + 1.20,
            ear_thick,
            ear_depth,
            center=(0.0, 0.0, 0.0),
        )
        ear = _place_on_frame(
            ear,
            (ear_center.x, ear_center.y, ear_center.z),
            (inward.x, inward.y, inward.z),
            (u_axis.x, u_axis.y, u_axis.z),
        )
        ears.append(ear)

    cradle = safe_fuse([ring] + ears)

    # Rear wire notch on +V (toward the plateau / rear of the deck).
    notch_center = inner + inward * (0.55 * depth) + v_axis * (0.5 * cradle_od)
    notch = make_box_centered(4.20, 3.40, depth + 1.60, center=(0.0, 0.0, 0.0))
    notch = _place_on_frame(
        notch,
        (notch_center.x, notch_center.y, notch_center.z),
        (inward.x, inward.y, inward.z),
        (u_axis.x, u_axis.y, u_axis.z),
    )
    cradle = safe_cut(cradle, notch)
    return _as_single_solid(cradle, "speaker_cradle"), len(ears)


def _button_housing(btn: Dict, wall: float, outer_h: float):
    x, y, _z = btn["center"]
    pocket = float(btn["pocket"])
    hole_d = float(btn["hole_d"])
    housing_h = 4.60
    z_top = float(outer_h) - float(wall) + _FUSE_OVERLAP
    z_bot = float(outer_h) - float(wall) - housing_h
    outer = pocket + 2.0 * _RAIL_T
    body = Part.makeBox(
        outer,
        outer,
        z_top - z_bot,
        FreeCAD.Vector(x - 0.5 * outer, y - 0.5 * outer, z_bot),
    )
    void = Part.makeBox(
        pocket,
        pocket,
        housing_h + 0.60,
        FreeCAD.Vector(x - 0.5 * pocket, y - 0.5 * pocket, z_bot - 0.40),
    )
    housing = safe_cut(body, void)
    # Wire slots on -Y / +Y.
    slot_w = 2.40
    slot_h = 2.20
    for sign in (-1.0, 1.0):
        slot = Part.makeBox(
            slot_w,
            _RAIL_T + 1.20,
            slot_h,
            FreeCAD.Vector(
                x - 0.5 * slot_w,
                y + sign * (0.5 * pocket) - (0.60 if sign > 0 else _RAIL_T + 0.60),
                z_bot - 0.10,
            ),
        )
        housing = safe_cut(housing, slot)
    hole = Part.makeCylinder(
        0.5 * max(hole_d, 4.10),
        float(wall) + housing_h + 2.0 * _CUT_OVERSHOOT,
        FreeCAD.Vector(x, y, float(outer_h) + _CUT_OVERSHOOT),
        FreeCAD.Vector(0.0, 0.0, -1.0),
    )
    return housing, hole


def _slider_housing(slider: Dict, wall: float, outer_h: float, print_tol: float):
    x, y, _z = slider["center"]
    slot_l = float(slider["slot_l"])
    slot_w = float(slider["slot_w"])
    pocket_l = float(slider["body_l"]) + 2.0 * float(print_tol)
    pocket_w = float(slider["body_w"]) + 2.0 * float(print_tol)
    # 4.50 mm pocket leaves room for a retention lip fully under the 3.80 mm
    # SS12D00G3 body, with a 0.25 mm gap below the switch bottom.
    housing_h = 4.50
    z_top = float(outer_h) - float(wall) + _FUSE_OVERLAP
    z_bot = float(outer_h) - float(wall) - housing_h
    outer_l = pocket_l + 2.0 * _RAIL_T
    outer_w = pocket_w + 2.0 * _RAIL_T
    body = Part.makeBox(
        outer_l,
        outer_w,
        z_top - z_bot,
        FreeCAD.Vector(x - 0.5 * outer_l, y - 0.5 * outer_w, z_bot),
    )
    void = Part.makeBox(
        pocket_l,
        pocket_w,
        housing_h + 0.60,
        FreeCAD.Vector(x - 0.5 * pocket_l, y - 0.5 * pocket_w, z_bot - 0.40),
    )
    housing = safe_cut(body, void)
    # Retention lip on the -Y inner wall, entirely below the switch body.
    lip_h = 0.45
    tab = Part.makeBox(
        3.20,
        0.90,
        lip_h,
        FreeCAD.Vector(x - 1.60, y - 0.5 * pocket_w - 0.05, z_bot),
    )
    housing = safe_fuse([housing, tab])

    slot_depth = float(wall) + housing_h + 2.0 * _CUT_OVERSHOOT
    slot = make_stadium_slot(slot_l, slot_w, slot_depth)
    # Stadium helper extrudes +Z from the XY plane; rotate so +Z maps to -Z world
    # and place the start above the plateau.
    slot.rotate(FreeCAD.Vector(0.0, 0.0, 0.0), FreeCAD.Vector(1.0, 0.0, 0.0), 180.0)
    slot.translate(FreeCAD.Vector(x, y, float(outer_h) + _CUT_OVERSHOOT))
    return housing, slot, pocket_l, pocket_w


def _usb_cutters(params: Dict):
    esp = params["esp32"]
    plane = esp["usb_plane"]
    wall = float(params["enclosure"]["wall"])
    origin = plane["origin"]
    normal = plane["normal"]
    u_axis = plane["u_axis"]
    window_w, window_h = esp["usb_window_size"]
    relief_w = float(esp["usb_relief_w"])
    relief_h = float(esp["usb_relief_h"])
    relief_d = float(esp["usb_relief_d"])

    through_depth = wall + 2.0 * _CUT_OVERSHOOT
    window = make_stadium_slot(float(window_w), float(window_h), through_depth)
    window_origin = (
        origin[0] - normal[0] * (wall + _CUT_OVERSHOOT),
        origin[1] - normal[1] * (wall + _CUT_OVERSHOOT),
        origin[2] - normal[2] * (wall + _CUT_OVERSHOOT),
    )
    window = _place_on_frame(window, window_origin, normal, u_axis)

    relief = make_rounded_rect_prism(
        relief_w,
        relief_h,
        relief_d + _CUT_OVERSHOOT,
        radius=1.60,
        center_xy=(0.0, 0.0),
        z0=0.0,
    )
    # Rounded-rect helper is axis-aligned in XY, extruded +Z. Map +Z to rear normal.
    relief_origin = (
        origin[0] - normal[0] * relief_d,
        origin[1] - normal[1] * relief_d,
        origin[2] - normal[2] * relief_d,
    )
    relief = _place_on_frame(relief, relief_origin, normal, u_axis)
    return window, relief


def _inner_front_y_at_z(z: float) -> float:
    y0, z0 = PROFILE_INNER_YZ[0]
    y1, z1 = PROFILE_INNER_YZ[-1]
    t = (float(z) - z0) / (z1 - z0)
    return y0 + t * (y1 - y0)


def _boss_and_gussets(params: Dict):
    screws = params["screws"]
    enclosure = params["enclosure"]
    base_t = float(enclosure["base_t"])
    boss_h = float(screws["boss_h"])
    boss_od = float(screws["boss_od"])
    inner_w = float(enclosure["inner_w"])
    outer_d = float(enclosure["outer_d"])
    wall = float(enclosure["wall"])
    z0 = base_t
    z1 = base_t + boss_h
    height = z1 - z0
    inner_half = 0.5 * inner_w
    rear_inner_y = outer_d - wall
    shapes = []

    for x, y in screws["boss_xy"]:
        boss = Part.makeCylinder(
            0.5 * boss_od,
            height + _FUSE_OVERLAP,
            FreeCAD.Vector(float(x), float(y), z0),
            FreeCAD.Vector(0.0, 0.0, 1.0),
        )
        shapes.append(boss)

        # Side-wall gusset: fill the 0.60 mm gap and overlap both solids.
        side_sign = 1.0 if x >= 0.0 else -1.0
        wall_x = side_sign * inner_half
        boss_outer_x = float(x) + side_sign * 0.5 * boss_od
        rib_x0 = min(boss_outer_x - side_sign * 0.80, wall_x)
        rib_x1 = max(boss_outer_x - side_sign * 0.80, wall_x + side_sign * _FUSE_OVERLAP)
        rib_w = abs(rib_x1 - rib_x0)
        side_rib = Part.makeBox(
            max(rib_w, 0.80),
            4.20,
            height,
            FreeCAD.Vector(min(rib_x0, rib_x1), float(y) - 2.10, z0),
        )
        shapes.append(side_rib)

        if y < 0.5 * outer_d:
            # Front gusset toward the reclined inner face.
            front_y = _inner_front_y_at_z(z0 + 0.5 * height)
            y_boss_front = float(y) - 0.5 * boss_od
            y_min = min(front_y - _FUSE_OVERLAP, y_boss_front)
            y_max = max(front_y - _FUSE_OVERLAP, y_boss_front + 0.80)
            front_rib = Part.makeBox(
                3.60,
                max(0.80, y_max - y_min),
                height,
                FreeCAD.Vector(float(x) - 1.80, y_min, z0),
            )
            shapes.append(front_rib)
        else:
            y_boss_rear = float(y) + 0.5 * boss_od
            y_min = y_boss_rear - 0.80
            y_max = rear_inner_y + _FUSE_OVERLAP
            rear_rib = Part.makeBox(
                3.60,
                max(0.80, y_max - y_min),
                height,
                FreeCAD.Vector(float(x) - 1.80, y_min, z0),
            )
            shapes.append(rear_rib)

    fused = safe_fuse(shapes)
    return fused


def _boss_insert_cutters(params: Dict):
    screws = params["screws"]
    enclosure = params["enclosure"]
    base_t = float(enclosure["base_t"])
    hole_d = float(screws["insert_hole_d"])
    hole_top = base_t + float(screws["insert_len"]) + 0.80
    depth = hole_top - (base_t - _CUT_OVERSHOOT)
    cutters = []
    for x, y in screws["boss_xy"]:
        cutters.append(
            Part.makeCylinder(
                0.5 * hole_d,
                depth,
                FreeCAD.Vector(float(x), float(y), base_t - _CUT_OVERSHOOT),
                FreeCAD.Vector(0.0, 0.0, 1.0),
            )
        )
    return cutters


def build_main_shell(params=PARAMS) -> Part.Shape:
    """Return the upper enclosure shell as one valid watertight solid."""
    enclosure = params["enclosure"]
    outer_w = float(enclosure["outer_w"])
    outer_d = float(enclosure["outer_d"])
    outer_h = float(enclosure["outer_h"])
    inner_w = float(enclosure["inner_w"])
    wall = float(enclosure["wall"])
    base_t = float(enclosure["base_t"])
    fillet_r = float(enclosure["corner_fillet"])
    print_tol = float(params["print"]["tolerance_mm"])
    half_w = 0.5 * outer_w

    outer_profile = params["enclosure"].get("profile_outer_yz", PROFILE_OUTER_YZ)
    inner_profile = params["enclosure"].get("profile_inner_yz", PROFILE_INNER_YZ)

    shell = _extrude_yz_profile(outer_profile, -half_w, outer_w)
    shell, used_fillet, n_fillet_edges = _fillet_outer_corners(shell, fillet_r, half_w)
    shell = _as_single_solid(shell, "outer_fillet")
    shell = _cut_below_z(shell, base_t, outer_w, outer_d)

    inner_cut_profile = _extend_inner_profile_down(inner_profile, z_floor=-8.0)
    cavity = _extrude_yz_profile(inner_cut_profile, -0.5 * inner_w, inner_w)
    shell = _refine_solid(safe_cut(shell, cavity), "hollow_cavity")

    bosses = _boss_and_gussets(params)
    display_cradle = _display_cradle(params)
    speaker_cradle, _n_ears = _speaker_cradle(params)

    housings = []
    hole_cutters = []
    for btn in params["buttons"]:
        housing, hole = _button_housing(btn, wall, outer_h)
        housings.append(housing)
        hole_cutters.append(hole)

    slider_housing, slider_slot, _pl, _pw = _slider_housing(
        params["slider"], wall, outer_h, print_tol
    )
    housings.append(slider_housing)

    shell = _refine_solid(
        safe_fuse([shell, bosses, display_cradle, speaker_cradle] + housings),
        "fuse_features",
    )

    cutters = []
    cutters.append(_display_window_cutter(params))
    cutters.append(_display_chamfer_cutter(params))
    grille_cutters, _centers = _speaker_grille_cutters(params)
    cutters.extend(grille_cutters)
    cutters.extend(hole_cutters)
    cutters.append(slider_slot)
    usb_window, usb_relief = _usb_cutters(params)
    cutters.extend([usb_window, usb_relief])
    cutters.extend(_boss_insert_cutters(params))

    shell = _refine_solid(safe_cut(shell, cutters), "cut_openings")
    shell = _as_single_solid(shell, "final_shell")
    # Final planar trim after fuses/fillets so the print face sits on Z = BASE_T.
    shell = _cut_below_z(shell, base_t, outer_w, outer_d)

    # Keep diagnostics available to the self-test without changing the return type.
    shell = shell.copy()
    build_main_shell.last_report = {
        "fillet_radius_mm": used_fillet,
        "fillet_edge_count": n_fillet_edges,
        "grille_hole_count": len(_centers),
        "volume_mm3": float(shell.Volume),
    }
    return shell


def _fmt_bbox_from(bb) -> str:
    return (
        f"X[{bb.XMin:.3f}, {bb.XMax:.3f}] "
        f"Y[{bb.YMin:.3f}, {bb.YMax:.3f}] "
        f"Z[{bb.ZMin:.3f}, {bb.ZMax:.3f}] "
        f"size {bb.XLength:.3f} x {bb.YLength:.3f} x {bb.ZLength:.3f}"
    )


def _self_test() -> int:
    print("EvaPulse main shell self-test")
    print("FreeCAD", ".".join(FreeCAD.Version()[:3]))
    enclosure = PARAMS["enclosure"]
    outer_w = float(enclosure["outer_w"])
    outer_d = float(enclosure["outer_d"])
    outer_h = float(enclosure["outer_h"])
    base_t = float(enclosure["base_t"])

    shape = build_main_shell(PARAMS)
    report = getattr(build_main_shell, "last_report", {})
    # OCC's default BoundBox inflates cylindrical fillet faces; the optimal box
    # is the true solid extent after the Z = BASE_T split.
    bb = shape.optimalBoundingBox()
    solids = list(shape.Solids)
    valid = bool(shape.isValid())
    volume = float(shape.Volume)
    front_y_at_base = base_t * math.tan(math.radians(float(enclosure["front_tilt_deg"])))

    print(f"  isValid          : {valid}")
    print(f"  solid_count      : {len(solids)}")
    print(f"  volume_mm3       : {volume:.3f}")
    print(f"  bbox             : {_fmt_bbox_from(bb)}")
    print(f"  fillet_radius_mm : {report.get('fillet_radius_mm')}")
    print(f"  fillet_edges     : {report.get('fillet_edge_count')}")
    print(f"  grille_holes     : {report.get('grille_hole_count')}")
    print(
        f"  expected_bbox    : {outer_w:.2f} x {outer_d:.2f} envelope, "
        f"shell Y[{front_y_at_base:.3f}, {outer_d:.3f}] Z[{base_t:.2f}, {outer_h:.2f}]"
    )

    failures = []
    if not valid:
        failures.append("shape.isValid() is False")
    if len(solids) != 1:
        failures.append(f"expected 1 solid, got {len(solids)}")
    if volume <= 0.0:
        failures.append(f"non-positive volume {volume}")
    if abs(bb.XLength - 90.00) > 0.08:
        failures.append(f"bbox X length {bb.XLength:.3f} != 90.00")
    if abs(bb.YMax - outer_d) > 0.08:
        failures.append(f"bbox YMax {bb.YMax:.3f} != {outer_d:.2f}")
    if abs((bb.YMax - 0.0) - 95.77) > 0.08:
        failures.append(f"outer depth {bb.YMax:.3f} != 95.77")
    if abs(bb.YMin - front_y_at_base) > 0.08:
        failures.append(
            f"bbox YMin {bb.YMin:.3f} != reclined front rim {front_y_at_base:.3f}"
        )
    if abs(bb.ZMin - 2.80) > 0.05:
        failures.append(f"bbox ZMin {bb.ZMin:.3f} != 2.80")
    if abs(bb.ZMax - 80.78) > 0.05:
        failures.append(f"bbox ZMax {bb.ZMax:.3f} != 80.78")
    if bb.ZMin < 2.80 - 0.05 or bb.ZMax > 80.78 + 0.05:
        failures.append("bbox Z is outside [2.80, 80.78]")

    if failures:
        print("FAIL")
        for item in failures:
            print(f"  - {item}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(_self_test())
