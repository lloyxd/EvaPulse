"""Reusable FreeCAD 1.1 geometry helpers for EvaPulse enclosure CAD.

Built on FreeCAD + Part + Mesh so later scripts can place features on tilted
planes, build robust solids, run booleans, and export STL/STEP headless.
"""

from __future__ import annotations

import math
import os
from typing import List, Optional, Sequence, Tuple, Union

import FreeCAD
import Part

VectorLike = Union["FreeCAD.Vector", Sequence[float]]
ShapeLike = "Part.Shape"

_EPS = 1.0e-9
_ANGLE_EPS = 1.0e-12


def _as_vector(value: VectorLike, name: str = "vector") -> FreeCAD.Vector:
    if isinstance(value, FreeCAD.Vector):
        return FreeCAD.Vector(value.x, value.y, value.z)
    try:
        return FreeCAD.Vector(float(value[0]), float(value[1]), float(value[2]))
    except Exception as exc:
        raise TypeError(f"{name} must be a FreeCAD.Vector or a 3-sequence") from exc


def _unit(vector: FreeCAD.Vector, name: str) -> FreeCAD.Vector:
    length = float(vector.Length)
    if length < _EPS:
        raise ValueError(f"{name} must be a non-zero vector")
    return FreeCAD.Vector(vector.x / length, vector.y / length, vector.z / length)


def _ensure_parent_dir(filepath: str) -> str:
    path = os.path.abspath(filepath)
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    return path


def _is_usable_shape(shape) -> bool:
    if shape is None:
        return False
    try:
        if shape.isNull():
            return False
    except Exception:
        return False
    return True


def _shape_is_valid(shape) -> bool:
    if not _is_usable_shape(shape):
        return False
    try:
        return bool(shape.isValid())
    except Exception:
        return False


def _require_valid(shape, operation: str):
    if not _shape_is_valid(shape):
        raise RuntimeError(f"{operation} produced a null or invalid shape")
    return shape


def _as_shape_list(shapes) -> List:
    if shapes is None:
        return []
    if isinstance(shapes, (list, tuple)):
        collected = []
        for item in shapes:
            collected.extend(_as_shape_list(item))
        return collected
    return [shapes]


def _usable_shapes(shapes) -> List:
    return [shape for shape in _as_shape_list(shapes) if _is_usable_shape(shape)]


def _refine(shape):
    if not _is_usable_shape(shape):
        return shape
    try:
        refined = shape.removeSplitter()
        if _shape_is_valid(refined):
            return refined
    except Exception:
        pass
    return shape


def _apply_placement(shape, placement: Optional[FreeCAD.Placement]):
    if placement is None:
        return shape
    if not isinstance(placement, FreeCAD.Placement):
        raise TypeError("placement must be a FreeCAD.Placement or None")
    placed = shape.copy()
    placed.Placement = placement
    return placed


def make_placement_from_frame(
    origin: VectorLike,
    normal: VectorLike,
    u_axis: VectorLike,
) -> FreeCAD.Placement:
    """Return a Placement whose local +Z/+X/+Y match the given frame.

    Local +Z aligns with ``normal`` (normalized). Local +X aligns with
    ``u_axis`` after orthogonalizing it against the normal. Local +Y is
    ``normal x u_axis``. Translation is ``origin``.
    """
    origin_v = _as_vector(origin, "origin")
    z_axis = _unit(_as_vector(normal, "normal"), "normal")
    u_raw = _as_vector(u_axis, "u_axis")
    u_ortho = u_raw - z_axis * u_raw.dot(z_axis)
    if u_ortho.Length < _EPS:
        fallback = FreeCAD.Vector(1.0, 0.0, 0.0)
        if abs(z_axis.x) > 0.9:
            fallback = FreeCAD.Vector(0.0, 1.0, 0.0)
        u_ortho = fallback - z_axis * fallback.dot(z_axis)
    x_axis = _unit(u_ortho, "u_axis")
    y_axis = _unit(z_axis.cross(x_axis), "y_axis")
    x_axis = _unit(y_axis.cross(z_axis), "u_axis")
    rotation = FreeCAD.Rotation(x_axis, y_axis, z_axis, "XYZ")
    return FreeCAD.Placement(origin_v, rotation)


