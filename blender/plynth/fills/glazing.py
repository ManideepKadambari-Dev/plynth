import math

import bmesh

from . import common
from .. import meshes

EPSILON = 1e-6
PARALLEL = 0.05
FACES = (((0, 0, 0), (0, 1, 0), (0, 1, 1), (0, 0, 1)), ((1, 0, 0), (1, 0, 1), (1, 1, 1), (1, 1, 0)),
         ((0, 0, 0), (0, 0, 1), (1, 0, 1), (1, 0, 0)), ((0, 1, 0), (1, 1, 0), (1, 1, 1), (0, 1, 1)),
         ((0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)), ((0, 0, 1), (0, 1, 1), (1, 1, 1), (1, 0, 1)))


# Returns the box around a list of (u, v) points as (u0, u1, v0, v1).
def bounds(points):
    us = [p[0] for p in points]
    vs = [p[1] for p in points]
    return min(us), max(us), min(vs), max(vs)


# Says whether an outline is a plain rectangle: every point lies on the edge of its box and it covers the box.
def is_box(points):
    if len(points) < 4:
        return False
    u0, u1, v0, v1 = bounds(points)
    if u1 - u0 <= EPSILON or v1 - v0 <= EPSILON:
        return False
    for u, v in points:
        on_u = abs(u - u0) <= EPSILON or abs(u - u1) <= EPSILON
        on_v = abs(v - v0) <= EPSILON or abs(v - v1) <= EPSILON
        if not (on_u or on_v):
            return False
    box = (u1 - u0) * (v1 - v0)
    return abs(abs(meshes.polygon_area([tuple(p) for p in points])) - box) <= EPSILON * max(1.0, box)


# Adds a closed six sided block in the opening box from u0 to u1, v0 to v1 and w0 to w1. start and end are None
# for a square end, or a function giving u from w for an end cut on a slant, as at a glass corner. Returns the
# faces, or an empty list when the block would have no size.
def add_block(bm, place, u0, u1, v0, v1, w0, w1, slot, start=None, end=None):
    ends = {}
    for w in (w0, w1):
        a = start(w) if start else u0
        b = end(w) if end else u1
        if b - a <= EPSILON:
            return []
        ends[w] = (a, b)
    if v1 - v0 <= EPSILON or w1 - w0 <= EPSILON:
        return []
    verts = {}
    for s in (0, 1):
        for i, v in enumerate((v0, v1)):
            for j, w in enumerate((w0, w1)):
                verts[(s, i, j)] = bm.verts.new(place(ends[w][s], v, w))
    faces = [bm.faces.new([verts[key] for key in face]) for face in FACES]
    bmesh.ops.recalc_face_normals(bm, faces=faces)
    layer = meshes.uv_layer(bm)
    along = meshes.frame_along(place)
    for face in faces:
        face.material_index = slot
        face.normal_update()
        meshes.project_face(face, layer, along)
    return faces


# Returns the centre lines of count - 1 bars that split the span from a to b into count equal parts.
def divisions(a, b, count):
    return [a + (b - a) * k / count for k in range(1, count)]


# Returns how many parts a span of glass is split into so no part is wider than the most.
def part_count(span, most):
    if span <= most + EPSILON:
        return 1
    return int(math.ceil(span / most - EPSILON))


# Returns the smallest and largest v of the polygon along the vertical line at u, or None.
def vertical_span(points, u):
    swapped = [(v, w) for w, v in points]
    return common.span_at(swapped, u)


