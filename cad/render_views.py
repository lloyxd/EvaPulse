"""Headless 3D preview renderer for the EvaPulse enclosure.

Runs under FreeCAD 1.1 Python. Prefers Coin3D ``SoOffscreenRenderer`` with
two-point directional lighting, then falls back to a matplotlib Agg
``Poly3DCollection`` renderer when offscreen GL is unavailable.

Coin ``writeToFile`` needs the missing simage library, so PNG output is
assembled from ``SoOffscreenRenderer.getBuffer()`` and saved with Pillow.
"""

from __future__ import annotations

import math
import os
import sys
import tempfile
from typing import Dict, Iterable, List, Optional, Sequence, Tuple, Union

CAD_DIR = os.path.dirname(os.path.abspath(__file__))
if CAD_DIR not in sys.path:
    sys.path.insert(0, CAD_DIR)

Color = Tuple[float, float, float]
Vec3 = Tuple[float, float, float]
RenderItem = Dict[str, object]

_DEFAULT_BG = (0.96, 0.97, 0.98)
_DEFAULT_SIZE = (1200, 900)
_DEFAULT_UP = (0.0, 0.0, 1.0)
_SHELL_COLOR = (0.78, 0.81, 0.85)
_BASE_COLOR = (0.62, 0.66, 0.71)
_CAP_COLOR = (0.16, 0.18, 0.22)
_SLIDER_COLOR = (0.20, 0.46, 0.74)
_CUT_SHELL_COLOR = (0.74, 0.77, 0.82)
_FALLBACK_HW_COLOR = (0.35, 0.55, 0.38)


def _ensure_parent_dir(filepath: str) -> str:
    path = os.path.abspath(filepath)
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    return path


def _as_rgb(color, default: Color = (0.75, 0.78, 0.82)) -> Color:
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


def _as_transparency(value) -> float:
    try:
        transparency = float(value)
    except Exception:
        transparency = 0.0
    if transparency > 1.0:
        transparency = transparency / 100.0
    return min(1.0, max(0.0, transparency))


def _as_vec3(value, default: Vec3) -> Vec3:
    if value is None:
        return default
    try:
        return (float(value[0]), float(value[1]), float(value[2]))
    except Exception:
        return default


def _length(vec: Vec3) -> float:
    return math.sqrt(vec[0] * vec[0] + vec[1] * vec[1] + vec[2] * vec[2])


def _normalize(vec: Vec3, default: Vec3 = (0.0, 0.0, 1.0)) -> Vec3:
    length = _length(vec)
    if length <= 1.0e-12:
        return default
    return (vec[0] / length, vec[1] / length, vec[2] / length)