def make_box_centered(
    lx: float,
    ly: float,
    lz: float,
    center: VectorLike = (0.0, 0.0, 0.0),
):
    """Axis-aligned box centered on ``center`` in X, Y, and Z."""
    lx, ly, lz = float(lx), float(ly), float(lz)
    if min(lx, ly, lz) <= 0.0:
        raise ValueError("box dimensions must be positive")
    c = _as_vector(center, "center")
    box = Part.makeBox(lx, ly, lz)
    box.translate(FreeCAD.Vector(c.x - 0.5 * lx, c.y - 0.5 * ly, c.z - 0.5 * lz))
    return _require_valid(box, "make_box_centered")


def make_box_xy_centered(
    lx: float,
    ly: float,
    lz: float,
    z0: float = 0.0,
    cx: float = 0.0,
    cy: float = 0.0,
):
    """Axis-aligned box centered in X/Y with its bottom face at ``z0``."""
    lx, ly, lz = float(lx), float(ly), float(lz)
    if min(lx, ly, lz) <= 0.0:
        raise ValueError("box dimensions must be positive")
    box = Part.makeBox(
        lx,
        ly,
        lz,
        FreeCAD.Vector(float(cx) - 0.5 * lx, float(cy) - 0.5 * ly, float(z0)),
    )
    return _require_valid(box, "make_box_xy_centered")


def _rounded_rect_wire(lx: float, ly: float, radius: float, cx: float, cy: float, z0: float):
    hx = 0.5 * lx
    hy = 0.5 * ly
    r = float(radius)
    z = float(z0)
    x0 = float(cx)
    y0 = float(cy)

    def v(x, y):
        return FreeCAD.Vector(x0 + x, y0 + y, z)

    edges = []
    if hx - r > _EPS:
        edges.append(Part.LineSegment(v(-hx + r, -hy), v(hx - r, -hy)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(hx - r, -hy + r), FreeCAD.Vector(0.0, 0.0, 1.0), r),
            -0.5 * math.pi,
            0.0,
        ).toShape()
    )
    if hy - r > _EPS:
        edges.append(Part.LineSegment(v(hx, -hy + r), v(hx, hy - r)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(hx - r, hy - r), FreeCAD.Vector(0.0, 0.0, 1.0), r),
            0.0,
            0.5 * math.pi,
        ).toShape()
    )
    if hx - r > _EPS:
        edges.append(Part.LineSegment(v(hx - r, hy), v(-hx + r, hy)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(-hx + r, hy - r), FreeCAD.Vector(0.0, 0.0, 1.0), r),
            0.5 * math.pi,
            math.pi,
        ).toShape()
    )
    if hy - r > _EPS:
        edges.append(Part.LineSegment(v(-hx, hy - r), v(-hx, -hy + r)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(-hx + r, -hy + r), FreeCAD.Vector(0.0, 0.0, 1.0), r),
            math.pi,
            1.5 * math.pi,
        ).toShape()
    )
    wire = Part.Wire(edges)
    if not wire.isClosed():
        raise RuntimeError("rounded-rectangle wire is not closed")
    return wire


def make_rounded_rect_prism(
    lx: float,
    ly: float,
    lz: float,
    radius: float,
    center_xy: Sequence[float] = (0.0, 0.0),
    z0: float = 0.0,
):
    """Extrude a rounded rectangle into a clean solid prism.

    Prefer this over filleting a boolean result. ``radius`` is clamped to
    half the shorter XY side. A near-zero radius falls back to a box.
    """
    lx, ly, lz = float(lx), float(ly), float(lz)
    if min(lx, ly, lz) <= 0.0:
        raise ValueError("prism dimensions must be positive")
    cx, cy = float(center_xy[0]), float(center_xy[1])
    max_radius = 0.5 * min(lx, ly)
    radius = max(0.0, min(float(radius), max_radius))
    if radius <= _EPS:
        return make_box_xy_centered(lx, ly, lz, z0=z0, cx=cx, cy=cy)

    wire = _rounded_rect_wire(lx, ly, radius, cx, cy, z0)
    face = Part.Face(wire)
    solid = face.extrude(FreeCAD.Vector(0.0, 0.0, lz))
    return _require_valid(solid, "make_rounded_rect_prism")


