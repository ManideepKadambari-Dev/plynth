import numpy as np

from . import Step
from . import hidden_faces as shell
from ..registry import EXPORT_STEPS

ORDER = 23.5
PART_KINDS = ("item", "dressing")
TOUCH = 0.001
OPPOSED = -0.999
AREA_LEFT = 1e-8
MAX_PIECES = 2000
CHUNK = 2000


# Returns, for each vertex, the number of the vertex at the same place (to a tenth of a millimetre), so a mesh
# split along UV seams counts as one closed surface.
def weld(vertices):
    keys = np.round(vertices * 1e4).astype(np.int64)
    _, inverse = np.unique(keys, axis=0, return_inverse=True)
    return inverse.reshape(-1)


# Returns, for each polygon, whether it is in a closed, consistently turned surface whose normals point out (the
# volume is positive), judged on welded corners. Only then does the direction of a face say which side is the
# inside of the object.
def outward_polygons(part):
    vertices = np.asarray(part["vertices"], dtype=np.float64)
    welded = weld(vertices)
    loops = welded[np.asarray(part["loop_vertices"], dtype=np.int64)]
    starts = np.asarray(part["starts"], dtype=np.int64)
    totals = np.asarray(part["totals"], dtype=np.int64)
    if not len(starts):
        return np.zeros(0, dtype=bool)
    islands, closed = shell.polygon_islands(loops, starts, totals, int(welded.max()) + 1)
    following = np.roll(loops, -1)
    following[starts + totals - 1] = loops[starts]
    directed = loops.astype(np.int64) * (int(welded.max()) + 1) + following
    reverse = following.astype(np.int64) * (int(welded.max()) + 1) + loops
    once = len(np.unique(directed)) == len(directed)
    paired = np.isin(reverse, directed)
    loop_island = np.repeat(islands, totals)
    turned = np.ones(int(islands.max()) + 1, dtype=bool)
    if not once:
        turned[:] = False
    turned[np.unique(loop_island[~paired])] = False
    tris = np.asarray(part["tris"], dtype=np.int64)
    tri_poly = np.asarray(part["tri_poly"], dtype=np.int64)
    corners = vertices[tris]
    volume = np.einsum("ti,ti->t", corners[:, 0], np.cross(corners[:, 1], corners[:, 2])) / 6.0
    total = np.bincount(islands[tri_poly], weights=volume, minlength=int(islands.max()) + 1)
    good = turned & (total > 1e-12)
    return closed & good[islands]


# Splits a convex polygon (list of 2D points, counter clockwise) by the line through a and b: returns the part
# on the right of the line (outside a counter clockwise triangle's edge) and the part on the left.
def split_polygon(polygon, a, b):
    outside, inside = [], []
    direction = b - a
    side = [direction[0] * (p[1] - a[1]) - direction[1] * (p[0] - a[0]) for p in polygon]
    for index, point in enumerate(polygon):
        other = polygon[(index + 1) % len(polygon)]
        here, there = side[index], side[(index + 1) % len(polygon)]
        (inside if here >= 0 else outside).append(point)
        if (here > 0 > there) or (here < 0 < there):
            cut = point + (other - point) * (here / (here - there))
            outside.append(cut)
            inside.append(cut)
    return outside, inside


# Returns the area of a convex polygon.
def polygon_area(polygon):
    if len(polygon) < 3:
        return 0.0
    points = np.array(polygon)
    x, y = points[:, 0], points[:, 1]
    return 0.5 * abs(float(np.dot(x, np.roll(y, -1)) - np.dot(y, np.roll(x, -1))))


# Says whether the triangle (3,2) lies inside the union of the covering triangles (K,3,2), by cutting each
# covering triangle out of what is left of it; true when less than AREA_LEFT square metres remain.
def covered_exactly(triangle, covers):
    pieces = [list(triangle)]
    for cover in covers:
        a, b, c = cover
        if (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) < 0:
            b, c = c, b
        edges = ((a, b), (b, c), (c, a))
        remaining = []
        for piece in pieces:
            rest = piece
            for start, end in edges:
                if len(rest) < 3:
                    break
                outside, rest = split_polygon(rest, start, end)
                if len(outside) >= 3 and polygon_area(outside) > 1e-14:
                    remaining.append(outside)
        pieces = remaining
        if len(pieces) > MAX_PIECES:
            return False
        if not pieces:
            return True
    return sum(polygon_area(piece) for piece in pieces) < AREA_LEFT


# Returns the unit normals of triangles (T,3,3) from the order of their corners.
def triangle_normals(tris):
    normals = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    lengths = np.linalg.norm(normals, axis=1)
    return normals / np.where(lengths > 1e-18, lengths, 1.0)[:, None], lengths > 1e-18


