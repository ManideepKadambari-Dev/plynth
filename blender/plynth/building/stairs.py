import math

import bmesh

from . import Step, count, report, slot_name
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 40
MIN_AREA = 1e-9
SAME_HEIGHT = 1e-6
FLAT_TOLERANCE = 1e-4


# Builds every stair of every floor: one object per stair, each step a closed prism from its outline, or a
# sloped solid when the step has a sloped top. A stair built from a catalog asset is left to the stair_assets step.
def run(ctx):
    for floor in ctx.params["floors"]:
        for stair in floor["stairs"]:
            if stair.get("asset"):
                continue
            try:
                make_stair(ctx, floor, stair)
            except Exception as error:
                report(ctx, "stair_failed", "error", "Stair %s could not be built: %s" % (stair["id"], error),
                       floor["id"], stair["id"])


# Builds the object of one stair. Steps with a bad outline or no height stop the whole stair.
def make_stair(ctx, floor, stair):
    name = slot_name(ctx, stair["slot"])
    bm = bmesh.new()
    try:
        uv = meshes.uv_layer(bm)
        made = []
        for step in stair["steps"]:
            outline = [(float(p[0]), float(p[1])) for p in step["outline"]]
            if len(outline) < 3 or not all(math.isfinite(c) for p in outline for c in p):
                raise ValueError("a step has a bad outline")
            area = meshes.polygon_area(outline)
            if abs(area) < MIN_AREA:
                raise ValueError("a step has no area")
            if "sloped_top" in step:
                faces = add_sloped(bm, outline, float(step["bottom"]), step["sloped_top"], area < 0)
            else:
                if step["top"] <= step["bottom"]:
                    raise ValueError("a step has no height")
                if area < 0:
                    outline = outline[::-1]
                faces = [face for face, _, _ in meshes.add_prism(bm, [outline], step["bottom"], step["top"])]
            for face in faces:
                face.material_index = 0
                made.append(face)
        bm.normal_update()
        for face in made:
            meshes.project_face(face, uv)
        collection = ctx.state["collections"][floor["id"]]
        obj = meshes.make_object("%s_%s_Stair" % (floor["id"], stair["id"]), bm, collection, stair["id"], "stair")
    except Exception:
        bm.free()
        raise
    meshes.add_slots(obj, [name])
    count(ctx, "stairs", floor=floor["id"])


# Adds one sloped solid and returns its faces: the outline at the bottom, each point raised to its own top height,
# one flat top face through them. A point whose top is the bottom is shared, so the sides there become triangles
# and a side with both ends on the bottom is left out. reverse turns a clockwise outline and its heights round.
def add_sloped(bm, outline, bottom, heights, reverse):
    heights = [float(h) for h in heights]
    if len(heights) != len(outline) or not all(math.isfinite(h) for h in heights):
        raise ValueError("a ramp step has bad top heights")
    if any(h < bottom - SAME_HEIGHT for h in heights):
        raise ValueError("a ramp step dips below its bottom")
    if max(heights) - bottom <= SAME_HEIGHT:
        raise ValueError("a step has no height")
    if reverse:
        outline = outline[::-1]
        heights = heights[::-1]
    if not top_is_flat(outline, heights):
        raise ValueError("a ramp step has a top that is not flat")
    low = [bm.verts.new((p[0], p[1], bottom)) for p in outline]
    high = [low[i] if h - bottom <= SAME_HEIGHT else bm.verts.new((p[0], p[1], h))
            for i, (p, h) in enumerate(zip(outline, heights))]
    faces = [bm.faces.new(high)]
    for a, b, c in meshes.triangulate(outline, []):
        faces.append(bm.faces.new([low[a], low[c], low[b]]))
    total = len(outline)
    for i in range(total):
        j = (i + 1) % total
        ring = []
        for vert in (low[i], low[j], high[j], high[i]):
            if not ring or ring[-1] is not vert:
                ring.append(vert)
        if len(ring) > 1 and ring[-1] is ring[0]:
            ring.pop()
        if len(ring) >= 3:
            faces.append(bm.faces.new(ring))
    return faces


# Tells whether the top points of a sloped step lie on one plane: the plane through the point heights fitted
# over the outline, which every point must meet within FLAT_TOLERANCE.
def top_is_flat(outline, heights):
    n = len(outline)
    cx = sum(p[0] for p in outline) / n
    cy = sum(p[1] for p in outline) / n
    cz = sum(heights) / n
    sxx = sum((p[0] - cx) ** 2 for p in outline)
    syy = sum((p[1] - cy) ** 2 for p in outline)
    sxy = sum((p[0] - cx) * (p[1] - cy) for p in outline)
    sxz = sum((p[0] - cx) * (h - cz) for p, h in zip(outline, heights))
    syz = sum((p[1] - cy) * (h - cz) for p, h in zip(outline, heights))
    det = sxx * syy - sxy * sxy
    if abs(det) < 1e-18:
        return False
    gx = (sxz * syy - syz * sxy) / det
    gy = (syz * sxx - sxz * sxy) / det
    return all(abs(cz + gx * (p[0] - cx) + gy * (p[1] - cy) - h) <= FLAT_TOLERANCE for p, h in zip(outline, heights))


BUILD_STEPS.register("stairs", Step(ORDER, "Building stairs", run))
