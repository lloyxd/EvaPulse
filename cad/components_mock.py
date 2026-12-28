"""Color-coded FreeCAD reference models for EvaPulse hardware fit-checks.

Builds real-size component solids from PARAMS so enclosure pockets can be
verified against physical parts rather than inflated keep-outs.
"""

from __future__ import annotations

import os
import sys
from typing import Dict, Sequence, Tuple

_CAD_DIR = os.path.dirname(os.path.abspath(__file__))
_ROOT_DIR = os.path.dirname(_CAD_DIR)
for _path in (_CAD_DIR, _ROOT_DIR):
    if _path not in sys.path:
        sys.path.insert(0, _path)

try:
    from params import PARAMS
except ImportError:
    from cad.params import PARAMS

try:
    import cad_utils
except ImportError:
    from cad import cad_utils

import FreeCAD
import Part


Color = Tuple[float, float, float]
Vec3 = Tuple[float, float, float]

_DISPLAY_GLASS_COLOR: Color = (0.10, 0.11, 0.13)
_DISPLAY_ACTIVE_COLOR: Color = (0.12, 0.72, 0.85)
_DISPLAY_PCB_COLOR: Color = (0.06, 0.24, 0.52)
_DISPLAY_HEADER_COLOR: Color = (0.80, 0.66, 0.20)
_ESP32_PCB_COLOR: Color = (0.12, 0.13, 0.15)
_ESP32_SHIELD_COLOR: Color = (0.76, 0.78, 0.80)
_ESP32_USBC_COLOR: Color = (0.78, 0.80, 0.82)
_ESP32_HEADER_COLOR: Color = (0.22, 0.22, 0.24)
_SPEAKER_COLOR: Color = (0.24, 0.26, 0.29)
_BUTTON_COLOR: Color = (0.30, 0.30, 0.32)
_SLIDER_COLOR: Color = (0.35, 0.35, 0.38)
_AMP_COLOR: Color = (0.15, 0.65, 0.35)

_USB_C_DEPTH = 7.50
_SHIELD_SIZE = (18.00, 18.00, 3.20)
_HEADER_ROW_PINS = 22
_HEADER_PLASTIC_W = 2.54
_PIN_SECTION = 0.64
_GLASS_FRONT_RECESS = 0.06
_ACTIVE_FRONT_Z = 0.02
_ACTIVE_BACK_Z = -0.06
_ACTIVE_FACE_T = _ACTIVE_FRONT_Z - _ACTIVE_BACK_Z
_SPEAKER_RIM_T = 2.00
_BTN_STEM_PROTRUDE = 1.70
_SLIDER_HANDLE = (2.00, 2.00, 4.50)
_COLLISION_EPS_MM3 = 1.0e-6


def _as_tuple(value: Sequence[float]) -> Vec3:
    return (float(value[0]), float(value[1]), float(value[2]))


def _bake(shape):
    baked = shape.copy()
    matrix = baked.Placement.toMatrix()
    baked.Placement = FreeCAD.Placement()
    baked.transformShape(matrix)
    return baked


def _placed(shape, origin: Sequence[float], normal: Sequence[float], u_axis: Sequence[float]):
    placed = _bake(shape)
    placement = cad_utils.make_placement_from_frame(origin, normal, u_axis)
    placed.transformShape(placement.toMatrix())
    return placed


def _entry(shape, color: Color, transparency: int, category: str) -> Dict:
    return {
        "shape": shape,
        "color": color,
        "transparency": int(transparency),
        "category": category,
    }


def _combine(shapes):
    usable = [shape for shape in shapes if shape is not None]
    if not usable:
        raise ValueError("cannot combine an empty shape list")
    try:
        fused = cad_utils.safe_fuse(usable)
        if fused.ShapeType == "Compound" and len(fused.Solids) == 1:
            return fused.Solids[0]
        return fused
    except Exception:
        compound = Part.makeCompound(usable)
        if compound.isNull() or not compound.isValid():
            raise RuntimeError("failed to combine component solids")
        return compound


def _cylinder(radius: float, height: float, z0: float, cx: float = 0.0, cy: float = 0.0):
    solid = Part.makeCylinder(
        float(radius),
        float(height),
        FreeCAD.Vector(float(cx), float(cy), float(z0)),
        FreeCAD.Vector(0.0, 0.0, 1.0),
    )
    if solid.isNull() or not solid.isValid():
        raise RuntimeError("cylinder construction failed")
    return solid


def _cone(radius_a: float, radius_b: float, height: float, z0: float):
    solid = Part.makeCone(
        float(radius_a),
        float(radius_b),
        float(height),
        FreeCAD.Vector(0.0, 0.0, float(z0)),
        FreeCAD.Vector(0.0, 0.0, 1.0),
    )
    if solid.isNull() or not solid.isValid():
        raise RuntimeError("cone construction failed")
    return solid