# Returns, for each triangle of an item (T,3,3), the numbers of the shell triangles (S,3,3) that lie against it:
# turned to face it, with every corner from TOUCH metres behind to TOUCH metres in front of its plane.
def touching(item_tris, item_normals, shell_tris, shell_normals):
    found = []
    for first in range(0, len(item_tris), CHUNK):
        part = slice(first, first + CHUNK)
        facing = item_normals[part] @ shell_normals.T <= OPPOSED
        offsets = shell_tris[None, :, :, :] - item_tris[part, None, 0:1, :]
        distance = np.einsum("tsci,ti->tsc", offsets, item_normals[part])
        near = ((distance <= TOUCH) & (distance >= -TOUCH)).all(axis=2) & facing
        found.extend(np.flatnonzero(row).tolist() for row in near)
    return found


# Returns the 2D coordinates of points (N,3) on the plane of a normal.
def flatten(points, normal):
    axis = np.cross(normal, [0.0, 0.0, 1.0])
    if np.linalg.norm(axis) < 1e-6:
        axis = np.array([1.0, 0.0, 0.0])
    axis = axis / np.linalg.norm(axis)
    other = np.cross(normal, axis)
    return np.stack([points @ axis, points @ other], axis=-1)


# Returns the polygons of a part that are hidden: faces of a closed object turned outward, every triangle of which
# lies completely against an opaque face of the building that faces it, within TOUCH metres. Each triangle is
# cut out of the union of the touching building triangles exactly, so a face partly over a hole stays.
def hidden_polygons(part, shell_tris, shell_normals):
    count = len(part["starts"])
    hidden = np.zeros(count, dtype=bool)
    candidates = outward_polygons(part) & np.asarray(part["eligible"], dtype=bool)
    if not candidates.any() or not len(shell_tris):
        return hidden
    vertices = np.asarray(part["vertices"], dtype=np.float64)
    tris = vertices[np.asarray(part["tris"], dtype=np.int64)].reshape(-1, 3, 3)
    tri_poly = np.asarray(part["tri_poly"], dtype=np.int64)
    low, high = tris.reshape(-1, 3).min(axis=0) - TOUCH, tris.reshape(-1, 3).max(axis=0) + TOUCH
    near = np.flatnonzero((shell_tris.max(axis=1) >= low).all(axis=1) & (shell_tris.min(axis=1) <= high).all(axis=1))
    if not len(near):
        return hidden
    local, local_normals = shell_tris[near], shell_normals[near]
    normals, usable = triangle_normals(tris)
    use = candidates[tri_poly] & usable
    ok = candidates.copy()
    ok[np.unique(tri_poly[~usable])] = False
    chosen = np.flatnonzero(use)
    against = touching(tris[chosen], normals[chosen], local, local_normals)
    for position, number in enumerate(chosen.tolist()):
        polygon = tri_poly[number]
        if not ok[polygon]:
            continue
        covers = against[position]
        if not covers:
            ok[polygon] = False
            continue
        flat = flatten(np.vstack([tris[number], local[covers].reshape(-1, 3)]), normals[number])
        triangle = flat[:3]
        covering = flat[3:].reshape(-1, 3, 2)
        if not covered_exactly(triangle, covering):
            ok[polygon] = False
    hidden[:] = ok & candidates
    return hidden


# Takes out of items and set dressing the faces that are completely against the building: the underside of a
# piece of furniture on a floor, the back of a thing on a wall. Judged on the building as it is after the hidden
# face step. Needs a closed object with its normals out, so no face of an open model is ever touched. An object
# that would lose every face is left as it is. Adds to ctx.state["hidden_faces_removed"] and "hidden_triangles_removed".
def run(ctx):
    shaping = ctx.params.get("shaping") or {}
    if not shaping.get("remove_hidden_faces"):
        return
    names = set(shaping.get("translucent_slots") or [])
    objects = sorted((o for o in ctx.state["meshes"] if o.get("plynth_kind") in PART_KINDS), key=lambda o: o.name)
    shells = [o for o in ctx.state["meshes"] if o.get("plynth_kind") in shell.KINDS and not o.get("plynth_asset")]
    if not objects or not shells:
        return
    world = shell.build_world([shell.read_part(o, names) for o in shells])
    if not len(world):
        return
    for obj in objects:
        part = shell.read_part(obj, names)
        doomed = np.flatnonzero(hidden_polygons(part, world.tris, triangle_normals(world.tris)[0]))
        if len(doomed) and len(doomed) < len(obj.data.polygons):
            totals = np.asarray(part["totals"])[doomed]
            shell.remove_polygons(obj, [int(p) for p in doomed])
            ctx.state["hidden_faces_removed"] = ctx.state.get("hidden_faces_removed", 0) + len(doomed)
            ctx.state["hidden_triangles_removed"] = ctx.state.get("hidden_triangles_removed", 0) + int(
                (totals - 2).sum())


EXPORT_STEPS.register("hidden_part_faces", Step(ORDER, "Removing hidden faces of items", run))
