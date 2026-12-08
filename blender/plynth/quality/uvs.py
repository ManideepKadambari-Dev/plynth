import numpy as np

from . import QualityCheck, finding, result
from ._common import base_color_source, plan_id, polygon_areas
from ..registry import QUALITY_CHECKS

ORDER = 60
EMPTY_UV_AREA = 1e-10
MIN_FACE_AREA = 1e-8
RESOLUTION = 256
PIXEL_BUDGET = 2000000


# Says whether the mesh has a material fed by an image.
def is_textured(mesh):
    for material in mesh.materials:
        if material is not None and base_color_source(material)[0] in ("image", "empty"):
            return True
    return False


# Returns the UV triangles of a mesh as an array of shape (triangles, 3, 2), or None without a UV map.
def uv_triangles(mesh):
    layer = mesh.uv_layers.active or (mesh.uv_layers[0] if len(mesh.uv_layers) else None)
    if layer is None:
        return None
    mesh.calc_loop_triangles()
    count = len(mesh.loop_triangles)
    if count == 0:
        return None
    loops = np.empty(count * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("loops", loops)
    uv = np.empty(len(mesh.loops) * 2, dtype=np.float64)
    layer.uv.foreach_get("vector", uv)
    return uv.reshape(-1, 2)[loops.reshape(-1, 3)]


# Says whether two UV triangles cover the same spot. Each triangle is tested at the centre of the pixels of a
# grid over the 0 to 1 square, and a pixel on a shared edge counts for neither, so triangles that only touch
# are not reported. The triangles with a window of the same size are worked out together, with the same
# arithmetic for every pixel as one at a time, and the answer is true as soon as one pixel is covered twice.
def has_overlap(triangles):
    triangles = np.asarray(triangles, dtype=np.float64).reshape(-1, 3, 2)
    if len(triangles) < 2:
        return False
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    low = np.floor(np.minimum(np.minimum(a, b), c) * RESOLUTION - 0.5).astype(int)
    high = np.ceil(np.maximum(np.maximum(a, b), c) * RESOLUTION - 0.5).astype(int)
    low = np.maximum(low, 0)
    high = np.minimum(high, RESOLUTION - 1)
    det = (b[:, 1] - c[:, 1]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 1] - c[:, 1])
    usable = (high[:, 0] >= low[:, 0]) & (high[:, 1] >= low[:, 1]) & ~(np.abs(det) < 1e-14)
    chosen = np.flatnonzero(usable)
    if len(chosen) < 2:
        return False
    width = high[chosen, 0] - low[chosen, 0] + 1
    height = high[chosen, 1] - low[chosen, 1] + 1
    shape_key = width * (RESOLUTION + 1) + height
    order = np.argsort(shape_key, kind="stable")
    chosen, shape_key = chosen[order], shape_key[order]
    starts = np.flatnonzero(np.concatenate(([True], shape_key[1:] != shape_key[:-1], [True])))
    grid = np.zeros(RESOLUTION * RESOLUTION, dtype=np.int64)
    for first, last in zip(starts[:-1], starts[1:]):
        members = chosen[first:last]
        nx, ny = int(shape_key[first] // (RESOLUTION + 1)), int(shape_key[first] % (RESOLUTION + 1))
        step = max(1, PIXEL_BUDGET // (nx * ny))
        for begin in range(0, len(members), step):
            part = members[begin:begin + step]
            xs = (low[part, 0][:, None] + np.arange(nx)[None, :] + 0.5) / RESOLUTION
            ys = (low[part, 1][:, None] + np.arange(ny)[None, :] + 0.5) / RESOLUTION
            px = xs[:, None, :]
            py = ys[:, :, None]
            a0, a1 = a[part, 0][:, None, None], a[part, 1][:, None, None]
            b0, b1 = b[part, 0][:, None, None], b[part, 1][:, None, None]
            c0, c1 = c[part, 0][:, None, None], c[part, 1][:, None, None]
            d = det[part][:, None, None]
            w1 = ((b1 - c1) * (px - c0) + (c0 - b0) * (py - c1)) / d
            w2 = ((c1 - a1) * (px - c0) + (a0 - c0) * (py - c1)) / d
            w3 = 1.0 - w1 - w2
            inside = (w1 > 1e-9) & (w2 > 1e-9) & (w3 > 1e-9)
            if not inside.any():
                continue
            rows = low[part, 1][:, None, None] + np.arange(ny)[None, :, None]
            columns = low[part, 0][:, None, None] + np.arange(nx)[None, None, :]
            flat = (rows * RESOLUTION + columns) + np.zeros(inside.shape, dtype=np.int64)
            grid += np.bincount(flat[inside], minlength=RESOLUTION * RESOLUTION)
            if (grid >= 2).any():
                return True
    return False


# Returns the names of the objects the findings are about, once each, in name order, joined for a sentence.
def named(findings):
    return ", ".join(sorted({f["object"] for f in findings if f["object"]}))


# Fails for any mesh with faces and no UV map, a textured one or not, since the export gives every mesh a map
# first and an engine needs one to bake light or show a texture. Warns for faces whose UVs have no area and for
# furniture whose UVs overlap. Building surfaces tile on purpose, so they are not checked for overlap. The
# message names every object.
def run(ctx):
    failures = []
    warnings = []
    for obj in ctx.state["meshes"]:
        mesh = obj.data
        if len(mesh.uv_layers) == 0:
            if len(mesh.polygons):
                why = "has textures but no UV map" if is_textured(mesh) else "has no UV map"
                failures.append(finding("%s %s." % (obj.name, why), obj.name, plan_id(obj)))
            continue
        areas = polygon_areas(mesh)
        if areas is not None:
            empty = int(np.count_nonzero((areas[0] < EMPTY_UV_AREA) & (areas[1] > MIN_FACE_AREA)))
            if empty:
                warnings.append(finding("%s has %d face%s whose UVs have no area." % (
                    obj.name, empty, "" if empty == 1 else "s"), obj.name, plan_id(obj)))
        if "item" in (obj.get("plynth_kind"), obj.get("plynth_instance_kind")):
            triangles = uv_triangles(mesh)
            if triangles is not None and has_overlap(triangles):
                warnings.append(finding("%s has UVs that overlap, so a baked map would share space." % obj.name,
                                        obj.name, plan_id(obj)))
    if failures:
        return result("fail", "%d mesh%s no UVs: %s." % (len(failures), " has" if len(failures) == 1 else "es have",
                                                         named(failures)), failures + warnings)
    if warnings:
        return result("warning", "Some UVs are empty or overlap: %s." % named(warnings), warnings)
    return result("pass", "Every mesh has usable UVs.")


QUALITY_CHECKS.register("uvs", QualityCheck(ORDER, "scene", "UVs", run))