def _display_frame(params):
    display = params["display"]
    plane = display["plane"]
    return {
        "inner_center": _as_tuple(display["inner_center"]),
        "pos": _as_tuple(display["pos"]),
        "normal": _as_tuple(plane["normal"]),
        "u_axis": _as_tuple(plane["u_axis"]),
        "glass_w": float(display["glass_w"]),
        "glass_h": float(display["glass_h"]),
        "glass_t": float(display["glass_t"]),
        "active_w": float(display["active_w"]),
        "active_h": float(display["active_h"]),
        "pcb_w": float(display["pcb_w"]),
        "pcb_h": float(display["pcb_h"]),
        "pcb_t": float(display["pcb_t"]),
        "header_pins": int(display["header_pins"]),
        "header_pitch": float(display["header_pitch"]),
        "pcb_x_center": float(display["pcb_x_center"]),
        "pcb_x_max": float(display["pcb_x_max"]),
        "header_side_overhang": float(display["header_side_overhang"]),
    }


def _build_display_glass(frame):
    # Recess the glass front behind the inner bezel so it is not coplanar
    # with the cyan active area inside the 41.40 x 31.20 mm window.
    local = cad_utils.make_box_xy_centered(
        frame["glass_w"],
        frame["glass_h"],
        frame["glass_t"],
        z0=-(frame["glass_t"] + _GLASS_FRONT_RECESS),
    )
    return _placed(local, frame["inner_center"], frame["normal"], frame["u_axis"])


def _build_display_active(frame):
    # Active face sits from +0.02 to -0.06 mm along DISPLAY_NORMAL, inside
    # the bezel cutout and 0.08 mm proud of the recessed glass front.
    local = cad_utils.make_box_xy_centered(
        frame["active_w"],
        frame["active_h"],
        _ACTIVE_FACE_T,
        z0=_ACTIVE_BACK_Z,
    )
    return _placed(local, frame["inner_center"], frame["normal"], frame["u_axis"])


def _build_display_pcb(frame):
    local = cad_utils.make_box_centered(frame["pcb_w"], frame["pcb_h"], frame["pcb_t"])
    return _placed(local, frame["pos"], frame["normal"], frame["u_axis"])


def _build_display_header(frame, params):
    pin_len = float(params["display"].get("header_pin_len", 8.50))
    pins = frame["header_pins"]
    pitch = frame["header_pitch"]
    housing_x = _HEADER_PLASTIC_W
    housing_y = pins * pitch
    housing_z = 2.50
    # PCB local origin is the PCB center. The +X short edge sits at +pcb_w/2.
    edge_x = 0.5 * frame["pcb_w"]
    header_cx = edge_x - 0.50 * housing_x - 1.27
    pcb_back_z = -0.50 * frame["pcb_t"]

    housing = cad_utils.make_box_xy_centered(
        housing_x,
        housing_y,
        housing_z,
        z0=pcb_back_z - housing_z,
        cx=header_cx,
        cy=0.0,
    )
    pin_solids = [housing]
    y0 = -0.5 * (pins - 1) * pitch
    for index in range(pins):
        pin = cad_utils.make_box_xy_centered(
            _PIN_SECTION,
            _PIN_SECTION,
            pin_len,
            z0=pcb_back_z - pin_len,
            cx=header_cx,
            cy=y0 + index * pitch,
        )
        pin_solids.append(pin)
    local = _combine(pin_solids)
    return _placed(local, frame["pos"], frame["normal"], frame["u_axis"])


def _build_esp32_pcb(params):
    esp = params["esp32"]
    return cad_utils.make_box_centered(
        float(esp["pcb_w"]),
        float(esp["pcb_l"]),
        float(esp["pcb_t"]),
        center=_as_tuple(esp["pos"]),
    )


def _build_esp32_shield(params):
    esp = params["esp32"]
    pcb_z_top = float(esp["pcb_z_bottom"]) + float(esp["pcb_t"])
    front_half_cy = float(esp["pcb_y_min"]) + 0.25 * float(esp["pcb_l"])
    return cad_utils.make_box_xy_centered(
        _SHIELD_SIZE[0],
        _SHIELD_SIZE[1],
        _SHIELD_SIZE[2],
        z0=pcb_z_top,
        cx=0.0,
        cy=front_half_cy,
    )


def _build_esp32_usbc(params):
    esp = params["esp32"]
    usb_z = float(esp["usb_center"][2])
    face_y = float(esp["usb_face_y"])
    spacing = float(esp["usb_spacing"])
    port_w = float(esp["usb_port_w"])
    port_h = float(esp["usb_port_h"])
    back_y = face_y - _USB_C_DEPTH
    ports = []
    for sign in (-1.0, 1.0):
        origin = (sign * 0.5 * spacing, back_y, usb_z)
        local = cad_utils.make_stadium_slot(port_w, port_h, _USB_C_DEPTH)
        ports.append(_placed(local, origin, (0.0, 1.0, 0.0), (1.0, 0.0, 0.0)))
    return _combine(ports)