def _cross(a: Vec3, b: Vec3) -> Vec3:
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _dot(a: Vec3, b: Vec3) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _add(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _mul(a: Vec3, scale: float) -> Vec3:
    return (a[0] * scale, a[1] * scale, a[2] * scale)


def _is_usable_shape(shape) -> bool:
    if shape is None:
        return False
    try:
        if shape.isNull():
            return False
    except Exception:
        return False
    return True


def _copy_shape(shape):
    copied = shape.copy()
    copied.Placement = shape.Placement
    return copied


def _translate_shape(shape, delta: Sequence[float]):
    import FreeCAD

    moved = _copy_shape(shape)
    moved.translate(FreeCAD.Vector(float(delta[0]), float(delta[1]), float(delta[2])))
    return moved


def _normalize_item(item) -> Optional[RenderItem]:
    if item is None:
        return None
    if isinstance(item, dict):
        shape = item.get("shape")
        color = item.get("color", (0.75, 0.78, 0.82))
        transparency = item.get("transparency", 0)
    else:
        shape = item
        color = (0.75, 0.78, 0.82)
        transparency = 0
    if not _is_usable_shape(shape):
        return None
    return {
        "shape": shape,
        "color": _as_rgb(color),
        "transparency": int(round(_as_transparency(transparency) * 100.0)),
    }


def _usable_items(items: Iterable) -> List[RenderItem]:
    collected = []
    for item in items or []:
        normalized = _normalize_item(item)
        if normalized is not None:
            collected.append(normalized)
    return collected


def _scene_bbox(items: Sequence[RenderItem]) -> Tuple[Vec3, Vec3, Vec3, float]:
    xmin = ymin = zmin = float("inf")
    xmax = ymax = zmax = float("-inf")
    for item in items:
        bb = item["shape"].BoundBox
        xmin = min(xmin, float(bb.XMin))
        ymin = min(ymin, float(bb.YMin))
        zmin = min(zmin, float(bb.ZMin))
        xmax = max(xmax, float(bb.XMax))
        ymax = max(ymax, float(bb.YMax))
        zmax = max(zmax, float(bb.ZMax))
    if not math.isfinite(xmin):
        xmin, ymin, zmin = -10.0, -10.0, -10.0
        xmax, ymax, zmax = 10.0, 10.0, 10.0
    center = (0.5 * (xmin + xmax), 0.5 * (ymin + ymax), 0.5 * (zmin + zmax))
    extent = (max(1.0, xmax - xmin), max(1.0, ymax - ymin), max(1.0, zmax - zmin))
    diagonal = math.sqrt(extent[0] ** 2 + extent[1] ** 2 + extent[2] ** 2)
    return center, extent, (xmin, ymin, zmin), diagonal


def _triangle_normal(p0, p1, p2) -> Vec3:
    ax, ay, az = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
    bx, by, bz = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
    normal = _cross((ax, ay, az), (bx, by, bz))
    return _normalize(normal, (0.0, 0.0, 1.0))


def _tessellate_shape(shape, linear_deflection: float = 0.16):
    """Return (points, triangles, face_normals) for a FreeCAD shape."""
    points: List[Tuple[float, float, float]] = []
    triangles: List[Tuple[int, int, int]] = []
    normals: List[Vec3] = []

    try:
        import MeshPart

        mesh = MeshPart.meshFromShape(
            Shape=shape,
            LinearDeflection=float(linear_deflection),
            AngularDeflection=0.28,
            Relative=False,
        )
        if getattr(mesh, "CountFacets", 0) > 0:
            for facet in mesh.Facets:
                pts = facet.Points
                if len(pts) < 3:
                    continue
                base = len(points)
                tri_pts = []
                for pt in pts[:3]:
                    xyz = (float(pt[0]), float(pt[1]), float(pt[2]))
                    points.append(xyz)
                    tri_pts.append(xyz)
                triangles.append((base, base + 1, base + 2))
                raw = getattr(facet, "Normal", None)
                if raw is not None:
                    normals.append(_normalize((float(raw.x), float(raw.y), float(raw.z))))
                else:
                    normals.append(_triangle_normal(tri_pts[0], tri_pts[1], tri_pts[2]))
            if triangles:
                return points, triangles, normals
    except Exception:
        points, triangles, normals = [], [], []

    raw_points, facets = shape.tessellate(float(linear_deflection))
    points = [(float(p.x), float(p.y), float(p.z)) for p in raw_points]
    for i0, i1, i2 in facets:
        triangles.append((int(i0), int(i1), int(i2)))
        normals.append(_triangle_normal(points[i0], points[i1], points[i2]))
    if not triangles:
        raise RuntimeError("tessellation produced no facets")
    return points, triangles, normals


def _camera_basis(camera_dir: Vec3, up: Vec3) -> Tuple[Vec3, Vec3, Vec3]:
    view_from_scene = _normalize(_as_vec3(camera_dir, (1.0, -1.0, 0.8)), (1.0, -1.0, 0.8))
    up_hint = _normalize(_as_vec3(up, _DEFAULT_UP), _DEFAULT_UP)
    if abs(_dot(view_from_scene, up_hint)) > 0.98:
        up_hint = (0.0, 1.0, 0.0) if abs(view_from_scene[2]) > 0.9 else _DEFAULT_UP
    look = _mul(view_from_scene, -1.0)
    right = _normalize(_cross(look, up_hint), (1.0, 0.0, 0.0))
    true_up = _normalize(_cross(right, look), up_hint)
    return view_from_scene, true_up, look


def _studio_lights(view_from_scene: Vec3, true_up: Vec3, look: Vec3) -> List[Tuple[Vec3, float, Color]]:
    """Camera-relative studio rig: overhead key, headlight fill, and rim.

    Coin directional ``direction`` is the ray travel vector (light toward scene).
    The headlight therefore follows ``look`` / ``-camera_dir`` so every viewing
    angle, including the rear wall, receives a gentle fill.
    """
    right = _normalize(_cross(look, true_up), (1.0, 0.0, 0.0))
    key_dir = _normalize(
        _add(_mul(true_up, -0.92), _add(_mul(look, 0.22), _mul(right, -0.18))),
        (0.12, 0.08, -1.0),
    )
    head_dir = _normalize(look, (0.0, 1.0, 0.0))
    rim_dir = _normalize(
        _add(_mul(view_from_scene, 0.42), _add(_mul(true_up, -0.78), _mul(right, 0.38))),
        (0.0, 0.0, -1.0),
    )
    side_dir = _normalize(
        _add(_mul(look, 0.28), _add(_mul(right, 0.86), _mul(true_up, -0.32))),
        (1.0, 0.0, -0.2),
    )
    return [
        (key_dir, 0.66, (1.00, 0.99, 0.96)),
        (head_dir, 0.38, (0.93, 0.96, 1.00)),
        (rim_dir, 0.30, (1.00, 0.98, 0.94)),
        (side_dir, 0.20, (0.88, 0.91, 0.98)),
    ]


def _load_font(size: int):
    from PIL import ImageFont

    candidates = [
        r"C:\Windows\Fonts\segoeui.ttf",
        r"C:\Windows\Fonts\arial.ttf",
        r"C:\Windows\Fonts\calibri.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    ]
    for path in candidates:
        if os.path.isfile(path):
            try:
                return ImageFont.truetype(path, size=size)
            except Exception:
                continue
    return ImageFont.load_default()


def _overlay_title(image, title: Optional[str], bg_color: Color):
    if not title:
        return image
    from PIL import ImageDraw

    draw = ImageDraw.Draw(image)
    font = _load_font(28)
    text = str(title)
    bbox = draw.textbbox((0, 0), text, font=font)
    text_w = bbox[2] - bbox[0]
    text_h = bbox[3] - bbox[1]
    pad_x, pad_y = 18, 12
    x = 24
    y = 20
    fill = tuple(int(round(c * 255.0)) for c in bg_color)
    draw.rounded_rectangle(
        (x - 10, y - 8, x + text_w + pad_x, y + text_h + pad_y),
        radius=8,
        fill=fill + (230,) if image.mode == "RGBA" else fill,
    )
    draw.text((x, y), text, fill=(36, 42, 50), font=font)
    return image


def _save_rgb_image(image, filepath: str, title: Optional[str], bg_color: Color) -> str:
    path = _ensure_parent_dir(filepath)
    if image.mode != "RGB":
        image = image.convert("RGB")
    image = _overlay_title(image, title, bg_color)
    image.save(path, format="PNG")
    if not os.path.isfile(path) or os.path.getsize(path) <= 0:
        raise RuntimeError(f"failed to write PNG: {path}")
    return path


def _image_is_nonblank(image, bg_color: Color, min_fraction: float = 0.004) -> bool:
    rgb = image.convert("RGB")
    bg = tuple(int(round(c * 255.0)) for c in bg_color)
    pixels = rgb.getdata()
    total = rgb.size[0] * rgb.size[1]
    changed = 0
    for pixel in pixels:
        if abs(pixel[0] - bg[0]) > 8 or abs(pixel[1] - bg[1]) > 8 or abs(pixel[2] - bg[2]) > 8:
            changed += 1
            if changed >= max(32, int(total * min_fraction)):
                return True
    return changed >= max(32, int(total * min_fraction))


def _coin_available() -> bool:
    try:
        from pivy import coin  # noqa: F401

        return True
    except Exception:
        return False


def _init_coin():
    from pivy import coin

    if not coin.SoDB.isInitialized():
        coin.SoDB.init()
    return coin


def _add_coin_mesh(coin, parent, item: RenderItem, linear_deflection: float) -> None:
    points, triangles, normals = _tessellate_shape(item["shape"], linear_deflection)
    color = item["color"]
    transparency = _as_transparency(item["transparency"])

    sep = coin.SoSeparator()
    material = coin.SoMaterial()
    material.diffuseColor.setValue(color[0], color[1], color[2])
    material.ambientColor.setValue(color[0] * 0.32, color[1] * 0.32, color[2] * 0.32)
    material.specularColor.setValue(0.28, 0.29, 0.31)
    material.emissiveColor.setValue(0.0, 0.0, 0.0)
    material.shininess = 0.36
    material.transparency = transparency
    sep.addChild(material)

    hints = coin.SoShapeHints()
    hints.vertexOrdering = coin.SoShapeHints.COUNTERCLOCKWISE
    hints.shapeType = coin.SoShapeHints.UNKNOWN_SHAPE_TYPE
    hints.creaseAngle = 0.45
    sep.addChild(hints)

    coords = coin.SoCoordinate3()
    coords.point.setValues(0, len(points), points)
    sep.addChild(coords)

    normal_node = coin.SoNormal()
    normal_node.vector.setValues(0, len(normals), normals)
    sep.addChild(normal_node)

    binding = coin.SoNormalBinding()
    binding.value = coin.SoNormalBinding.PER_FACE
    sep.addChild(binding)

    indices: List[int] = []
    for i0, i1, i2 in triangles:
        indices.extend((i0, i1, i2, -1))
    faces = coin.SoIndexedFaceSet()
    faces.coordIndex.setValues(0, len(indices), indices)
    sep.addChild(faces)
    parent.addChild(sep)


def _render_scene_coin(
    items: Sequence[RenderItem],
    filepath: str,
    camera_dir: Vec3,
    up: Vec3,
    size: Tuple[int, int],
    bg_color: Color,
    title: Optional[str],
) -> str:
    from PIL import Image

    coin = _init_coin()
    width, height = int(size[0]), int(size[1])
    viewport = coin.SbViewportRegion(width, height)
    renderer = coin.SoOffscreenRenderer(viewport)
    try:
        renderer.setPbufferEnable(True)
    except Exception:
        pass
    renderer.setBackgroundColor(coin.SbColor(bg_color[0], bg_color[1], bg_color[2]))
    renderer.setComponents(coin.SoOffscreenRenderer.RGB)

    root = coin.SoSeparator()
    transparency = coin.SoTransparencyType()
    transparency.value = coin.SoTransparencyType.SORTED_OBJECT_SORTED_TRIANGLE_BLEND
    root.addChild(transparency)

    light_model = coin.SoLightModel()
    light_model.model = coin.SoLightModel.PHONG
    root.addChild(light_model)

    environment = coin.SoEnvironment()
    environment.ambientIntensity = 0.18
    environment.ambientColor.setValue(0.90, 0.93, 0.97)
    root.addChild(environment)

    center, _extent, _min_corner, diagonal = _scene_bbox(items)
    view_from_scene, true_up, look = _camera_basis(camera_dir, up)
    distance = max(40.0, diagonal * 2.15)
    position = _add(center, _mul(view_from_scene, distance))

    camera = coin.SoPerspectiveCamera()
    camera.aspectRatio = float(width) / float(max(1, height))
    camera.position.setValue(position[0], position[1], position[2])
    camera.pointAt(
        coin.SbVec3f(center[0], center[1], center[2]),
        coin.SbVec3f(true_up[0], true_up[1], true_up[2]),
    )
    fit_radius = 0.62 * diagonal
    camera.heightAngle = 2.0 * math.atan(fit_radius / distance)
    camera.nearDistance = max(0.5, distance - diagonal * 1.4)
    camera.farDistance = distance + diagonal * 2.4
    root.addChild(camera)

    for direction, intensity, light_color in _studio_lights(view_from_scene, true_up, look):
        light = coin.SoDirectionalLight()
        light.direction.setValue(direction[0], direction[1], direction[2])
        light.intensity = float(intensity)
        light.color.setValue(light_color[0], light_color[1], light_color[2])
        root.addChild(light)

    opaque = [item for item in items if _as_transparency(item["transparency"]) <= 0.01]
    translucent = [item for item in items if _as_transparency(item["transparency"]) > 0.01]
    deflection = 0.14 if diagonal < 250.0 else 0.20
    for item in opaque + translucent:
        _add_coin_mesh(coin, root, item, deflection)

    if not renderer.render(root):
        raise RuntimeError("Coin3D SoOffscreenRenderer.render() failed")

    buffer = renderer.getBuffer()
    if not buffer:
        raise RuntimeError("Coin3D offscreen renderer returned an empty buffer")
    expected = width * height * 3
    if len(buffer) < expected:
        raise RuntimeError(
            f"Coin3D buffer length {len(buffer)} is smaller than expected {expected}"
        )

    image = Image.frombytes("RGB", (width, height), bytes(buffer[:expected]))
    # Coin / OpenGL buffers are bottom-up; Pillow expects top-down rows.
    image = image.transpose(Image.FLIP_TOP_BOTTOM)
    if not _image_is_nonblank(image, bg_color):
        raise RuntimeError("Coin3D render produced a blank image")
    return _save_rgb_image(image, filepath, title, bg_color)


def _shade_face(normal: Vec3, color: Color, camera_dir: Vec3) -> Color:
    view_from_scene, true_up, look = _camera_basis(camera_dir, _DEFAULT_UP)
    intensity = 0.30
    for direction, light_intensity, _light_color in _studio_lights(view_from_scene, true_up, look):
        # Matplotlib shading uses the direction toward the light.
        to_light = _mul(direction, -1.0)
        intensity += float(light_intensity) * max(0.0, _dot(normal, to_light))
    intensity += 0.10 * max(0.0, _dot(normal, view_from_scene))
    intensity = min(1.0, intensity)
    return (
        min(1.0, color[0] * intensity),
        min(1.0, color[1] * intensity),
        min(1.0, color[2] * intensity),
    )


def _render_scene_matplotlib(
    items: Sequence[RenderItem],
    filepath: str,
    camera_dir: Vec3,
    up: Vec3,
    size: Tuple[int, int],
    bg_color: Color,
    title: Optional[str],
) -> str:
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection
    from PIL import Image

    width, height = int(size[0]), int(size[1])
    dpi = 100.0
    fig = plt.figure(figsize=(width / dpi, height / dpi), dpi=dpi, facecolor=bg_color)
    ax = fig.add_subplot(111, projection="3d", facecolor=bg_color)
    ax.set_axis_off()

    view_from_scene, _true_up, _look = _camera_basis(camera_dir, up)
    elev = math.degrees(math.asin(max(-1.0, min(1.0, view_from_scene[2]))))
    azim = math.degrees(math.atan2(view_from_scene[0], -view_from_scene[1]))
    ax.view_init(elev=elev, azim=azim)

    center, extent, min_corner, diagonal = _scene_bbox(items)
    pad = 0.18 * diagonal
    ax.set_xlim(center[0] - 0.5 * extent[0] - pad, center[0] + 0.5 * extent[0] + pad)
    ax.set_ylim(center[1] - 0.5 * extent[1] - pad, center[1] + 0.5 * extent[1] + pad)
    ax.set_zlim(center[2] - 0.5 * extent[2] - pad, center[2] + 0.5 * extent[2] + pad)
    try:
        ax.set_box_aspect(extent)
    except Exception:
        pass

    deflection = 0.18 if diagonal < 250.0 else 0.26
    for item in items:
        points, triangles, normals = _tessellate_shape(item["shape"], deflection)
        polygons = []
        facecolors = []
        alpha = 1.0 - _as_transparency(item["transparency"])
        for (i0, i1, i2), normal in zip(triangles, normals):
            polygons.append((points[i0], points[i1], points[i2]))
            shaded = _shade_face(normal, item["color"], view_from_scene)
            facecolors.append((shaded[0], shaded[1], shaded[2], alpha))
        collection = Poly3DCollection(
            polygons,
            facecolors=facecolors,
            edgecolors=(0.18, 0.20, 0.24, min(0.18, alpha)),
            linewidths=0.08,
        )
        ax.add_collection3d(collection)

    fig.tight_layout(pad=0.15)
    tmp_path = filepath + ".mpl.png"
    fig.savefig(tmp_path, dpi=dpi, facecolor=fig.get_facecolor())
    plt.close(fig)

    image = Image.open(tmp_path).convert("RGB")
    if image.size != (width, height):
        image = image.resize((width, height), Image.Resampling.LANCZOS)
    try:
        os.remove(tmp_path)
    except OSError:
        pass
    if not _image_is_nonblank(image, bg_color):
        raise RuntimeError("matplotlib fallback produced a blank image")
    return _save_rgb_image(image, filepath, title, bg_color)


def render_scene(
    items,
    filepath: str,
    camera_dir,
    up=(0, 0, 1),
    size=(1200, 900),
    bg_color=(0.96, 0.97, 0.98),
    title=None,
) -> str:
    """Render shaded CAD items to a PNG.

    ``items`` is a list of dicts ``{"shape", "color", "transparency"}``.
    ``camera_dir`` points from the scene center toward the camera.
    """
    usable = _usable_items(items)
    if not usable:
        raise ValueError("render_scene requires at least one usable shape")
    camera = _as_vec3(camera_dir, (1.0, -1.0, 0.8))
    up_vec = _as_vec3(up, _DEFAULT_UP)
    frame = (int(size[0]), int(size[1]))
    background = _as_rgb(bg_color, _DEFAULT_BG)

    coin_error = None
    if _coin_available():
        try:
            return _render_scene_coin(
                usable, filepath, camera, up_vec, frame, background, title
            )
        except Exception as exc:
            coin_error = exc

    try:
        return _render_scene_matplotlib(
            usable, filepath, camera, up_vec, frame, background, title
        )
    except Exception as mpl_exc:
        details = f"matplotlib fallback failed: {mpl_exc}"
        if coin_error is not None:
            details = f"Coin3D failed: {coin_error}; {details}"
        raise RuntimeError(details) from mpl_exc


def _sheet_entries(rendered_paths_and_labels) -> List[Tuple[str, str]]:
    entries = []
    for item in rendered_paths_and_labels or []:
        if isinstance(item, dict):
            path = item.get("path") or item.get("filepath")
            label = item.get("label") or item.get("title") or os.path.basename(str(path))
        elif isinstance(item, (list, tuple)) and len(item) >= 2:
            path, label = item[0], item[1]
        else:
            path, label = item, os.path.basename(str(item))
        if path:
            entries.append((str(path), str(label)))
    if not entries:
        raise ValueError("render_overview_sheet requires at least one rendered image")
    return entries


def render_overview_sheet(rendered_paths_and_labels, out_path: str) -> str:
    """Stitch labeled preview PNGs into a 2x2 or 2x3 contact sheet."""
    from PIL import Image, ImageDraw

    entries = _sheet_entries(rendered_paths_and_labels)
    images = []
    for path, label in entries:
        if not os.path.isfile(path):
            raise FileNotFoundError(f"missing render for contact sheet: {path}")
        images.append((Image.open(path).convert("RGB"), label))

    count = len(images)
    cols = 2
    rows = 2 if count <= 4 else 3
    cell_w, cell_h = images[0][0].size
    label_h = 54
    pad = 18
    sheet_w = pad + cols * (cell_w + pad)
    sheet_h = pad + rows * (cell_h + label_h + pad)
    sheet = Image.new("RGB", (sheet_w, sheet_h), (245, 247, 249))
    draw = ImageDraw.Draw(sheet)
    font = _load_font(26)

    for index, (image, label) in enumerate(images):
        row, col = divmod(index, cols)
        if image.size != (cell_w, cell_h):
            image = image.resize((cell_w, cell_h), Image.Resampling.LANCZOS)
        x = pad + col * (cell_w + pad)
        y = pad + row * (cell_h + label_h + pad)
        sheet.paste(image, (x, y))
        draw.rectangle((x, y, x + cell_w - 1, y + cell_h - 1), outline=(196, 202, 210))
        text_bbox = draw.textbbox((0, 0), label, font=font)
        text_w = text_bbox[2] - text_bbox[0]
        text_x = x + max(0, (cell_w - text_w) // 2)
        text_y = y + cell_h + 12
        draw.text((text_x, text_y), label, fill=(36, 42, 50), font=font)

    path = _ensure_parent_dir(out_path)
    sheet.save(path, format="PNG")
    return path


def _component_lookup(components: Optional[dict]) -> Dict[str, dict]:
    lookup = {}
    if not components:
        return lookup
    for key, value in components.items():
        lookup[str(key).strip().lower()] = value
    return lookup


def _component_dict(value) -> Optional[dict]:
    if isinstance(value, dict) and _is_usable_shape(value.get("shape")):
        return value
    if _is_usable_shape(value):
        return {"shape": value, "color": _FALLBACK_HW_COLOR, "transparency": 0}
    return None


def _find_component(lookup: Dict[str, dict], aliases: Sequence[str]) -> Optional[dict]:
    for alias in aliases:
        found = _component_dict(lookup.get(alias.lower()))
        if found is not None:
            return found
    return None


def _component_group(key: str, component: dict) -> str:
    name = str(key).strip().lower()
    category = str(component.get("category", "")).strip().lower()
    if category in {"display", "esp32", "speaker", "slider", "amp_bay", "amp", "button"}:
        if category == "amp":
            return "amp_bay"
        if category == "button":
            return name if name.startswith("btn_") else "button"
        return category
    if name.startswith("display"):
        return "display"
    if name.startswith("esp32") or name in {"mcu", "devkit"}:
        return "esp32"
    if name.startswith("speaker") or name == "spk":
        return "speaker"
    if name.startswith("btn_") or name.startswith("button_"):
        return name if name.startswith("btn_") else "button"
    if name.startswith("slider"):
        return "slider"
    if name.startswith("amp"):
        return "amp_bay"
    return name


def _iter_components(components: Optional[dict]):
    lookup = _component_lookup(components)
    for key, value in lookup.items():
        component = _component_dict(value)
        if component is None:
            continue
        yield key, component, _component_group(key, component)


def _item_from_component(component: dict, fallback_color: Color, transparency=None) -> RenderItem:
    color = _as_rgb(component.get("color"), fallback_color)
    trans = component.get("transparency", 0) if transparency is None else transparency
    return {
        "shape": component["shape"],
        "color": color,
        "transparency": int(round(_as_transparency(trans) * 100.0)),
    }


def _control_items(controls: Optional[dict]) -> List[RenderItem]:
    items = []
    if not controls:
        return items
    for key, shape in controls.items():
        if not _is_usable_shape(shape):
            continue
        name = str(key).lower()
        color = _SLIDER_COLOR if "slider" in name else _CAP_COLOR
        items.append({"shape": shape, "color": color, "transparency": 0})
    return items


def _slice_keep_positive_x(shape):
    import FreeCAD
    import Part

    bb = shape.BoundBox
    pad = 4.0
    if float(bb.XMax) <= 0.0:
        return None
    keeper = Part.makeBox(
        max(1.0, float(bb.XMax) + pad),
        float(bb.YLength) + 2.0 * pad,
        float(bb.ZLength) + 2.0 * pad,
        FreeCAD.Vector(0.0, float(bb.YMin) - pad, float(bb.ZMin) - pad),
    )
    sliced = None
    try:
        sliced = shape.common(keeper)
    except Exception:
        sliced = None
    if not _is_usable_shape(sliced):
        cutter = Part.makeBox(
            max(1.0, abs(float(bb.XMin)) + pad),
            float(bb.YLength) + 2.0 * pad,
            float(bb.ZLength) + 2.0 * pad,
            FreeCAD.Vector(float(bb.XMin) - pad, float(bb.YMin) - pad, float(bb.ZMin) - pad),
        )
        sliced = shape.cut(cutter)
    if not _is_usable_shape(sliced):
        raise RuntimeError("cutaway slice produced an empty shape")
    return sliced


def _assembled_items(shell, base_tray, controls, components) -> List[RenderItem]:
    items = [
        {"shape": shell, "color": _SHELL_COLOR, "transparency": 0},
        {"shape": base_tray, "color": _BASE_COLOR, "transparency": 0},
    ]
    items.extend(_control_items(controls))
    fallback = {
        "display": (0.08, 0.10, 0.14),
        "speaker": (0.18, 0.18, 0.20),
        "esp32": (0.12, 0.42, 0.28),
        "amp_bay": (0.18, 0.22, 0.48),
        "slider": (0.20, 0.20, 0.22),
        "button": (0.12, 0.12, 0.13),
    }
    seen = set()
    for _key, component, group in _iter_components(components):
        shape_id = id(component["shape"])
        if shape_id in seen:
            continue
        seen.add(shape_id)
        color = fallback.get(group, fallback.get("button" if group.startswith("btn_") else "", _FALLBACK_HW_COLOR))
        transparency = component.get("transparency", 0)
        items.append(_item_from_component(component, color, transparency))
    return items


def _cutaway_items(shell, base_tray, controls, components) -> List[RenderItem]:
    items = []
    sliced_shell = _slice_keep_positive_x(shell)
    sliced_base = _slice_keep_positive_x(base_tray)
    if sliced_shell is not None:
        items.append({"shape": sliced_shell, "color": _CUT_SHELL_COLOR, "transparency": 18})
    if sliced_base is not None:
        items.append({"shape": sliced_base, "color": _BASE_COLOR, "transparency": 12})
    items.extend(_control_items(controls))

    fallback = {
        "esp32": (0.12, 0.46, 0.30),
        "display": (0.10, 0.12, 0.16),
        "speaker": (0.22, 0.22, 0.24),
        "slider": (0.24, 0.24, 0.26),
        "amp_bay": (0.20, 0.24, 0.50),
        "button": (0.14, 0.14, 0.15),
    }
    seen = set()
    for _key, component, group in _iter_components(components):
        shape_id = id(component["shape"])
        if shape_id in seen:
            continue
        seen.add(shape_id)
        color = fallback.get(
            group,
            fallback["button"] if group.startswith("btn_") else _FALLBACK_HW_COLOR,
        )
        items.append(_item_from_component(component, color, 0))
    return items


def _exploded_items(shell, base_tray, controls, components) -> List[RenderItem]:
    from params import DISPLAY_NORMAL, SPEAKER_NORMAL

    items = [
        {
            "shape": _translate_shape(shell, (0.0, 0.0, 28.0)),
            "color": _SHELL_COLOR,
            "transparency": 8,
        },
        {"shape": base_tray, "color": _BASE_COLOR, "transparency": 0},
    ]
    for item in _control_items(controls):
        items.append(
            {
                "shape": _translate_shape(item["shape"], (0.0, 0.0, 48.0)),
                "color": item["color"],
                "transparency": 0,
            }
        )

    fallback = {
        "display": (0.10, 0.12, 0.16),
        "speaker": (0.22, 0.22, 0.24),
        "esp32": (0.12, 0.46, 0.30),
    }
    seen = set()
    for _key, component, group in _iter_components(components):
        shape_id = id(component["shape"])
        if shape_id in seen:
            continue
        seen.add(shape_id)
        shape = component["shape"]
        if group == "display":
            shape = _translate_shape(shape, _mul(DISPLAY_NORMAL, 16.0))
        elif group == "speaker":
            shape = _translate_shape(shape, _mul(SPEAKER_NORMAL, 18.0))
        elif group == "esp32":
            shape = _translate_shape(shape, (0.0, 0.0, 10.0))
        items.append(
            {
                "shape": shape,
                "color": _as_rgb(component.get("color"), fallback.get(group, _FALLBACK_HW_COLOR)),
                "transparency": int(round(_as_transparency(component.get("transparency", 0)) * 100.0)),
            }
        )
    return items


def render_all_views(shell, base_tray, controls, components, output_dir) -> Dict[str, str]:
    """Write the four assembly previews and a labeled 2x2 contact sheet."""
    os.makedirs(output_dir, exist_ok=True)
    assembled = _assembled_items(shell, base_tray, controls, components)
    cutaway = _cutaway_items(shell, base_tray, controls, components)
    exploded = _exploded_items(shell, base_tray, controls, components)

    views = [
        (
            "preview_iso_front.png",
            assembled,
            (1.05, -1.20, 0.82),
            "Front-right isometric",
            "Iso Front",
        ),
        (
            "preview_iso_rear.png",
            assembled,
            (-1.05, 1.20, 0.82),
            "Rear-left isometric",
            "Iso Rear",
        ),
        (
            "preview_cutaway_side.png",
            cutaway,
            (-1.48, 0.06, 0.42),
            "Mid-plane cutaway",
            "Cutaway Side",
        ),
        (
            "preview_exploded.png",
            exploded,
            (1.05, -1.10, 0.92),
            "Exploded assembly",
            "Exploded",
        ),
    ]

    written = {}
    sheet_entries = []
    for filename, items, camera_dir, title, label in views:
        path = os.path.join(output_dir, filename)
        render_scene(items, path, camera_dir=camera_dir, title=title)
        written[filename] = path
        sheet_entries.append((path, label))

    sheet_path = os.path.join(output_dir, "preview_sheet.png")
    render_overview_sheet(sheet_entries, sheet_path)
    written["preview_sheet.png"] = sheet_path
    return written


def _run_standalone_test() -> None:
    import FreeCAD
    import Part
    from PIL import Image

    work = tempfile.mkdtemp(prefix="evapulse_render_")
    paths = []
    try:
        box = Part.makeBox(28.0, 18.0, 12.0)
        cyl = Part.makeCylinder(6.0, 22.0)
        cyl.translate(FreeCAD.Vector(14.0, 9.0, 0.0))
        items = [
            {"shape": box, "color": (0.72, 0.76, 0.82), "transparency": 0},
            {"shape": cyl, "color": (0.20, 0.48, 0.78), "transparency": 35},
        ]
        scene_path = os.path.join(work, "scene.png")
        render_scene(
            items,
            scene_path,
            camera_dir=(1.0, -1.1, 0.8),
            up=(0, 0, 1),
            size=(640, 480),
            title="Renderer self-test",
        )
        paths.append(scene_path)
        image = Image.open(scene_path)
        if image.size != (640, 480):
            raise AssertionError(f"unexpected scene size {image.size}")
        if not _image_is_nonblank(image, _DEFAULT_BG):
            raise AssertionError("scene render is blank")

        labels = []
        cameras = [
            ((1.0, -1.1, 0.8), "Front"),
            ((-1.0, 1.1, 0.8), "Rear"),
            ((1.2, -0.2, 0.4), "Side"),
            ((0.9, -1.0, 1.0), "High"),
        ]
        for index, (camera, label) in enumerate(cameras, start=1):
            path = os.path.join(work, f"view_{index}.png")
            render_scene(items, path, camera_dir=camera, size=(320, 240), title=label)
            view = Image.open(path)
            if view.size != (320, 240):
                raise AssertionError(f"unexpected view size {view.size}")
            if not _image_is_nonblank(view, _DEFAULT_BG):
                raise AssertionError(f"{label} render is blank")
            paths.append(path)
            labels.append((path, label))

        sheet_path = os.path.join(work, "sheet.png")
        render_overview_sheet(labels, sheet_path)
        paths.append(sheet_path)
        sheet = Image.open(sheet_path)
        if sheet.size[0] < 640 or sheet.size[1] < 480:
            raise AssertionError(f"contact sheet too small: {sheet.size}")
        if not _image_is_nonblank(sheet, (245 / 255.0, 247 / 255.0, 249 / 255.0)):
            raise AssertionError("contact sheet is blank")
        print("PASS  render_views standalone test")
        print(f"  scene : {scene_path} {Image.open(scene_path).size}")
        print(f"  sheet : {sheet_path} {sheet.size}")
    finally:
        for path in paths:
            try:
                os.remove(path)
            except OSError:
                pass
        try:
            os.rmdir(work)
        except OSError:
            pass


if __name__ == "__main__":
    _run_standalone_test()
