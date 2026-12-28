"""Master FreeCAD build, interference validation, export, and preview pipeline.

Run with:
    "C:\\Program Files\\FreeCAD 1.1\\bin\\python.exe" cad\\build_all.py
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import traceback
from typing import Dict, List, Optional, Sequence, Tuple

CAD_DIR = os.path.dirname(os.path.abspath(__file__))
if CAD_DIR not in sys.path:
    sys.path.insert(0, CAD_DIR)

import FreeCAD
import Part

from cad_utils import add_part_feature, check_interference, export_step, export_stl
from params import BASE_T, PARAMS, summary_lines, validate_params

PLA_DENSITY_G_CM3 = 1.24
INTERFERENCE_TOL_MM3 = 0.05

PRINTED_CONTROL_KEYS = ("button_cap_1", "button_cap_2", "button_cap_3", "slider_knob")
CONTROL_DOC_NAMES = {
    "button_cap_1": "ButtonCap_1",
    "button_cap_2": "ButtonCap_2",
    "button_cap_3": "ButtonCap_3",
    "slider_knob": "SliderKnob",
}
SHELL_COLOR = (0.78, 0.81, 0.85)
BASE_COLOR = (0.62, 0.66, 0.71)
CAP_COLOR = (0.16, 0.18, 0.22)
SLIDER_COLOR = (0.20, 0.46, 0.74)
HW_FALLBACK_COLOR = (0.35, 0.55, 0.38)


def _parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Build, validate, export, and render the EvaPulse enclosure."
    )
    parser.add_argument(
        "--allow-warnings",
        action="store_true",
        help="Print FAIL rows but exit 0 if geometry or interference checks fail.",
    )
    parser.add_argument(
        "--output-dir",
        default=os.path.join(CAD_DIR, "output"),
        help="Directory for FCStd, STEP, STL, JSON, and PNG outputs.",
    )
    return parser.parse_args(argv)


def _is_usable_shape(shape) -> bool:
    if shape is None:
        return False
    try:
        if shape.isNull():
            return False
    except Exception:
        return False
    return True


def _shape_volume(shape) -> float:
    try:
        return abs(float(shape.Volume))
    except Exception:
        return 0.0


def _solid_count(shape) -> int:
    try:
        return len(shape.Solids)
    except Exception:
        return 0


def _bbox_dict(shape) -> Dict[str, float]:
    bb = shape.BoundBox
    return {
        "xmin": float(bb.XMin),
        "ymin": float(bb.YMin),
        "zmin": float(bb.ZMin),
        "xmax": float(bb.XMax),
        "ymax": float(bb.YMax),
        "zmax": float(bb.ZMax),
        "xlen": float(bb.XLength),
        "ylen": float(bb.YLength),
        "zlen": float(bb.ZLength),
    }


def _copy_shape(shape):
    copied = shape.copy()
    copied.Placement = shape.Placement
    return copied


def _translate_z(shape, dz: float):
    moved = _copy_shape(shape)
    moved.translate(FreeCAD.Vector(0.0, 0.0, float(dz)))
    return moved


def _mesh_zmin(shape, deflection: float = 0.08) -> float:
    """Lowest tessellated Z. OCC BoundBox can overshoot curved faces."""
    try:
        points, _facets = shape.tessellate(float(deflection))
        if points:
            return min(float(point.z) for point in points)
    except Exception:
        pass
    return float(shape.BoundBox.ZMin)


def _ground_to_z0(shape):
    return _translate_z(shape, -_mesh_zmin(shape))


def _print_weight_g(volume_mm3: float) -> float:
    return (float(volume_mm3) / 1000.0) * PLA_DENSITY_G_CM3


def _normalize_color(color, default):
    if color is None:
        return default
    try:
        rgb = [float(color[0]), float(color[1]), float(color[2])]
    except Exception:
        return default
    out = []
    for channel in rgb:
        if channel > 1.0:
            channel = channel / 255.0
        out.append(min(1.0, max(0.0, channel)))
    return (out[0], out[1], out[2])


def _ref_name(key: str) -> str:
    cleaned = "".join(ch if ch.isalnum() else "_" for ch in str(key)).strip("_")
    if not cleaned:
        cleaned = "Hardware"
    if cleaned.lower().startswith("ref_"):
        return "Ref_" + cleaned[4:]
    mapping = {
        "display": "Ref_Display",
        "screen": "Ref_Display",
        "esp32": "Ref_ESP32",
        "mcu": "Ref_ESP32",
        "speaker": "Ref_Speaker",
        "spk": "Ref_Speaker",
        "btn_1": "Ref_Btn1",
        "btn_2": "Ref_Btn2",
        "btn_3": "Ref_Btn3",
        "button_1": "Ref_Btn1",
        "button_2": "Ref_Btn2",
        "button_3": "Ref_Btn3",
        "slider": "Ref_Slider",
        "amp": "Ref_Amp",
        "amp_bay": "Ref_Amp",
    }
    return mapping.get(cleaned.lower(), "Ref_" + cleaned)


class CheckResult:
    def __init__(self, name: str, passed: bool, detail: str, volume_mm3: Optional[float] = None):
        self.name = name
        self.passed = bool(passed)
        self.detail = detail
        self.volume_mm3 = volume_mm3

    def as_dict(self) -> Dict:
        payload = {
            "name": self.name,
            "result": "PASS" if self.passed else "FAIL",
            "detail": self.detail,
        }
        if self.volume_mm3 is not None:
            payload["volume_mm3"] = float(self.volume_mm3)
        return payload


def _check_printed_solid(name: str, shape) -> CheckResult:
    if not _is_usable_shape(shape):
        return CheckResult(name, False, "null shape")
    valid = False
    try:
        valid = bool(shape.isValid())
    except Exception:
        valid = False
    volume = _shape_volume(shape)
    solids = _solid_count(shape)
    passed = valid and volume > 0.0 and solids == 1
    detail = f"valid={valid} volume={volume:.3f} mm^3 solids={solids}"
    return CheckResult(name, passed, detail, volume)


def _check_pair(name: str, shape_a, shape_b, tol_mm3: float = INTERFERENCE_TOL_MM3) -> CheckResult:
    hit, volume = check_interference(shape_a, shape_b, tol_mm3=tol_mm3)
    detail = f"interference={volume:.4f} mm^3 tol={tol_mm3:.2f}"
    return CheckResult(name, not hit, detail, volume)


def _print_table(results: Sequence[CheckResult]) -> None:
    name_width = max(28, max((len(item.name) for item in results), default=28))
    header = f"{'CHECK':<{name_width}}  {'RESULT':<6}  DETAIL"
    print(header)
    print("-" * len(header))
    for item in results:
        status = "PASS" if item.passed else "FAIL"
        print(f"{item.name:<{name_width}}  {status:<6}  {item.detail}")
    failed = sum(1 for item in results if not item.passed)
    print("-" * len(header))
    print(f"{len(results) - failed} passed, {failed} failed, {len(results)} total")


def _import_builders():
    from back_base_tray import build_base_tray
    from components_mock import build_collision_solids, build_components
    from controls_parts import build_control_parts, build_printable_control_parts
    from enclosure_body import build_main_shell

    return {
        "build_main_shell": build_main_shell,
        "build_base_tray": build_base_tray,
        "build_control_parts": build_control_parts,
        "build_printable_control_parts": build_printable_control_parts,
        "build_components": build_components,
        "build_collision_solids": build_collision_solids,
    }


def _printed_parts(main_shell, base_tray, controls) -> Dict[str, object]:
    parts = {
        "main_shell": main_shell,
        "base_tray": base_tray,
    }
    for key in PRINTED_CONTROL_KEYS:
        if key not in controls:
            raise KeyError(f"build_control_parts() missing key {key!r}")
        parts[key] = controls[key]
    return parts


def _run_validation(main_shell, base_tray, controls, collision_solids) -> List[CheckResult]:
    results: List[CheckResult] = []
    printed = _printed_parts(main_shell, base_tray, controls)

    for name, shape in printed.items():
        results.append(_check_printed_solid(f"{name} solid", shape))

    results.append(_check_pair("main_shell vs base_tray", main_shell, base_tray))

    for printed_name, printed_shape in printed.items():
        for hw_name, hw_shape in collision_solids.items():
            results.append(
                _check_pair(f"{printed_name} vs {hw_name}", printed_shape, hw_shape)
            )

    for key in PRINTED_CONTROL_KEYS:
        results.append(_check_pair(f"{key} vs main_shell", controls[key], main_shell))

    return results


def _component_record(components: dict, key: str) -> Tuple[object, Tuple[float, float, float], int]:
    value = components[key]
    if isinstance(value, dict):
        shape = value.get("shape")
        color = _normalize_color(value.get("color"), HW_FALLBACK_COLOR)
        try:
            transparency = int(value.get("transparency", 0))
        except Exception:
            transparency = 0
        return shape, color, max(0, min(100, transparency))
    return value, HW_FALLBACK_COLOR, 0


def _write_document(output_path: str, main_shell, base_tray, controls, components) -> str:
    doc = FreeCAD.newDocument("EvaPulseEnclosure")
    try:
        add_part_feature(doc, "MainShell", main_shell, color=SHELL_COLOR, transparency=0)
        add_part_feature(doc, "BaseTray", base_tray, color=BASE_COLOR, transparency=0)
        for key in PRINTED_CONTROL_KEYS:
            color = SLIDER_COLOR if key == "slider_knob" else CAP_COLOR
            add_part_feature(doc, CONTROL_DOC_NAMES[key], controls[key], color=color, transparency=0)
        for key in components:
            shape, color, transparency = _component_record(components, key)
            if not _is_usable_shape(shape):
                continue
            add_part_feature(
                doc,
                _ref_name(key),
                shape,
                color=color,
                transparency=transparency,
            )
        doc.recompute()
        os.makedirs(os.path.dirname(os.path.abspath(output_path)), exist_ok=True)
        doc.saveAs(output_path)
    finally:
        FreeCAD.closeDocument(doc.Name)
    if not os.path.isfile(output_path) or os.path.getsize(output_path) <= 0:
        raise RuntimeError(f"FCStd export failed: {output_path}")
    return output_path


def _export_step_assembly(output_path: str, main_shell, base_tray, controls, components) -> str:
    shapes = [main_shell, base_tray]
    for key in PRINTED_CONTROL_KEYS:
        shapes.append(controls[key])
    for key in components:
        shape, _color, _transparency = _component_record(components, key)
        if _is_usable_shape(shape):
            shapes.append(shape)
    return export_step(shapes, output_path)


def _export_print_stls(stl_dir: str, main_shell, base_tray, printable_controls) -> Dict[str, str]:
    os.makedirs(stl_dir, exist_ok=True)
    if "button_cap" not in printable_controls:
        raise KeyError("build_printable_control_parts() missing key 'button_cap'")
    if "slider_knob" not in printable_controls:
        raise KeyError("build_printable_control_parts() missing key 'slider_knob'")

    # Bottom opening sits on the bed after the assembly-to-print Z shift.
    shell_print = _translate_z(main_shell, -BASE_T)
    base_print = _ground_to_z0(base_tray)
    cap_print = _ground_to_z0(printable_controls["button_cap"])
    knob_print = _ground_to_z0(printable_controls["slider_knob"])

    written = {
        "evapulse_main_shell.stl": export_stl(
            shell_print, os.path.join(stl_dir, "evapulse_main_shell.stl")
        ),
        "evapulse_base_tray.stl": export_stl(
            base_print, os.path.join(stl_dir, "evapulse_base_tray.stl")
        ),
        "evapulse_button_cap.stl": export_stl(
            cap_print, os.path.join(stl_dir, "evapulse_button_cap.stl")
        ),
        "evapulse_slider_knob.stl": export_stl(
            knob_print, os.path.join(stl_dir, "evapulse_slider_knob.stl")
        ),
    }
    return written


def _part_report(name: str, shape) -> Dict:
    volume = _shape_volume(shape)
    return {
        "name": name,
        "valid": bool(shape.isValid()) if _is_usable_shape(shape) else False,
        "solids": _solid_count(shape),
        "volume_mm3": volume,
        "print_weight_g_pla_1_24": _print_weight_g(volume),
        "bbox_mm": _bbox_dict(shape) if _is_usable_shape(shape) else None,
    }


def _write_validation_report(
    path: str,
    results: Sequence[CheckResult],
    main_shell,
    base_tray,
    controls,
    printable_controls,
    components,
    collision_solids,
    param_errors: Sequence[str],
) -> str:
    printed = _printed_parts(main_shell, base_tray, controls)
    interference_matrix = []
    for printed_name, printed_shape in printed.items():
        row = {"printed": printed_name, "against": {}}
        for hw_name, hw_shape in collision_solids.items():
            _hit, volume = check_interference(
                printed_shape, hw_shape, tol_mm3=INTERFERENCE_TOL_MM3
            )
            row["against"][str(hw_name)] = float(volume)
        interference_matrix.append(row)

    payload = {
        "project": "EvaPulse",
        "units": {"length": "mm", "volume": "mm^3", "mass": "g"},
        "pla_density_g_cm3": PLA_DENSITY_G_CM3,
        "interference_tolerance_mm3": INTERFERENCE_TOL_MM3,
        "params_ok": len(param_errors) == 0,
        "param_errors": list(param_errors),
        "printed_parts": [_part_report(name, shape) for name, shape in printed.items()],
        "printable_controls": [
            _part_report(name, shape) for name, shape in printable_controls.items()
        ],
        "hardware": [],
        "collision_solids": [],
        "checks": [item.as_dict() for item in results],
        "interference_matrix": interference_matrix,
        "summary": {
            "passed": sum(1 for item in results if item.passed),
            "failed": sum(1 for item in results if not item.passed),
            "total": len(results),
        },
    }

    for key, value in components.items():
        shape, color, transparency = _component_record(components, key)
        record = _part_report(str(key), shape) if _is_usable_shape(shape) else {"name": str(key)}
        record["color"] = list(color)
        record["transparency"] = transparency
        if isinstance(value, dict):
            record["category"] = value.get("category")
        payload["hardware"].append(record)

    for key, shape in collision_solids.items():
        payload["collision_solids"].append(
            _part_report(str(key), shape) if _is_usable_shape(shape) else {"name": str(key)}
        )

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(payload, handle, indent=2)
        handle.write("\n")
    return path


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(argv)
    output_dir = os.path.abspath(args.output_dir)
    stl_dir = os.path.join(output_dir, "stl")
    renders_dir = os.path.join(output_dir, "renders")

    print("EvaPulse CAD build")
    for line in summary_lines():
        print(line)

    param_errors = validate_params()
    if param_errors:
        print("FAIL  validate_params()")
        for item in param_errors:
            print(f"  - {item}")
        return 1
    print("PASS  validate_params()")

    try:
        builders = _import_builders()
    except Exception as exc:
        print(f"FAIL  importing sibling CAD modules: {exc}")
        traceback.print_exc()
        return 1

    try:
        main_shell = builders["build_main_shell"](PARAMS)
        base_tray = builders["build_base_tray"](PARAMS)
        controls = builders["build_control_parts"](PARAMS)
        printable_controls = builders["build_printable_control_parts"](PARAMS)
        components = builders["build_components"](PARAMS)
        collision_solids = builders["build_collision_solids"](PARAMS)
    except Exception as exc:
        print(f"FAIL  building CAD solids: {exc}")
        traceback.print_exc()
        return 1

    results = _run_validation(main_shell, base_tray, controls, collision_solids)
    print()
    print("Geometry and interference validation")
    _print_table(results)
    failed = [item for item in results if not item.passed]

    os.makedirs(output_dir, exist_ok=True)
    fcstd_path = os.path.join(output_dir, "evapulse_enclosure.FCStd")
    step_path = os.path.join(output_dir, "evapulse_assembly.step")
    report_path = os.path.join(output_dir, "validation_report.json")

    try:
        _write_document(fcstd_path, main_shell, base_tray, controls, components)
        print(f"Wrote {fcstd_path}")
        _export_step_assembly(step_path, main_shell, base_tray, controls, components)
        print(f"Wrote {step_path}")
        stl_paths = _export_print_stls(stl_dir, main_shell, base_tray, printable_controls)
        for name, path in stl_paths.items():
            print(f"Wrote {path}")
        _write_validation_report(
            report_path,
            results,
            main_shell,
            base_tray,
            controls,
            printable_controls,
            components,
            collision_solids,
            param_errors,
        )
        print(f"Wrote {report_path}")
    except Exception as exc:
        print(f"FAIL  export: {exc}")
        traceback.print_exc()
        return 1

    try:
        from render_views import render_all_views

        written = render_all_views(
            main_shell, base_tray, controls, components, renders_dir
        )
        for name, path in written.items():
            print(f"Wrote {path}")
    except Exception as exc:
        print(f"FAIL  rendering: {exc}")
        traceback.print_exc()
        if not args.allow_warnings:
            return 1

    if failed:
        print(f"FAIL  {len(failed)} validation check(s) failed")
        if args.allow_warnings:
            print("Continuing because --allow-warnings was passed")
            return 0
        return 1

    print("PASS  EvaPulse CAD build")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