def _build_esp32_headers(params):
    esp = params["esp32"]
    pcb_w = float(esp["pcb_w"])
    pcb_z_top = float(esp["pcb_z_bottom"]) + float(esp["pcb_t"])
    header_h = float(esp["header_h"])
    row_l = _HEADER_ROW_PINS * 2.54
    cy = float(esp["pos"][1])
    half_w = 0.5 * pcb_w
    rows = []
    for sign in (-1.0, 1.0):
        cx = sign * (half_w - 0.5 * _HEADER_PLASTIC_W)
        rows.append(
            cad_utils.make_box_xy_centered(
                _HEADER_PLASTIC_W,
                row_l,
                header_h,
                z0=pcb_z_top,
                cx=cx,
                cy=cy,
            )
        )
    return _combine(rows)


def _build_speaker(params):
    speaker = params["speaker"]
    plane = speaker["plane"]
    od = float(speaker["od"])
    depth = float(speaker["depth"])
    magnet_d = float(speaker["magnet_d"])
    radius = 0.5 * od
    magnet_r = 0.5 * magnet_d
    rim_t = _SPEAKER_RIM_T
    magnet_h = 2.00
    basket_h = depth - rim_t - magnet_h
    if basket_h <= 0.0:
        raise ValueError("speaker depth is too small for rim, basket, and magnet")

    # Local +Z is the acoustic outward normal. The driver sits behind the
    # inner deck face, so the solid occupies local Z from 0 to -depth.
    rim = _cylinder(radius, rim_t, z0=-rim_t)
    basket = _cone(magnet_r + 1.50, radius - 2.00, basket_h, z0=-(rim_t + basket_h))
    step = _cylinder(magnet_r + 2.00, 0.80, z0=-(rim_t + basket_h + 0.10))
    magnet = _cylinder(magnet_r, magnet_h, z0=-depth)
    local = _combine([rim, basket, step, magnet])
    return _placed(
        local,
        _as_tuple(speaker["inner_center"]),
        _as_tuple(plane["normal"]),
        _as_tuple(plane["u_axis"]),
    )


def _build_button(button, params):
    enclosure = params["enclosure"]
    inner_z = float(enclosure["outer_h"]) - float(enclosure["wall"])
    body = float(button["body"])
    body_h = float(button["body_h"])
    stem_d = float(button["stem_d"])
    cx = float(button["center"][0])
    cy = float(button["center"][1])
    body_solid = cad_utils.make_box_xy_centered(
        body,
        body,
        body_h,
        z0=inner_z - body_h,
        cx=cx,
        cy=cy,
    )
    stem = _cylinder(0.5 * stem_d, _BTN_STEM_PROTRUDE, z0=inner_z, cx=cx, cy=cy)
    return _combine([body_solid, stem])


def _build_slider(params):
    slider = params["slider"]
    enclosure = params["enclosure"]
    inner_z = float(enclosure["outer_h"]) - float(enclosure["wall"])
    cx = float(slider["center"][0])
    cy = float(slider["center"][1])
    body_h = float(slider["body_h"])
    body = cad_utils.make_box_xy_centered(
        float(slider["body_l"]),
        float(slider["body_w"]),
        body_h,
        z0=inner_z - body_h,
        cx=cx,
        cy=cy,
    )
    handle_l, handle_w, handle_h = _SLIDER_HANDLE
    handle = cad_utils.make_box_xy_centered(
        handle_l,
        handle_w,
        handle_h,
        z0=inner_z,
        cx=cx,
        cy=cy,
    )
    return _combine([body, handle])


def _build_amp_bay(params):
    amp = params["amp_bay"]
    return cad_utils.make_box_centered(
        float(amp["w"]),
        float(amp["l"]),
        float(amp["h"]),
        center=_as_tuple(amp["pos"]),
    )