def _stadium_wire(length: float, width: float, z0: float = 0.0):
    radius = 0.5 * width
    half_straight = 0.5 * (length - width)
    z = float(z0)

    def v(x, y):
        return FreeCAD.Vector(x, y, z)

    edges = []
    if half_straight > _EPS:
        edges.append(Part.LineSegment(v(-half_straight, -radius), v(half_straight, -radius)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(half_straight, 0.0), FreeCAD.Vector(0.0, 0.0, 1.0), radius),
            -0.5 * math.pi,
            0.5 * math.pi,
        ).toShape()
    )
    if half_straight > _EPS:
        edges.append(Part.LineSegment(v(half_straight, radius), v(-half_straight, radius)).toShape())
    edges.append(
        Part.ArcOfCircle(
            Part.Circle(v(-half_straight, 0.0), FreeCAD.Vector(0.0, 0.0, 1.0), radius),
            0.5 * math.pi,
            1.5 * math.pi,
        ).toShape()
    )
    wire = Part.Wire(edges)
    if not wire.isClosed():
        raise RuntimeError("stadium wire is not closed")
    return wire


def make_stadium_slot(
    length: float,
    width: float,
    depth: float,
    placement: Optional[FreeCAD.Placement] = None,
):
    """Solid slot with semicircular ends, for USB-C, sliders, and vents.

    Default pose: length along +X, width along Y, extrusion from z=0 to
    ``depth``, centered on the XY origin. ``length`` is the overall tip-to-tip
    size and must be at least ``width``.
    """
    length, width, depth = float(length), float(width), float(depth)
    if min(length, width, depth) <= 0.0:
        raise ValueError("slot dimensions must be positive")
    if length + _EPS < width:
        raise ValueError("stadium length must be greater than or equal to width")

    wire = _stadium_wire(length, width, z0=0.0)
    solid = Part.Face(wire).extrude(FreeCAD.Vector(0.0, 0.0, depth))
    solid = _require_valid(solid, "make_stadium_slot")
    return _apply_placement(solid, placement)


def safe_fuse(shapes):
    """Fuse one shape or a list of shapes, skipping null inputs."""
    usable = _usable_shapes(shapes)
    if not usable:
        raise ValueError("safe_fuse requires at least one non-null shape")
    result = usable[0]
    for tool in usable[1:]:
        result = result.fuse(tool)
    result = _refine(result)
    return _require_valid(result, "safe_fuse")


def safe_cut(base, tools):
    """Cut one tool or a list of tools from ``base``, skipping null tools."""
    if not _is_usable_shape(base):
        raise ValueError("safe_cut base shape is null")
    usable_tools = _usable_shapes(tools)
    result = base
    if usable_tools:
        result = base.cut(usable_tools if len(usable_tools) > 1 else usable_tools[0])
    result = _refine(result)
    return _require_valid(result, "safe_cut")


def check_interference(shape_a, shape_b, tol_mm3: float = 0.05) -> Tuple[bool, float]:
    """Return ``(has_collision, volume_mm3)`` from the common solid volume."""
    if not _is_usable_shape(shape_a) or not _is_usable_shape(shape_b):
        return (False, 0.0)
    common = shape_a.common(shape_b)
    volume = 0.0
    if _is_usable_shape(common):
        try:
            volume = abs(float(common.Volume))
        except Exception:
            volume = 0.0
    return (volume > float(tol_mm3), volume)


def _mesh_from_tessellation(shape, linear_deflection: float):
    import Mesh

    points, facets = shape.tessellate(float(linear_deflection))
    mesh = Mesh.Mesh()
    triangles = []
    for i0, i1, i2 in facets:
        triangles.append([points[i0], points[i1], points[i2]])
    if not triangles:
        raise RuntimeError("tessellation produced no facets")
    mesh.addFacets(triangles)
    return mesh


def export_stl(
    shape,
    filepath: str,
    linear_deflection: float = 0.05,
    angular_deflection: float = 0.2,
) -> str:
    """Export a watertight STL using MeshPart, with a tessellate fallback."""
    if not _is_usable_shape(shape):
        raise ValueError("export_stl requires a non-null shape")
    path = _ensure_parent_dir(filepath)
    mesh = None
    try:
        import MeshPart

        mesh = MeshPart.meshFromShape(
            Shape=shape,
            LinearDeflection=float(linear_deflection),
            AngularDeflection=float(angular_deflection),
            Relative=False,
        )
    except Exception:
        mesh = None
    if mesh is None or getattr(mesh, "CountFacets", 0) <= 0:
        mesh = _mesh_from_tessellation(shape, linear_deflection)
    mesh.write(path)
    if not os.path.isfile(path) or os.path.getsize(path) <= 0:
        raise RuntimeError(f"STL export failed: {path}")
    return path


