"""Bends the fill of an opening on a curved wall along the wall's circle (the job's opening "curve")."""
import math

# The arc rule of core (Geometry.h, arcSegmentCount), so the cuts across a fill fall where the wall's hole has its
# corners.
ARC_MAX_SEGMENT_ANGLE = 0.130899693899574718
ARC_MAX_DEVIATION = 0.005
ARC_MIN_SEGMENTS = 2
ARC_MAX_SEGMENTS = 256
CUT_DISTANCE = 1e-6


# Returns how many segments core cuts an arc of a radius and a sweep in radians into.
def arc_segment_count(radius, sweep):
    angle = abs(sweep)
    if not math.isfinite(radius) or radius <= 0.0 or not math.isfinite(angle) or angle <= 0.0:
        return ARC_MIN_SEGMENTS
    needed = math.ceil(angle / ARC_MAX_SEGMENT_ANGLE - 1e-9)
    ratio = ARC_MAX_DEVIATION / radius
    if ratio < 2.0:
        half = math.acos(1.0 - ratio)
        if half <= 0.0:
            return ARC_MAX_SEGMENTS
        needed = max(needed, math.ceil(angle / (2.0 * half) - 1e-9))
    if not needed < ARC_MAX_SEGMENTS:
        return ARC_MAX_SEGMENTS
    count = max(ARC_MIN_SEGMENTS, int(needed))
    while count < ARC_MAX_SEGMENTS and radius * (1.0 - math.cos(angle / count / 2.0)) > ARC_MAX_DEVIATION * (1.0 + 1e-12):
        count += 1
    return count


# Returns the circle of an opening as (centre x, centre y, radius), or None when its wall is straight.
def circle_of(opening):
    curve = opening.get("curve")
    if not curve:
        return None
    radius = float(curve["radius"])
    if not radius > 0.0:
        return None
    return float(curve["centre"][0]), float(curve["centre"][1]), radius


# Returns a function bend(x, y) that takes a world point placed in the opening's flat box (the plane touching the
# wall at its centre) to where it lies when that plane is wrapped round the wall's circle: u along the plane
# becomes the same length along the wall's centre line, w across it the same distance out from that circle.
def bender(opening):
    circle = circle_of(opening)
    if circle is None:
        return None
    ox, oy, radius = circle
    cx, cy = opening["centre"]
    tx, ty = opening["tangent"]
    rx, ry = opening["right"]
    dx, dy = cx - ox, cy - oy
    at = math.hypot(dx, dy)
    if at <= 0.0:
        return None
    start = math.atan2(dy, dx)
    turn = 1.0 if dx * ty - dy * tx > 0.0 else -1.0
    outward = 1.0 if rx * dx + ry * dy > 0.0 else -1.0

    def bend(x, y):
        px, py = x - cx, y - cy
        u = px * tx + py * ty
        w = px * rx + py * ry
        angle = start + turn * u / radius
        reach = at + outward * w
        return ox + reach * math.cos(angle), oy + reach * math.sin(angle)

    return bend


# Returns the u values across the opening's box where a fill is cut before it is bent: the places the wall's
# hole has its corners, carried on at the same spacing over the whole span from low to high.
def cut_positions(opening, low, high):
    circle = circle_of(opening)
    if circle is None or not high > low:
        return []
    radius = circle[2]
    width = float(opening["width"])
    if not width > 0.0:
        return []
    count = arc_segment_count(radius, width / radius)
    step = width / count
    first = math.floor((low + width / 2.0) / step) - 1
    last = math.ceil((high + width / 2.0) / step) + 1
    out = []
    for k in range(first, last + 1):
        u = -width / 2.0 + k * step
        if low + CUT_DISTANCE < u < high - CUT_DISTANCE:
            out.append(u)
    return out


# Returns a world point of the opening's flat box moved onto the wall's curve. Points of an opening on a straight
# wall come back as they are.
def bend_point(opening, point):
    bend = bender(opening)
    if bend is None:
        return point
    x, y = bend(point[0], point[1])
    return (x, y, point[2])


# Cuts a fill's mesh across at the cut positions and bends every vertex onto the wall's curve. Does nothing for an
# opening on a straight wall.
def bend_mesh(bm, opening):
    bend = bender(opening)
    if bend is None or not bm.verts:
        return
    import bmesh

    cx, cy = opening["centre"]
    tx, ty = opening["tangent"]
    us = [(v.co.x - cx) * tx + (v.co.y - cy) * ty for v in bm.verts]
    for u in cut_positions(opening, min(us), max(us)):
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        bmesh.ops.bisect_plane(bm, geom=geom, dist=CUT_DISTANCE, plane_co=(cx + tx * u, cy + ty * u, 0.0),
                               plane_no=(tx, ty, 0.0))
    for vert in bm.verts:
        x, y = bend(vert.co.x, vert.co.y)
        vert.co.x = x
        vert.co.y = y