# Cuts a polygon to the part between u = a and u = b. Returns the points, or an empty list.
def clip_strip(points, a, b):
    def keep(points, inside, cross):
        out = []
        for i, p in enumerate(points):
            q = points[(i + 1) % len(points)]
            if inside(p):
                out.append(p)
            if inside(p) != inside(q):
                out.append(cross(p, q))
        return out

    def at(p, q, u):
        t = (u - p[0]) / (q[0] - p[0])
        return (u, p[1] + (q[1] - p[1]) * t)

    cut = keep(list(points), lambda p: p[0] >= a, lambda p, q: at(p, q, a))
    if cut:
        cut = keep(cut, lambda p: p[0] <= b, lambda p, q: at(p, q, b))
    unique = []
    for p in cut:
        if not unique or abs(p[0] - unique[-1][0]) > EPSILON or abs(p[1] - unique[-1][1]) > EPSILON:
            unique.append(p)
    if len(unique) > 1 and all(abs(a - b) <= EPSILON for a, b in zip(unique[0], unique[-1])):
        unique.pop()
    if len(unique) < 3 or abs(meshes.polygon_area(unique)) <= EPSILON:
        return []
    return unique


# Makes a framed window of any shape with fixed glass: the frame band between the outline and the inner outline,
# vertical mullions so no pane is wider than most, and one glass pane between each pair of mullions.
def add_mullioned(bm, place, outline, inner, frame_slot, glass_slot, sizes):
    ring, holes = common.frame_band(outline, inner)
    half = sizes["frame_depth"] / 2.0
    meshes.add_prism_uv(bm, ring, holes, -half, half, place, frame_slot)
    a, b, _, _ = bounds(inner)
    lines = divisions(a, b, part_count(b - a, sizes["most"]))
    bar = sizes["mullion_width"] / 2.0
    depth = sizes["mullion_depth"] / 2.0
    for u in lines:
        span = vertical_span(inner, u)
        if span is not None:
            add_block(bm, place, u - bar, u + bar, span[0], span[1], -depth, depth, frame_slot)
    edges = [a] + lines + [b]
    glass = sizes["glass"] / 2.0
    for k in range(len(edges) - 1):
        left = edges[k] + (bar if k > 0 else 0.0)
        right = edges[k + 1] - (bar if k + 1 < len(edges) - 1 else 0.0)
        pane = clip_strip(inner, left, right)
        if pane:
            meshes.add_prism_uv(bm, pane, [], -glass, glass, place, glass_slot)


# Returns the joint functions of the start and end jambs of an opening from its "corner" field, each None where
# the jamb keeps its post. A joint gives the u where the pane and the frame's top and bottom end, from w: the
# corner point's u on the wall's centre line, slanted along the line halfway between the two walls when the
# other opening of the pair is on the floor, so the two panes meet glass to glass. Without it the end is square.
def corner_ends(floor, opening):
    corner = opening.get("corner") or {}
    others = {other.get("id"): other for other in floor.get("openings", [])}
    return tuple(joint(opening, corner.get(side), others.get((corner.get(side) or {}).get("opening")), sign)
                 for side, sign in (("start", -1.0), ("end", 1.0)))


# Returns the joint function of one corner jamb, or None when there is no corner there. sign is 1 for the end
# jamb and -1 for the start jamb.
def joint(opening, corner, other, sign):
    if not corner:
        return None
    u = corner["u"]
    if other is None or other is opening:
        return lambda w: u
    ta, tb = opening["tangent"], other["tangent"]
    if abs(ta[0] * tb[1] - ta[1] * tb[0]) < PARALLEL:
        return lambda w: u
    cx = opening["centre"][0] + ta[0] * u
    cy = opening["centre"][1] + ta[1] * u
    along_b = (cx - other["centre"][0]) * tb[0] + (cy - other["centre"][1]) * tb[1]
    sign_b = 1.0 if along_b > 0.0 else -1.0
    nx = sign * ta[0] - sign_b * tb[0]
    ny = sign * ta[1] - sign_b * tb[1]
    along = ta[0] * nx + ta[1] * ny
    if abs(along) <= EPSILON:
        return lambda w: u
    ra = opening["right"]
    slope = (ra[0] * nx + ra[1] * ny) / along
    return lambda w: u - w * slope