def build_components(params=PARAMS) -> dict:
    """Return color-coded FreeCAD mockup solids keyed by component name."""
    frame = _display_frame(params)
    components = {
        "display_glass": _entry(
            _build_display_glass(frame),
            _DISPLAY_GLASS_COLOR,
            0,
            "display",
        ),
        "display_active": _entry(
            _build_display_active(frame),
            _DISPLAY_ACTIVE_COLOR,
            0,
            "display",
        ),
        "display_pcb": _entry(
            _build_display_pcb(frame),
            _DISPLAY_PCB_COLOR,
            0,
            "display",
        ),
        "display_header": _entry(
            _build_display_header(frame, params),
            _DISPLAY_HEADER_COLOR,
            0,
            "display",
        ),
        "esp32_pcb": _entry(
            _build_esp32_pcb(params),
            _ESP32_PCB_COLOR,
            0,
            "esp32",
        ),
        "esp32_shield": _entry(
            _build_esp32_shield(params),
            _ESP32_SHIELD_COLOR,
            0,
            "esp32",
        ),
        "esp32_usbc": _entry(
            _build_esp32_usbc(params),
            _ESP32_USBC_COLOR,
            0,
            "esp32",
        ),
        "esp32_headers": _entry(
            _build_esp32_headers(params),
            _ESP32_HEADER_COLOR,
            0,
            "esp32",
        ),
        "speaker": _entry(
            _build_speaker(params),
            _SPEAKER_COLOR,
            0,
            "speaker",
        ),
        "slider": _entry(
            _build_slider(params),
            _SLIDER_COLOR,
            0,
            "slider",
        ),
        "amp_bay": _entry(
            _build_amp_bay(params),
            _AMP_COLOR,
            60,
            "amp_bay",
        ),
    }
    for button in params["buttons"]:
        key = f"btn_{int(button['id'])}"
        components[key] = _entry(
            _build_button(button, params),
            _BUTTON_COLOR,
            0,
            "button",
        )
    return components


def build_collision_solids(params=PARAMS) -> dict:
    """Return physical solids used for enclosure interference checks."""
    components = build_components(params)
    display = _combine(
        [
            components["display_glass"]["shape"],
            components["display_active"]["shape"],
            components["display_pcb"]["shape"],
            components["display_header"]["shape"],
        ]
    )
    esp32 = _combine(
        [
            components["esp32_pcb"]["shape"],
            components["esp32_shield"]["shape"],
            components["esp32_usbc"]["shape"],
            components["esp32_headers"]["shape"],
        ]
    )
    solids = {
        "display": display,
        "esp32": esp32,
        "speaker": components["speaker"]["shape"],
        "slider": components["slider"]["shape"],
        "amp_bay": components["amp_bay"]["shape"],
    }
    for button in params["buttons"]:
        key = f"btn_{int(button['id'])}"
        solids[key] = components[key]["shape"]
    return solids


def _shape_volume(shape) -> float:
    if shape is None:
        return 0.0
    try:
        if shape.isNull():
            return 0.0
    except Exception:
        return 0.0
    try:
        return abs(float(shape.Volume))
    except Exception:
        return 0.0


def _common_volume(shape_a, shape_b) -> float:
    common = shape_a.common(shape_b)
    return _shape_volume(common)


def _run_self_test() -> None:
    print("FreeCAD", ".".join(FreeCAD.Version()[:3]))
    components = build_components(PARAMS)
    required = [
        "display_glass",
        "display_active",
        "display_pcb",
        "display_header",
        "esp32_pcb",
        "esp32_shield",
        "esp32_usbc",
        "esp32_headers",
        "speaker",
        "btn_1",
        "btn_2",
        "btn_3",
        "slider",
        "amp_bay",
    ]
    failures = []

    for name in required:
        if name not in components:
            failures.append(f"missing component {name}")
            print(f"FAIL  missing {name}")
            continue
        entry = components[name]
        for key in ("shape", "color", "transparency", "category"):
            if key not in entry:
                failures.append(f"{name} missing key {key}")
        shape = entry["shape"]
        valid = bool(shape.isValid()) and _shape_volume(shape) > 0.0
        status = "PASS" if valid else "FAIL"
        print(f"{status}  {name} valid={shape.isValid()} volume={_shape_volume(shape):.3f} mm^3")
        if not valid:
            failures.append(f"{name} is invalid or has zero volume")

    solids = build_collision_solids(PARAMS)
    pair_names = ["display", "esp32", "speaker", "btn_1", "btn_2", "btn_3", "slider", "amp_bay"]
    for name in pair_names:
        if name not in solids:
            failures.append(f"missing collision solid {name}")
            print(f"FAIL  missing collision solid {name}")
            continue
        shape = solids[name]
        valid = bool(shape.isValid()) and _shape_volume(shape) > 0.0
        if not valid:
            failures.append(f"collision solid {name} is invalid")
            print(f"FAIL  collision {name} invalid")

    for i, name_a in enumerate(pair_names):
        for name_b in pair_names[i + 1 :]:
            volume = _common_volume(solids[name_a], solids[name_b])
            ok = volume <= _COLLISION_EPS_MM3
            status = "PASS" if ok else "FAIL"
            print(f"{status}  collision {name_a} vs {name_b}: {volume:.6f} mm^3")
            if not ok:
                failures.append(f"{name_a} overlaps {name_b} by {volume:.6f} mm^3")

    if failures:
        print("FAIL")
        for item in failures:
            print(f"  - {item}")
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    _run_self_test()
