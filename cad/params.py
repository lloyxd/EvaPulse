"""EvaPulse desk-buddy enclosure — parametric mechanical and acoustic contract.

Pure Python (stdlib only). Importable from FreeCAD Python and from CPython.
All lengths are millimetres. All angles are degrees.

Coordinate system (strict; all FreeCAD agents must use this frame):
    X : width,  left (-)  -> right (+), origin X = 0 on the mid-plane
    Y : depth,  front bottom edge Y = 0, increasing toward the rear (+)
    Z : height, desk surface Z = 0, increasing upward (+)

Placement convention:
    pos      = (x, y, z) world origin of the component local frame
    rot_deg  = (rx, ry, rz) intrinsic Tait-Bryan XYZ, degrees
               R = Rz(rz) * Ry(ry) * Rx(rx)
    plane    = origin + outward normal + u_axis + v_axis
               u cross v = outward normal (right-handed)

Unrotated local frames:
    display / speaker baffles : local XY on the baffle, local +Z outward
    ESP32 / amp / base parts  : local XY on the PCB/base, local +Z up
    buttons / slider          : local +Z along the actuation / slot normal
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Dict, List, Sequence, Tuple

Vec3 = Tuple[float, float, float]
Vec2 = Tuple[float, float]


# ---------------------------------------------------------------------------
# Vector helpers
# ---------------------------------------------------------------------------

def _add(a: Sequence[float], b: Sequence[float]) -> Vec3:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _mul(a: Sequence[float], s: float) -> Vec3:
    return (a[0] * s, a[1] * s, a[2] * s)


def _dot(a: Sequence[float], b: Sequence[float]) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a: Sequence[float], b: Sequence[float]) -> Vec3:
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _length(a: Sequence[float]) -> float:
    return math.sqrt(_dot(a, a))


def _norm(a: Sequence[float]) -> Vec3:
    length = _length(a)
    if length <= 1e-12:
        raise ValueError("zero-length vector")
    return (a[0] / length, a[1] / length, a[2] / length)


def _rad(deg: float) -> float:
    return deg * math.pi / 180.0


def _almost(a: float, b: float, tol: float = 1e-6) -> bool:
    return abs(a - b) <= tol


# ---------------------------------------------------------------------------
# Print / material constants
# ---------------------------------------------------------------------------

WALL = 2.40
BASE_T = 2.80
PRINT_TOL = 0.28
NOZZLE = 0.40
LAYER_H = 0.20
CORNER_FILLET = 2.50
INNER_FILLET = 1.00
CLEARANCE_NEIGHBOR = 1.50
CLEARANCE_WALL = 1.00
MIN_WALL = 2.00

M3_INSERT_HOLE = 4.00
M3_INSERT_LEN = 5.70
M3_BOSS_OD = 7.00
M3_BOSS_H = 8.00
M3_CLEARANCE_HOLE = 3.20
M3_HEAD_CB_D = 6.20
M3_HEAD_CB_H = 1.60

# ---------------------------------------------------------------------------
# Hardware targets
# ---------------------------------------------------------------------------

# 2.0" ST7789V landscape (320 wide x 240 tall)
DISP_ACTIVE_W = 40.80
DISP_ACTIVE_H = 30.60
DISP_GLASS_W = 47.80
DISP_GLASS_H = 34.60
DISP_GLASS_T = 2.10
DISP_PCB_W = 61.50
DISP_PCB_H = 37.20
DISP_PCB_T = 1.60
DISP_HEADER_PINS = 8
DISP_HEADER_PITCH = 2.54
DISP_HEADER_PIN_LEN = 8.50
DISP_HEADER_SIDE_OVERHANG = 8.50
DISP_OPP_SIDE_OVERHANG = DISP_PCB_W - DISP_GLASS_W - DISP_HEADER_SIDE_OVERHANG
DISP_HEADER_WIRE_KEEP = 8.00
DISP_PCB_X_MIN = -(DISP_GLASS_W / 2.0 + DISP_OPP_SIDE_OVERHANG)
DISP_PCB_X_MAX = DISP_GLASS_W / 2.0 + DISP_HEADER_SIDE_OVERHANG
DISP_PCB_X_CENTER = 0.5 * (DISP_PCB_X_MIN + DISP_PCB_X_MAX)
DISP_WINDOW_W = 41.40
DISP_WINDOW_H = 31.20
DISP_GLASS_POCKET_W = DISP_GLASS_W + 2.0 * PRINT_TOL
DISP_GLASS_POCKET_H = DISP_GLASS_H + 2.0 * PRINT_TOL
DISP_GLASS_POCKET_D = DISP_GLASS_T + 0.15
DISP_PCB_POCKET_W = DISP_PCB_W + 2.0 * PRINT_TOL
DISP_PCB_POCKET_H = DISP_PCB_H + 2.0 * PRINT_TOL
DISP_PCB_POCKET_D = DISP_PCB_T + 0.30

# ESP32-S3-DevKitC-1 N16R8, long axis along Y, USB-C at rear
ESP_PCB_L = 62.74
ESP_PCB_W = 25.40
ESP_PCB_T = 1.60
ESP_USB_OVERHANG = 2.26
ESP_OVERALL_L = ESP_PCB_L + ESP_USB_OVERHANG
ESP_BAY_L = 69.60
ESP_HEADER_H = 11.00
ESP_STANDOFF_H = 4.00
ESP_USB_SPACING = 11.00
ESP_USB_PORT_W = 9.00
ESP_USB_PORT_H = 3.30
ESP_USB_WINDOW_W = 22.00
ESP_USB_WINDOW_H = 9.00
ESP_USB_RELIEF_W = 26.00
ESP_USB_RELIEF_H = 12.00
ESP_USB_RELIEF_D = 1.20
ESP_USB_CENTER_ABOVE_PCB_TOP = 1.65

# 8 ohm 0.5 W round speaker, 1.55 inch
SPK_OD = 40.00
SPK_CRADLE_ID = 40.60
SPK_DEPTH = 6.50
SPK_MAGNET_D = 18.00
SPK_REAR_CLEAR = 8.50
SPK_GRILLE_D = 36.00
SPK_GRILLE_HOLE_D = 2.20
SPK_GRILLE_PITCH = 3.60
SPK_GRILLE_RINGS = 3

# 6x6 mm tactile switches
BTN_BODY = 6.00
BTN_BODY_H = 4.30
BTN_STEM_D = 3.50
BTN_TOTAL_H = 6.00
BTN_PITCH = 12.00
BTN_HOLE_D = BTN_STEM_D + 2.0 * PRINT_TOL
BTN_POCKET = BTN_BODY + 2.0 * PRINT_TOL
BTN_CAP_SHAFT_D = 3.40
BTN_CAP_SHAFT_H = 4.20
BTN_CAP_HEAD_D = 9.00
BTN_CAP_HEAD_H = 2.20
BTN_CAP_PROTRUDE = 1.80

# SS12D00G3 / MSK-12D19 2-position slider
SLD_BODY_L = 8.60
SLD_BODY_W = 4.30
SLD_BODY_H = 3.80
SLD_HANDLE = 2.00
SLD_TRAVEL = 2.00
SLD_SLOT_L = 5.50
SLD_SLOT_W = 2.60
SLD_KNOB_L = 8.00
SLD_KNOB_W = 4.40
SLD_KNOB_H = 2.40

# MAX98357A reserved bay (typical breakout)
AMP_L = 19.50
AMP_W = 17.80
AMP_H = 4.00

# ---------------------------------------------------------------------------
# Enclosure architecture
# ---------------------------------------------------------------------------

FRONT_TILT_DEG = 15.00
SPEAKER_TILT_DEG = 32.00
OUTER_W = 90.00
FRONT_FACE_LEN = 54.00
SPEAKER_DECK_LEN = 54.00
REAR_PLATEAU_LEN = 36.00

_S15 = math.sin(_rad(FRONT_TILT_DEG))
_C15 = math.cos(_rad(FRONT_TILT_DEG))
_S32 = math.sin(_rad(SPEAKER_TILT_DEG))
_C32 = math.cos(_rad(SPEAKER_TILT_DEG))

Y_FRONT_TOP = FRONT_FACE_LEN * _S15
Z_FRONT_TOP = FRONT_FACE_LEN * _C15
Y_PLATEAU_FRONT = Y_FRONT_TOP + SPEAKER_DECK_LEN * _C32
OUTER_H = Z_FRONT_TOP + SPEAKER_DECK_LEN * _S32
OUTER_D = Y_PLATEAU_FRONT + REAR_PLATEAU_LEN
INNER_W = OUTER_W - 2.0 * WALL
HALF_W = OUTER_W / 2.0

# Outer YZ profile, CCW when viewed from +X (Y right, Z up)
PROFILE_OUTER_YZ: List[Vec2] = [
    (0.0, 0.0),
    (OUTER_D, 0.0),
    (OUTER_D, OUTER_H),
    (Y_PLATEAU_FRONT, OUTER_H),
    (Y_FRONT_TOP, Z_FRONT_TOP),
]


def _offset_convex_ccw(poly: Sequence[Vec2], dist: float) -> List[Vec2]:
    """Inward offset of a CCW convex polygon by a positive distance."""
    n = len(poly)
    edges = []
    for i in range(n):
        x0, y0 = poly[i]
        x1, y1 = poly[(i + 1) % n]
        dx, dy = x1 - x0, y1 - y0
        length = math.hypot(dx, dy)
        # inward normal for CCW is left: (-dy, dx)
        nx, ny = -dy / length, dx / length
        edges.append((x0 + nx * dist, y0 + ny * dist, dx, dy))
    out: List[Vec2] = []
    for i in range(n):
        x1, y1, dx1, dy1 = edges[i]
        x0, y0, dx0, dy0 = edges[i - 1]
        # intersect infinite lines p0 + t d0 and p1 + s d1
        det = dx0 * dy1 - dy0 * dx1
        if abs(det) < 1e-12:
            out.append((x1, y1))
            continue
        t = ((x1 - x0) * dy1 - (y1 - y0) * dx1) / det
        out.append((x0 + t * dx0, y0 + t * dy0))
    return out


PROFILE_INNER_YZ: List[Vec2] = _offset_convex_ccw(PROFILE_OUTER_YZ, WALL)

# Plane frames
DISPLAY_NORMAL: Vec3 = (0.0, -_C15, _S15)
DISPLAY_U: Vec3 = (1.0, 0.0, 0.0)
DISPLAY_V: Vec3 = (0.0, _S15, _C15)

SPEAKER_NORMAL: Vec3 = (0.0, -_S32, _C32)
SPEAKER_U: Vec3 = (1.0, 0.0, 0.0)
SPEAKER_V: Vec3 = (0.0, _C32, _S32)

REAR_NORMAL: Vec3 = (0.0, 1.0, 0.0)
TOP_NORMAL: Vec3 = (0.0, 0.0, 1.0)

# Display centered on the 15 deg front face, active area on the outer plane
_DISP_S = FRONT_FACE_LEN / 2.0
DISPLAY_OUTER_CENTER: Vec3 = (0.0, _DISP_S * _S15, _DISP_S * _C15)
DISPLAY_INNER_CENTER: Vec3 = _add(DISPLAY_OUTER_CENTER, _mul(DISPLAY_NORMAL, -WALL))
# PCB sits behind the glass; local +Z of the display frame points outward, so
# the PCB origin is inward from the inner bezel by glass thickness.
DISPLAY_PCB_CENTER: Vec3 = _add(
    _add(DISPLAY_INNER_CENTER, _mul(DISPLAY_U, DISP_PCB_X_CENTER)),
    _mul(DISPLAY_NORMAL, -(DISP_GLASS_T + DISP_PCB_T / 2.0)),
)

# Speaker centered on the acoustic deck
_SPK_S = SPEAKER_DECK_LEN / 2.0
SPEAKER_OUTER_CENTER: Vec3 = (
    0.0,
    Y_FRONT_TOP + _SPK_S * _C32,
    Z_FRONT_TOP + _SPK_S * _S32,
)
SPEAKER_INNER_CENTER: Vec3 = _add(SPEAKER_OUTER_CENTER, _mul(SPEAKER_NORMAL, -WALL))
SPEAKER_CRADLE_CENTER: Vec3 = _add(
    SPEAKER_INNER_CENTER, _mul(SPEAKER_NORMAL, -(SPK_REAR_CLEAR / 2.0))
)

# ESP32 on the lower tray. USB-C shells enter the rear-wall window; the PCB
# itself stays 0.40 mm inside the inner rear face.
ESP_REAR_CLEAR = 0.40
ESP_PCB_Y_MAX = OUTER_D - WALL - ESP_REAR_CLEAR
ESP_USB_FACE_Y = ESP_PCB_Y_MAX + ESP_USB_OVERHANG
ESP_PCB_Y_MIN = ESP_PCB_Y_MAX - ESP_PCB_L
ESP_PCB_Y_CENTER = 0.5 * (ESP_PCB_Y_MIN + ESP_PCB_Y_MAX)
ESP_PCB_Z_BOTTOM = BASE_T + ESP_STANDOFF_H
ESP_PCB_Z_CENTER = ESP_PCB_Z_BOTTOM + ESP_PCB_T / 2.0
ESP_USB_Z = ESP_PCB_Z_BOTTOM + ESP_PCB_T + ESP_USB_CENTER_ABOVE_PCB_TOP
ESP_POS: Vec3 = (0.0, ESP_PCB_Y_CENTER, ESP_PCB_Z_CENTER)

# Amp bay to the left of the ESP32, on the same tray plane
AMP_X = -(ESP_PCB_W / 2.0 + CLEARANCE_NEIGHBOR + 0.40 + AMP_W / 2.0)
AMP_Y = ESP_PCB_Y_CENTER
AMP_Z = BASE_T + AMP_H / 2.0
AMP_POS: Vec3 = (AMP_X, AMP_Y, AMP_Z)

# Controls on the rear plateau
PLATEAU_Y_CENTER = 0.5 * (Y_PLATEAU_FRONT + OUTER_D)
BTN_Y = PLATEAU_Y_CENTER
BTN_Z = OUTER_H
BTN_XS = (-22.0, -10.0, 2.0)
SLD_X = 20.0
SLD_Y = PLATEAU_Y_CENTER
SLD_Z = OUTER_H

# M3 bosses: inset from outer walls, sitting on the inner floor of the shell
_BOSS_INSET_X = WALL + M3_BOSS_OD / 2.0 + 0.60
_BOSS_INSET_Y_REAR = WALL + M3_BOSS_OD / 2.0 + 0.60
# Front bosses sit behind the reclined inner face at boss mid-height
_BOSS_Z_MID = BASE_T + M3_BOSS_H / 2.0
_FRONT_INNER_Y_AT_BOSS = _BOSS_Z_MID * math.tan(_rad(FRONT_TILT_DEG)) + WALL / _C15
_BOSS_Y_FRONT = _FRONT_INNER_Y_AT_BOSS + M3_BOSS_OD / 2.0 + 1.20
_BOSS_Y_REAR = OUTER_D - _BOSS_INSET_Y_REAR
_BOSS_X = HALF_W - _BOSS_INSET_X
BOSS_XY: List[Vec2] = [
    (-_BOSS_X, _BOSS_Y_FRONT),
    (_BOSS_X, _BOSS_Y_FRONT),
    (-_BOSS_X, _BOSS_Y_REAR),
    (_BOSS_X, _BOSS_Y_REAR),
]

# Feet on the underside of the base plate
FOOT_D = 8.00
FOOT_H = 1.20
FOOT_XY: List[Vec2] = [
    (-HALF_W + 8.0, 8.0),
    (HALF_W - 8.0, 8.0),
    (-HALF_W + 8.0, OUTER_D - 8.0),
    (HALF_W - 8.0, OUTER_D - 8.0),
]


def _rot_xyz(rx: float, ry: float, rz: float) -> Tuple[Vec3, Vec3, Vec3]:
    """Return local axes expressed in world after intrinsic XYZ rotation."""
    cx, sx = math.cos(_rad(rx)), math.sin(_rad(rx))
    cy, sy = math.cos(_rad(ry)), math.sin(_rad(ry))
    cz, sz = math.cos(_rad(rz)), math.sin(_rad(rz))
    # R = Rz * Ry * Rx
    r00 = cz * cy
    r01 = cz * sy * sx - sz * cx
    r02 = cz * sy * cx + sz * sx
    r10 = sz * cy
    r11 = sz * sy * sx + cz * cx
    r12 = sz * sy * cx - cz * sx
    r20 = -sy
    r21 = cy * sx
    r22 = cy * cx
    axis_x = (r00, r10, r20)
    axis_y = (r01, r11, r21)
    axis_z = (r02, r12, r22)
    return axis_x, axis_y, axis_z


# Display / speaker rotations: unrotated baffle normal is +Z.
# Rx(90 - FRONT_TILT) maps +Z to DISPLAY_NORMAL.
# Rx(SPEAKER_TILT) maps +Z to SPEAKER_NORMAL.
DISPLAY_ROT: Vec3 = (90.0 - FRONT_TILT_DEG, 0.0, 0.0)
SPEAKER_ROT: Vec3 = (SPEAKER_TILT_DEG, 0.0, 0.0)
ESP_ROT: Vec3 = (0.0, 0.0, 0.0)
BTN_ROT: Vec3 = (0.0, 0.0, 0.0)
SLD_ROT: Vec3 = (0.0, 0.0, 0.0)
USB_ROT: Vec3 = (-90.0, 0.0, 0.0)  # local +Z -> +Y (rear outward)


def _plane(origin: Vec3, normal: Vec3, u_axis: Vec3, v_axis: Vec3) -> Dict[str, Vec3]:
    n = _norm(normal)
    u = _norm(u_axis)
    v = _norm(v_axis)
    handed = _cross(u, v)
    if _dot(handed, n) < 0.999:
        raise ValueError("plane axes are not right-handed with the given normal")
    return {"origin": origin, "normal": n, "u_axis": u, "v_axis": v}


# ---------------------------------------------------------------------------
# Public PARAMS dictionary
# ---------------------------------------------------------------------------

PARAMS: Dict = {
    "units": {"length": "mm", "angle": "deg"},
    "coord": {
        "x": "width, left negative to right positive, centered at X=0",
        "y": "depth, front bottom edge Y=0, rear positive",
        "z": "height, desk Z=0, upward positive",
        "rot_deg": "intrinsic Tait-Bryan XYZ; R = Rz * Ry * Rx",
        "plane": "origin + outward normal + u_axis + v_axis; u cross v = normal",
    },
    "print": {
        "nozzle_mm": NOZZLE,
        "layer_h_mm": LAYER_H,
        "material": "PLA or PETG",
        "wall_mm": WALL,
        "base_t_mm": BASE_T,
        "tolerance_mm": PRINT_TOL,
        "corner_fillet_mm": CORNER_FILLET,
        "inner_fillet_mm": INNER_FILLET,
        "min_wall_mm": MIN_WALL,
        "neighbor_clearance_mm": CLEARANCE_NEIGHBOR,
        "shell_print_orientation": "base opening on the bed, +Z up",
        "base_print_orientation": "outer face on the bed",
        "support_note": "tree supports under the 32 deg acoustic-deck ceiling only",
    },
    "screws": {
        "size": "M3",
        "style": "heat-set insert in shell bosses, screw from base plate",
        "insert_hole_d": M3_INSERT_HOLE,
        "insert_len": M3_INSERT_LEN,
        "boss_od": M3_BOSS_OD,
        "boss_h": M3_BOSS_H,
        "clearance_hole_d": M3_CLEARANCE_HOLE,
        "head_cbore_d": M3_HEAD_CB_D,
        "head_cbore_h": M3_HEAD_CB_H,
        "boss_xy": BOSS_XY,
        "boss_z_bottom": BASE_T,
    },
    "enclosure": {
        "outer_w": OUTER_W,
        "outer_d": OUTER_D,
        "outer_h": OUTER_H,
        "inner_w": INNER_W,
        "front_tilt_deg": FRONT_TILT_DEG,
        "speaker_tilt_deg": SPEAKER_TILT_DEG,
        "front_face_len": FRONT_FACE_LEN,
        "speaker_deck_len": SPEAKER_DECK_LEN,
        "rear_plateau_len": REAR_PLATEAU_LEN,
        "wall": WALL,
        "base_t": BASE_T,
        "corner_fillet": CORNER_FILLET,
        "inner_fillet": INNER_FILLET,
        "y_front_top": Y_FRONT_TOP,
        "z_front_top": Z_FRONT_TOP,
        "y_plateau_front": Y_PLATEAU_FRONT,
        "profile_outer_yz": PROFILE_OUTER_YZ,
        "profile_inner_yz": PROFILE_INNER_YZ,
        "boss_xy": BOSS_XY,
        "foot_d": FOOT_D,
        "foot_h": FOOT_H,
        "foot_xy": FOOT_XY,
        "split": "upper shell + screw-on base plate",
        "display_plane": _plane(DISPLAY_OUTER_CENTER, DISPLAY_NORMAL, DISPLAY_U, DISPLAY_V),
        "speaker_plane": _plane(SPEAKER_OUTER_CENTER, SPEAKER_NORMAL, SPEAKER_U, SPEAKER_V),
        "rear_plane": _plane((0.0, OUTER_D, OUTER_H / 2.0), REAR_NORMAL, (1.0, 0.0, 0.0), (0.0, 0.0, -1.0)),
        "plateau_plane": _plane((0.0, PLATEAU_Y_CENTER, OUTER_H), TOP_NORMAL, (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)),
    },
    "display": {
        "driver": "ST7789V",
        "resolution": (320, 240),
        "orientation": "landscape",
        "active_w": DISP_ACTIVE_W,
        "active_h": DISP_ACTIVE_H,
        "glass_w": DISP_GLASS_W,
        "glass_h": DISP_GLASS_H,
        "glass_t": DISP_GLASS_T,
        "pcb_w": DISP_PCB_W,
        "pcb_h": DISP_PCB_H,
        "pcb_t": DISP_PCB_T,
        "header_pins": DISP_HEADER_PINS,
        "header_pitch": DISP_HEADER_PITCH,
        "header_side": "+X",
        "header_side_overhang": DISP_HEADER_SIDE_OVERHANG,
        "opp_side_overhang": DISP_OPP_SIDE_OVERHANG,
        "pcb_x_min": DISP_PCB_X_MIN,
        "pcb_x_max": DISP_PCB_X_MAX,
        "pcb_x_center": DISP_PCB_X_CENTER,
        "header_wire_keep": DISP_HEADER_WIRE_KEEP,
        "window_w": DISP_WINDOW_W,
        "window_h": DISP_WINDOW_H,
        "glass_pocket_w": DISP_GLASS_POCKET_W,
        "glass_pocket_h": DISP_GLASS_POCKET_H,
        "glass_pocket_d": DISP_GLASS_POCKET_D,
        "pcb_pocket_w": DISP_PCB_POCKET_W,
        "pcb_pocket_h": DISP_PCB_POCKET_H,
        "pcb_pocket_d": DISP_PCB_POCKET_D,
        "pos": DISPLAY_PCB_CENTER,
        "rot_deg": DISPLAY_ROT,
        "outer_center": DISPLAY_OUTER_CENTER,
        "inner_center": DISPLAY_INNER_CENTER,
        "plane": _plane(DISPLAY_OUTER_CENTER, DISPLAY_NORMAL, DISPLAY_U, DISPLAY_V),
        "cutout_window": {"w": DISP_WINDOW_W, "h": DISP_WINDOW_H, "center": DISPLAY_OUTER_CENTER},
    },
    "esp32": {
        "board": "ESP32-S3-DevKitC-1 N16R8",
        "pcb_l": ESP_PCB_L,
        "pcb_w": ESP_PCB_W,
        "pcb_t": ESP_PCB_T,
        "overall_l": ESP_OVERALL_L,
        "bay_l": ESP_BAY_L,
        "usb_overhang": ESP_USB_OVERHANG,
        "header_h": ESP_HEADER_H,
        "standoff_h": ESP_STANDOFF_H,
        "long_axis": "+Y",
        "usb_end": "+Y rear",
        "rear_clear": ESP_REAR_CLEAR,
        "usb_face_y": ESP_USB_FACE_Y,
        "usb_spacing": ESP_USB_SPACING,
        "usb_port_w": ESP_USB_PORT_W,
        "usb_port_h": ESP_USB_PORT_H,
        "usb_window_w": ESP_USB_WINDOW_W,
        "usb_window_h": ESP_USB_WINDOW_H,
        "usb_relief_w": ESP_USB_RELIEF_W,
        "usb_relief_h": ESP_USB_RELIEF_H,
        "usb_relief_d": ESP_USB_RELIEF_D,
        "usb_center": (0.0, OUTER_D, ESP_USB_Z),
        "usb_window_size": (ESP_USB_WINDOW_W, ESP_USB_WINDOW_H),
        "pos": ESP_POS,
        "rot_deg": ESP_ROT,
        "pcb_y_min": ESP_PCB_Y_MIN,
        "pcb_y_max": ESP_PCB_Y_MAX,
        "pcb_z_bottom": ESP_PCB_Z_BOTTOM,
        "header_z_top": ESP_PCB_Z_BOTTOM + ESP_PCB_T + ESP_HEADER_H,
        "plane": _plane(ESP_POS, (0.0, 0.0, 1.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)),
        "usb_plane": _plane((0.0, OUTER_D, ESP_USB_Z), REAR_NORMAL, (1.0, 0.0, 0.0), (0.0, 0.0, -1.0)),
    },
    "speaker": {
        "impedance_ohm": 8.0,
        "power_w": 0.5,
        "od": SPK_OD,
        "cradle_id": SPK_CRADLE_ID,
        "depth": SPK_DEPTH,
        "magnet_d": SPK_MAGNET_D,
        "rear_clear": SPK_REAR_CLEAR,
        "grille_d": SPK_GRILLE_D,
        "grille_hole_d": SPK_GRILLE_HOLE_D,
        "grille_pitch": SPK_GRILLE_PITCH,
        "grille_rings": SPK_GRILLE_RINGS,
        "pos": SPEAKER_CRADLE_CENTER,
        "rot_deg": SPEAKER_ROT,
        "outer_center": SPEAKER_OUTER_CENTER,
        "inner_center": SPEAKER_INNER_CENTER,
        "acoustic_axis": SPEAKER_NORMAL,
        "plane": _plane(SPEAKER_OUTER_CENTER, SPEAKER_NORMAL, SPEAKER_U, SPEAKER_V),
    },
    "buttons": [
        {
            "id": i + 1,
            "name": name,
            "body": BTN_BODY,
            "body_h": BTN_BODY_H,
            "stem_d": BTN_STEM_D,
            "total_h": BTN_TOTAL_H,
            "pitch": BTN_PITCH,
            "hole_d": BTN_HOLE_D,
            "pocket": BTN_POCKET,
            "cap_shaft_d": BTN_CAP_SHAFT_D,
            "cap_shaft_h": BTN_CAP_SHAFT_H,
            "cap_head_d": BTN_CAP_HEAD_D,
            "cap_head_h": BTN_CAP_HEAD_H,
            "cap_protrude": BTN_CAP_PROTRUDE,
            "center": (x, BTN_Y, BTN_Z),
            "pos": (x, BTN_Y, BTN_Z),
            "rot_deg": BTN_ROT,
            "normal": TOP_NORMAL,
            "plane": _plane((x, BTN_Y, BTN_Z), TOP_NORMAL, (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)),
        }
        for i, (name, x) in enumerate(
            (("BTN_LEFT", BTN_XS[0]), ("BTN_MID", BTN_XS[1]), ("BTN_RIGHT", BTN_XS[2]))
        )
    ],
    "slider": {
        "part": "SS12D00G3 / MSK-12D19",
        "body_l": SLD_BODY_L,
        "body_w": SLD_BODY_W,
        "body_h": SLD_BODY_H,
        "handle": SLD_HANDLE,
        "travel": SLD_TRAVEL,
        "slot_l": SLD_SLOT_L,
        "slot_w": SLD_SLOT_W,
        "knob_l": SLD_KNOB_L,
        "knob_w": SLD_KNOB_W,
        "knob_h": SLD_KNOB_H,
        "travel_axis": "+X",
        "center": (SLD_X, SLD_Y, SLD_Z),
        "pos": (SLD_X, SLD_Y, SLD_Z),
        "rot_deg": SLD_ROT,
        "normal": TOP_NORMAL,
        "plane": _plane((SLD_X, SLD_Y, SLD_Z), TOP_NORMAL, (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)),
    },
    "amp_bay": {
        "board": "MAX98357A reserved",
        "l": AMP_L,
        "w": AMP_W,
        "h": AMP_H,
        "pos": AMP_POS,
        "rot_deg": (0.0, 0.0, 0.0),
        "long_axis": "+Y",
    },
}


@dataclass
class EnclosureConfig:
    """Typed snapshot of the live PARAMS dictionary."""

    params: Dict = field(default_factory=lambda: PARAMS)


CFG = EnclosureConfig()


# ---------------------------------------------------------------------------
# Collision / fit helpers
# ---------------------------------------------------------------------------

@dataclass
class OBB:
    name: str
    center: Vec3
    axes: Tuple[Vec3, Vec3, Vec3]
    half: Vec3
    mounted: bool = False


def _obb_from_local(
    name: str,
    pos: Vec3,
    rot_deg: Vec3,
    size: Vec3,
    mounted: bool = False,
) -> OBB:
    axes = _rot_xyz(*rot_deg)
    half = (size[0] / 2.0, size[1] / 2.0, size[2] / 2.0)
    return OBB(name=name, center=pos, axes=axes, half=half, mounted=mounted)


def _obb_corners(obb: OBB, inflate: float = 0.0) -> List[Vec3]:
    hx, hy, hz = obb.half[0] + inflate, obb.half[1] + inflate, obb.half[2] + inflate
    corners = []
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            for sz in (-1.0, 1.0):
                p = obb.center
                p = _add(p, _mul(obb.axes[0], sx * hx))
                p = _add(p, _mul(obb.axes[1], sy * hy))
                p = _add(p, _mul(obb.axes[2], sz * hz))
                corners.append(p)
    return corners


def _project_obb(obb: OBB, axis: Vec3, inflate: float = 0.0) -> Tuple[float, float]:
    axis_n = _norm(axis)
    corners = _obb_corners(obb, inflate)
    dots = [_dot(c, axis_n) for c in corners]
    return min(dots), max(dots)


def _obb_overlap(a: OBB, b: OBB, inflate_each: float = 0.0) -> bool:
    axes = list(a.axes) + list(b.axes)
    for i in range(3):
        for j in range(3):
            axes.append(_cross(a.axes[i], b.axes[j]))
    for axis in axes:
        if _length(axis) < 1e-10:
            continue
        amin, amax = _project_obb(a, axis, inflate_each)
        bmin, bmax = _project_obb(b, axis, inflate_each)
        if amax < bmin or bmax < amin:
            return False
    return True


def _point_in_poly_yz(y: float, z: float, poly: Sequence[Vec2], edge_tol: float = 0.05) -> bool:
    if _yz_edge_distance(y, z, poly) <= edge_tol:
        return True
    inside = False
    n = len(poly)
    for i in range(n):
        y1, z1 = poly[i]
        y2, z2 = poly[(i + 1) % n]
        if ((z1 > z) != (z2 > z)) and (
            y < (y2 - y1) * (z - z1) / ((z2 - z1) + 1e-18) + y1
        ):
            inside = not inside
    return inside


def _yz_edge_distance(y: float, z: float, poly: Sequence[Vec2]) -> float:
    best = 1e9
    n = len(poly)
    for i in range(n):
        y1, z1 = poly[i]
        y2, z2 = poly[(i + 1) % n]
        dy, dz = y2 - y1, z2 - z1
        length2 = dy * dy + dz * dz
        t = 0.0 if length2 < 1e-18 else max(0.0, min(1.0, ((y - y1) * dy + (z - z1) * dz) / length2))
        py, pz = y1 + t * dy, z1 + t * dz
        best = min(best, math.hypot(y - py, z - pz))
    return best


def _component_obbs() -> List[OBB]:
    display_size = (
        DISP_PCB_W,
        DISP_PCB_H,
        DISP_GLASS_T + DISP_PCB_T + DISP_HEADER_WIRE_KEEP,
    )
    # Glass and active area stay centered on X=0; the PCB is shifted toward +X
    # for the header. Wire keep-out extends inward from the PCB back.
    wire_shift = _mul(DISPLAY_NORMAL, -(DISP_HEADER_WIRE_KEEP / 2.0))
    display_center = _add(DISPLAY_PCB_CENTER, wire_shift)

    speaker_size = (SPK_CRADLE_ID, SPK_CRADLE_ID, SPK_REAR_CLEAR)
    # Occupied ESP32 volume is the real PCB plus upward header/DuPont keep-out.
    # USB-C shells sit in the rear-wall window and are checked as a wall feature.
    # ESP_BAY_L remains the longitudinal allowance checked against the cavity.
    esp_size = (ESP_PCB_W, ESP_PCB_L, ESP_PCB_T + ESP_HEADER_H)
    esp_center = (
        0.0,
        ESP_PCB_Y_CENTER,
        ESP_PCB_Z_BOTTOM + (ESP_PCB_T + ESP_HEADER_H) / 2.0,
    )

    boxes = [
        _obb_from_local("display", display_center, DISPLAY_ROT, display_size, mounted=True),
        _obb_from_local("speaker", SPEAKER_CRADLE_CENTER, SPEAKER_ROT, speaker_size, mounted=True),
        OBB(
            name="esp32",
            center=esp_center,
            axes=((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
            half=(esp_size[0] / 2.0, esp_size[1] / 2.0, esp_size[2] / 2.0),
            mounted=True,
        ),
        OBB(
            name="amp_bay",
            center=AMP_POS,
            axes=((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
            half=(AMP_W / 2.0, AMP_L / 2.0, AMP_H / 2.0),
            mounted=True,
        ),
    ]
    for btn in PARAMS["buttons"]:
        # Switch body hangs below the plateau; cap sits above.
        body_center = (btn["center"][0], btn["center"][1], OUTER_H - WALL - BTN_BODY_H / 2.0)
        boxes.append(
            OBB(
                name=btn["name"],
                center=body_center,
                axes=((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
                half=(BTN_POCKET / 2.0, BTN_POCKET / 2.0, BTN_BODY_H / 2.0),
                mounted=True,
            )
        )
    boxes.append(
        OBB(
            name="slider",
            center=(SLD_X, SLD_Y, OUTER_H - WALL - SLD_BODY_H / 2.0),
            axes=((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
            half=(SLD_BODY_L / 2.0, SLD_BODY_W / 2.0, SLD_BODY_H / 2.0),
            mounted=True,
        )
    )
    return boxes


def _check_walls(errors: List[str]) -> None:
    if WALL < 2.4 - 1e-9:
        errors.append(f"wall {WALL:.2f} mm is below the 2.4 mm print minimum")
    if WALL < MIN_WALL:
        errors.append(f"wall {WALL:.2f} mm is below the 2.0 mm structural minimum")
    if BASE_T < MIN_WALL:
        errors.append(f"base thickness {BASE_T:.2f} mm is below 2.0 mm")
    if not (0.25 - 1e-9 <= PRINT_TOL <= 0.30 + 1e-9):
        errors.append(f"print tolerance {PRINT_TOL:.2f} mm is outside 0.25-0.30 mm")


def _check_plane_handedness(errors: List[str]) -> None:
    planes = [
        ("display", PARAMS["display"]["plane"]),
        ("speaker", PARAMS["speaker"]["plane"]),
        ("usb", PARAMS["esp32"]["usb_plane"]),
        ("slider", PARAMS["slider"]["plane"]),
    ]
    for btn in PARAMS["buttons"]:
        planes.append((btn["name"], btn["plane"]))
    for name, plane in planes:
        handed = _cross(plane["u_axis"], plane["v_axis"])
        if _dot(handed, plane["normal"]) < 0.999:
            errors.append(f"{name} plane is not right-handed")
        if abs(_length(plane["normal"]) - 1.0) > 1e-6:
            errors.append(f"{name} normal is not unit length")


def _check_rotations(errors: List[str]) -> None:
    dx, dy, dz = _rot_xyz(*DISPLAY_ROT)
    if _dot(dz, DISPLAY_NORMAL) < 0.999:
        errors.append("display rot_deg does not match display normal")
    sx, sy, sz = _rot_xyz(*SPEAKER_ROT)
    if _dot(sz, SPEAKER_NORMAL) < 0.999:
        errors.append("speaker rot_deg does not match speaker normal")


def _check_neighbors(errors: List[str]) -> None:
    boxes = _component_obbs()
    inflate = CLEARANCE_NEIGHBOR / 2.0
    for i in range(len(boxes)):
        for j in range(i + 1, len(boxes)):
            a, b = boxes[i], boxes[j]
            if _obb_overlap(a, b, inflate_each=inflate):
                errors.append(
                    f"{a.name} and {b.name} violate {CLEARANCE_NEIGHBOR:.2f} mm neighbor clearance"
                )


def _check_cavity(errors: List[str]) -> None:
    inner_half_w = INNER_W / 2.0
    tray_parts = {"esp32", "amp_bay"}
    keep_outer = _offset_convex_ccw(PROFILE_OUTER_YZ, MIN_WALL)
    for obb in _component_obbs():
        for corner in _obb_corners(obb):
            x, y, z = corner
            if abs(x) > HALF_W - MIN_WALL + 0.05:
                errors.append(
                    f"{obb.name} corner X={x:.2f} breaks the {MIN_WALL:.1f} mm outer wall"
                )
            if not _point_in_poly_yz(y, z, PROFILE_OUTER_YZ, edge_tol=0.20):
                errors.append(
                    f"{obb.name} corner YZ=({y:.2f},{z:.2f}) leaves the outer solid"
                )
            if obb.name in tray_parts:
                if abs(x) > inner_half_w - CLEARANCE_WALL + 0.05:
                    errors.append(
                        f"{obb.name} corner X={x:.2f} is closer than {CLEARANCE_WALL:.1f} mm to a side wall"
                    )
                if z < BASE_T - 0.05:
                    errors.append(f"{obb.name} corner Z={z:.2f} sits below the base plate top")
                if not _point_in_poly_yz(y, z, PROFILE_INNER_YZ, edge_tol=0.05):
                    errors.append(
                        f"{obb.name} corner YZ=({y:.2f},{z:.2f}) is outside the inner cavity"
                    )
            elif not _point_in_poly_yz(y, z, keep_outer, edge_tol=0.35):
                # Wall-mounted hardware may occupy its pocket, but must leave
                # the 2.0 mm minimum outer skin except at intended cutouts.
                if abs(x) < inner_half_w - 0.4 and z > BASE_T + 0.4:
                    if not _point_in_poly_yz(y, z, PROFILE_INNER_YZ, edge_tol=WALL):
                        errors.append(
                            f"{obb.name} corner YZ=({y:.2f},{z:.2f}) violates the 2.0 mm outer wall"
                        )


def _check_usb_and_windows(errors: List[str]) -> None:
    usb_z = ESP_USB_Z
    if usb_z - ESP_USB_WINDOW_H / 2.0 < BASE_T + 0.4:
        errors.append("USB-C window collides with the base plate")
    if usb_z + ESP_USB_WINDOW_H / 2.0 > OUTER_H - WALL - 1.0:
        errors.append("USB-C window is too close to the rear top edge")
    if ESP_USB_WINDOW_W / 2.0 > ESP_PCB_W / 2.0 + 1.0:
        errors.append("USB-C window is wider than the DevKitC-1 short edge plus margin")
    if DISPLAY_WINDOW_OK := True:
        del DISPLAY_WINDOW_OK
    if DISP_WINDOW_W >= DISP_GLASS_W or DISP_WINDOW_H >= DISP_GLASS_H:
        errors.append("display window must stay inside the glass outline")
    if DISP_ACTIVE_W >= DISP_WINDOW_W or DISP_ACTIVE_H >= DISP_WINDOW_H:
        errors.append("display window must reveal the full active area")
    if SPK_CRADLE_ID < SPK_OD + 0.50:
        errors.append("speaker cradle ID must provide at least 0.25 mm radial clearance")
    if abs(SPK_CRADLE_ID - 40.60) > 1e-9:
        errors.append("speaker cradle ID must be 40.60 mm")


def _check_bosses(errors: List[str]) -> None:
    inner_half = INNER_W / 2.0
    for x, y in BOSS_XY:
        if abs(x) + M3_BOSS_OD / 2.0 > inner_half + 0.05:
            errors.append(f"boss at ({x:.2f},{y:.2f}) intersects a side wall")
        if not _point_in_poly_yz(y, BASE_T + 1.0, PROFILE_INNER_YZ):
            errors.append(f"boss at ({x:.2f},{y:.2f}) is outside the inner floor cavity")
        # Keep bosses off the ESP32 and amp footprints.
        if abs(x) < ESP_PCB_W / 2.0 + M3_BOSS_OD / 2.0 + 0.4 and (
            ESP_PCB_Y_MIN - 1.0 <= y <= ESP_PCB_Y_MAX + 1.0
        ):
            errors.append(f"boss at ({x:.2f},{y:.2f}) collides with the ESP32 keep-out")
        display_half_boss = M3_BOSS_OD / 2.0
        if y < 28.0 and (
            (x > 0 and x - display_half_boss < DISP_PCB_X_MAX + CLEARANCE_WALL)
            or (x < 0 and x + display_half_boss > DISP_PCB_X_MIN - CLEARANCE_WALL)
        ):
            errors.append(f"front boss at ({x:.2f},{y:.2f}) collides with the display PCB")


def _check_controls_on_plateau(errors: List[str]) -> None:
    for btn in PARAMS["buttons"]:
        x, y, z = btn["center"]
        if y - BTN_CAP_HEAD_D / 2.0 < Y_PLATEAU_FRONT + 1.0:
            errors.append(f"{btn['name']} is too close to the speaker-deck break")
        if y + BTN_CAP_HEAD_D / 2.0 > OUTER_D - WALL - 1.0:
            errors.append(f"{btn['name']} is too close to the rear edge")
        if abs(x) + BTN_CAP_HEAD_D / 2.0 > HALF_W - WALL - 1.0:
            errors.append(f"{btn['name']} is too close to a side wall")
    if SLD_Y - SLD_KNOB_W / 2.0 < Y_PLATEAU_FRONT + 1.0:
        errors.append("slider is too close to the speaker-deck break")
    if abs(SLD_X) + SLD_KNOB_L / 2.0 > HALF_W - WALL - 1.0:
        errors.append("slider is too close to a side wall")
    # Button-to-button pitch
    xs = [btn["center"][0] for btn in PARAMS["buttons"]]
    for i in range(len(xs) - 1):
        if xs[i + 1] - xs[i] < 10.0 - 1e-9:
            errors.append("button pitch is below 10 mm")
    if SLD_X - SLD_KNOB_L / 2.0 < xs[-1] + BTN_CAP_HEAD_D / 2.0 + 1.5:
        errors.append("slider collides with the right-hand button cap")


def _check_esp32_bay(errors: List[str]) -> None:
    front_inner_at_pcb = ESP_PCB_Z_BOTTOM * math.tan(_rad(FRONT_TILT_DEG)) + WALL / _C15
    if ESP_PCB_Y_MIN < front_inner_at_pcb + CLEARANCE_NEIGHBOR:
        errors.append("ESP32 bay does not clear the reclined front wall")
    if ESP_USB_FACE_Y > OUTER_D + 0.05:
        errors.append("ESP32 USB-C overhang exceeds the rear outer face")
    if ESP_PCB_Y_MAX > OUTER_D - WALL - 0.20:
        errors.append("ESP32 PCB is not clear of the inner rear wall")
    avail = (OUTER_D - WALL) - front_inner_at_pcb
    if avail < ESP_BAY_L:
        errors.append(
            f"longitudinal bay {avail:.2f} mm is shorter than the {ESP_BAY_L:.2f} mm ESP32 allowance"
        )
    header_top = ESP_PCB_Z_BOTTOM + ESP_PCB_T + ESP_HEADER_H
    if header_top + CLEARANCE_NEIGHBOR > OUTER_H - WALL:
        errors.append("ESP32 header keep-out hits the rear plateau ceiling")


def validate_params() -> List[str]:
    """Return a list of analytical fit errors. Empty list means PASS."""
    errors: List[str] = []
    _check_walls(errors)
    _check_plane_handedness(errors)
    _check_rotations(errors)
    _check_neighbors(errors)
    _check_cavity(errors)
    _check_usb_and_windows(errors)
    _check_bosses(errors)
    _check_controls_on_plateau(errors)
    _check_esp32_bay(errors)

    # Acoustic / viewing intent
    if abs(FRONT_TILT_DEG - 15.0) > 1e-9:
        errors.append("front tilt must remain 15 deg for the desk viewing angle")
    if not (30.0 <= SPEAKER_TILT_DEG <= 35.0):
        errors.append("speaker deck tilt must stay in the 30-35 deg forward-up band")
    if SPEAKER_NORMAL[1] >= 0.0 or SPEAKER_NORMAL[2] <= 0.0:
        errors.append("speaker acoustic axis must aim forward (-Y) and upward (+Z)")
    if DISPLAY_NORMAL[1] >= 0.0 or DISPLAY_NORMAL[2] <= 0.0:
        errors.append("display normal must aim toward the seated user")

    # Coordinate origin sanity
    if PROFILE_OUTER_YZ[0] != (0.0, 0.0):
        errors.append("outer profile must start at the front-bottom origin (Y=0, Z=0)")
    if not _almost(PROFILE_OUTER_YZ[1][0], OUTER_D):
        errors.append("outer depth does not match the rear profile vertex")

    return errors


def summary_lines() -> List[str]:
    return [
        "EvaPulse enclosure parameters",
        f"  outer WxDxH     : {OUTER_W:.2f} x {OUTER_D:.2f} x {OUTER_H:.2f} mm",
        f"  front tilt      : {FRONT_TILT_DEG:.1f} deg",
        f"  speaker tilt    : {SPEAKER_TILT_DEG:.1f} deg forward-up",
        f"  wall / base     : {WALL:.2f} / {BASE_T:.2f} mm",
        f"  display center  : {DISPLAY_OUTER_CENTER}",
        f"  speaker center  : {SPEAKER_OUTER_CENTER}",
        f"  ESP32 pos       : {ESP_POS}",
        f"  USB-C center    : {(0.0, OUTER_D, ESP_USB_Z)}",
        f"  buttons X       : {BTN_XS}  Y={BTN_Y:.2f}",
        f"  slider          : {(SLD_X, SLD_Y, SLD_Z)}",
        f"  bosses XY       : {BOSS_XY}",
    ]


if __name__ == "__main__":
    for line in summary_lines():
        print(line)
    problems = validate_params()
    if problems:
        print("FAIL")
        for item in problems:
            print(f"  - {item}")
        raise SystemExit(1)
    print("PASS")