def _objects_for_step(doc_or_objects) -> List:
    if hasattr(doc_or_objects, "Objects") and hasattr(doc_or_objects, "addObject"):
        candidates = list(doc_or_objects.Objects)
    elif isinstance(doc_or_objects, (list, tuple)):
        candidates = list(doc_or_objects)
    elif hasattr(doc_or_objects, "Shape"):
        candidates = [doc_or_objects]
    else:
        candidates = []
        if _is_usable_shape(doc_or_objects):
            return [doc_or_objects]
        raise TypeError("export_step expects a document, object, shape, or sequence of objects")

    exportable = []
    for item in candidates:
        if hasattr(item, "Shape") and _is_usable_shape(item.Shape):
            exportable.append(item)
        elif _is_usable_shape(item):
            exportable.append(item)
    return exportable


def export_step(doc_or_objects, filepath: str) -> str:
    """Export a document, object list, or shape to STEP."""
    path = _ensure_parent_dir(filepath)
    exportable = _objects_for_step(doc_or_objects)
    if not exportable:
        raise ValueError("export_step found no exportable shapes")

    if all(_is_usable_shape(item) and not hasattr(item, "Shape") for item in exportable):
        if len(exportable) == 1:
            exportable[0].exportStep(path)
        else:
            compound = Part.makeCompound(exportable)
            compound.exportStep(path)
    else:
        import Import

        document_objects = [item for item in exportable if hasattr(item, "Shape")]
        if not document_objects:
            raise ValueError("export_step found no document objects with shapes")
        Import.export(document_objects, path)

    if not os.path.isfile(path) or os.path.getsize(path) <= 0:
        raise RuntimeError(f"STEP export failed: {path}")
    return path


def _normalize_color(color: Sequence[float]) -> Tuple[float, float, float]:
    if color is None or len(color) < 3:
        raise ValueError("color must be an RGB sequence")
    rgb = []
    for channel in color[:3]:
        value = float(channel)
        if value > 1.0:
            value = value / 255.0
        rgb.append(min(1.0, max(0.0, value)))
    return (rgb[0], rgb[1], rgb[2])


def _set_property(obj, type_name: str, name: str, value, doc: str) -> None:
    if name not in obj.PropertiesList:
        obj.addProperty(type_name, name, "Appearance", doc)
    setattr(obj, name, value)


def add_part_feature(
    doc,
    name: str,
    shape,
    color: Sequence[float] = (0.75, 0.78, 0.82),
    transparency: int = 0,
):
    """Add a Part::Feature and persist color metadata in GUI and headless mode."""
    if doc is None:
        raise ValueError("add_part_feature requires a FreeCAD document")
    if not _is_usable_shape(shape):
        raise ValueError("add_part_feature requires a non-null shape")

    rgb = _normalize_color(color)
    transparency = int(max(0, min(100, int(transparency))))
    obj = doc.addObject("Part::Feature", str(name))
    obj.Label = str(name)
    obj.Shape = shape

    view = getattr(obj, "ViewObject", None)
    if view is not None:
        try:
            view.ShapeColor = rgb
        except Exception:
            pass
        try:
            view.Transparency = transparency
        except Exception:
            pass

    _set_property(obj, "App::PropertyColor", "CadColor", rgb + (1.0,), "Stored display color")
    _set_property(
        obj,
        "App::PropertyInteger",
        "CadTransparency",
        transparency,
        "Stored display transparency",
    )
    if view is None:
        try:
            _set_property(obj, "App::PropertyColor", "ShapeColor", rgb + (1.0,), "Headless display color")
        except Exception:
            pass
        try:
            _set_property(
                obj,
                "App::PropertyInteger",
                "Transparency",
                transparency,
                "Headless display transparency",
            )
        except Exception:
            pass

    doc.recompute()
    return obj


def _almost_equal(actual: float, expected: float, tol: float = 1.0e-6) -> bool:
    return abs(float(actual) - float(expected)) <= tol


def _assert(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def _run_self_test() -> None:
    import tempfile

    import Mesh  # noqa: F401  # imported to confirm Mesh is available

    print("FreeCAD", ".".join(FreeCAD.Version()[:3]))
    failures = []

    def check(name, fn):
        try:
            fn()
            print(f"PASS  {name}")
        except Exception as exc:
            failures.append((name, exc))
            print(f"FAIL  {name}: {type(exc).__name__}: {exc}")

    def test_placement_identity():
        placement = make_placement_from_frame((1.0, 2.0, 3.0), (0.0, 0.0, 1.0), (1.0, 0.0, 0.0))
        mapped_x = placement.Rotation.multVec(FreeCAD.Vector(1.0, 0.0, 0.0))
        mapped_y = placement.Rotation.multVec(FreeCAD.Vector(0.0, 1.0, 0.0))
        mapped_z = placement.Rotation.multVec(FreeCAD.Vector(0.0, 0.0, 1.0))
        _assert(_almost_equal(mapped_x.x, 1.0) and _almost_equal(mapped_x.y, 0.0), "identity +X")
        _assert(_almost_equal(mapped_y.y, 1.0) and _almost_equal(mapped_y.z, 0.0), "identity +Y")
        _assert(_almost_equal(mapped_z.z, 1.0), "identity +Z")
        _assert(_almost_equal(placement.Base.x, 1.0) and _almost_equal(placement.Base.z, 3.0), "origin")

    def test_placement_tilted():
        normal = FreeCAD.Vector(0.0, 1.0, 1.0)
        u_axis = FreeCAD.Vector(1.0, 0.2, 0.0)
        placement = make_placement_from_frame((4.0, 5.0, 6.0), normal, u_axis)
        n = _unit(normal, "normal")
        u = u_axis - n * u_axis.dot(n)
        u = _unit(u, "u")
        v = n.cross(u)
        mapped_x = placement.Rotation.multVec(FreeCAD.Vector(1.0, 0.0, 0.0))
        mapped_y = placement.Rotation.multVec(FreeCAD.Vector(0.0, 1.0, 0.0))
        mapped_z = placement.Rotation.multVec(FreeCAD.Vector(0.0, 0.0, 1.0))
        _assert((mapped_x - u).Length < 1.0e-9, "tilted +X")
        _assert((mapped_y - v).Length < 1.0e-9, "tilted +Y")
        _assert((mapped_z - n).Length < 1.0e-9, "tilted +Z")
        _assert((placement.Base - FreeCAD.Vector(4.0, 5.0, 6.0)).Length < 1.0e-12, "tilted origin")

    def test_boxes():
        centered = make_box_centered(10.0, 8.0, 6.0, center=(1.0, 2.0, 3.0))
        bb = centered.BoundBox
        _assert(_almost_equal(centered.Volume, 480.0, 1.0e-6), "centered volume")
        _assert(_almost_equal(bb.XMin, -4.0) and _almost_equal(bb.XMax, 6.0), "centered X")
        _assert(_almost_equal(bb.YMin, -2.0) and _almost_equal(bb.YMax, 6.0), "centered Y")
        _assert(_almost_equal(bb.ZMin, 0.0) and _almost_equal(bb.ZMax, 6.0), "centered Z")

        grounded = make_box_xy_centered(10.0, 4.0, 3.0, z0=1.5, cx=-2.0, cy=3.0)
        bb = grounded.BoundBox
        _assert(_almost_equal(grounded.Volume, 120.0, 1.0e-6), "xy volume")
        _assert(_almost_equal(bb.XMin, -7.0) and _almost_equal(bb.XMax, 3.0), "xy X")
        _assert(_almost_equal(bb.YMin, 1.0) and _almost_equal(bb.YMax, 5.0), "xy Y")
        _assert(_almost_equal(bb.ZMin, 1.5) and _almost_equal(bb.ZMax, 4.5), "xy Z")

    def test_rounded_rect():
        lx, ly, lz, radius = 20.0, 12.0, 8.0, 2.5
        solid = make_rounded_rect_prism(lx, ly, lz, radius, center_xy=(1.0, -2.0), z0=0.5)
        expected = (lx * ly - (4.0 - math.pi) * radius * radius) * lz
        _assert(_almost_equal(solid.Volume, expected, 1.0e-6), "rounded volume")
        bb = solid.BoundBox
        _assert(_almost_equal(bb.ZMin, 0.5) and _almost_equal(bb.ZMax, 8.5), "rounded Z")
        _assert(_almost_equal(0.5 * (bb.XMin + bb.XMax), 1.0, 1.0e-6), "rounded CX")
        fallback = make_rounded_rect_prism(6.0, 4.0, 2.0, 0.0)
        _assert(_almost_equal(fallback.Volume, 48.0, 1.0e-6), "zero-radius fallback")

    def test_stadium():
        length, width, depth = 16.0, 6.0, 4.0
        slot = make_stadium_slot(length, width, depth)
        expected = ((length - width) * width + math.pi * (0.5 * width) ** 2) * depth
        _assert(_almost_equal(slot.Volume, expected, 1.0e-6), "stadium volume")
        placement = make_placement_from_frame((10.0, 0.0, 0.0), (0.0, 0.0, 1.0), (0.0, 1.0, 0.0))
        placed = make_stadium_slot(length, width, depth, placement=placement)
        _assert(_almost_equal(placed.Volume, expected, 1.0e-6), "placed stadium volume")
        bb = placed.BoundBox
        _assert(_almost_equal(0.5 * (bb.XMin + bb.XMax), 10.0, 1.0e-4), "placed stadium X")

    def test_booleans_and_interference():
        a = make_box_centered(10.0, 10.0, 10.0)
        b = make_box_centered(10.0, 10.0, 10.0, center=(5.0, 0.0, 0.0))
        fused = safe_fuse([a, None, b, Part.Shape()])
        _assert(_almost_equal(fused.Volume, 1500.0, 1.0e-4), "fuse volume")
        cut = safe_cut(a, [b, None])
        _assert(_almost_equal(cut.Volume, 500.0, 1.0e-4), "cut volume")
        hit, volume = check_interference(a, b)
        _assert(hit and _almost_equal(volume, 500.0, 1.0e-4), "interference hit")
        far = make_box_centered(2.0, 2.0, 2.0, center=(40.0, 0.0, 0.0))
        miss, miss_volume = check_interference(a, far)
        _assert((not miss) and miss_volume <= 0.05, "interference miss")
        single = safe_fuse(a)
        _assert(_almost_equal(single.Volume, 1000.0, 1.0e-6), "single fuse")

    def test_export_and_feature():
        work = tempfile.mkdtemp(prefix="cad_utils_")
        solid = make_rounded_rect_prism(12.0, 8.0, 4.0, 1.5)
        stl_path = export_stl(solid, os.path.join(work, "preview.stl"))
        _assert(os.path.getsize(stl_path) > 80, "stl size")

        doc = FreeCAD.newDocument("CadUtilsSelfTest")
        try:
            feature = add_part_feature(doc, "RoundedBody", solid, color=(0.75, 0.78, 0.82), transparency=10)
            _assert(feature.Shape.isValid(), "feature shape")
            _assert("CadColor" in feature.PropertiesList, "CadColor stored")
            _assert("CadTransparency" in feature.PropertiesList, "CadTransparency stored")
            _assert(int(feature.CadTransparency) == 10, "transparency value")
            step_path = export_step(doc, os.path.join(work, "preview.step"))
            _assert(os.path.getsize(step_path) > 80, "step size")
            step_obj = export_step([feature], os.path.join(work, "preview_obj.step"))
            _assert(os.path.getsize(step_obj) > 80, "step object size")
        finally:
            FreeCAD.closeDocument(doc.Name)

        shape_step = export_step(solid, os.path.join(work, "preview_shape.step"))
        _assert(os.path.getsize(shape_step) > 80, "step shape size")

    check("make_placement_from_frame identity", test_placement_identity)
    check("make_placement_from_frame tilted", test_placement_tilted)
    check("box helpers", test_boxes)
    check("make_rounded_rect_prism", test_rounded_rect)
    check("make_stadium_slot", test_stadium)
    check("booleans and interference", test_booleans_and_interference)
    check("export and add_part_feature", test_export_and_feature)

    if failures:
        print(f"{len(failures)} self-test failure(s)")
        raise SystemExit(1)
    print("All cad_utils self-tests passed")


if __name__ == "__main__":
    _run_self_test()
