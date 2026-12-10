import math

from . import ShellKind, ShellSolid
from ._frame import TAU, mean_radius, radius_at
from ...registry import SHELL_TYPES

SMALL_RADIUS = 3.0
KEY = 1e6


# The height of the outer surface as a fraction of the rise: the sphere's, which the flat faces follow at their points.
def profile(t):
    return math.sqrt(max(0.0, 1.0 - t * t))


# Returns the twelve points and twenty faces of an icosahedron with a point straight up, faces seen from outside.
def icosahedron():
    z = 1.0 / math.sqrt(5.0)
    r = 2.0 / math.sqrt(5.0)
    points = [(0.0, 0.0, 1.0)]
    points += [(r * math.cos(TAU * k / 5), r * math.sin(TAU * k / 5), z) for k in range(5)]
    points += [(r * math.cos(TAU * k / 5 + TAU / 10), r * math.sin(TAU * k / 5 + TAU / 10), -z) for k in range(5)]
    points.append((0.0, 0.0, -1.0))
    top, upper, lower, bottom = 0, 1, 6, 11
    faces = []
    for k in range(5):
        n = (k + 1) % 5
        faces.append((top, upper + k, upper + n))
        faces.append((upper + k, lower + k, upper + n))
        faces.append((lower + k, lower + n, upper + n))
        faces.append((bottom, lower + n, lower + k))
    return points, faces


# Returns the triangles of the upper half of the icosahedron cut into frequency steps along each edge and pushed out
# onto the unit sphere, as (points, triangles). An even frequency puts a row of points exactly on the equator.
def hemisphere(frequency):
    points, faces = icosahedron()
    index = {}
    verts = []

    def point(p):
        length = math.sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2])
        q = (p[0] / length, p[1] / length, p[2] / length)
        key = tuple(int(round(c * KEY)) for c in q)
        if key not in index:
            index[key] = len(verts)
            verts.append(q)
        return index[key]

    triangles = []
    for a, b, c in faces:
        pa, pb, pc = points[a], points[b], points[c]
        grid = {}
        for i in range(frequency + 1):
            for j in range(frequency + 1 - i):
                k = frequency - i - j
                grid[(i, j)] = point(tuple((pa[m] * i + pb[m] * j + pc[m] * k) / frequency for m in range(3)))
        for i in range(frequency):
            for j in range(frequency - i):
                triangles.append((grid[(i, j)], grid[(i + 1, j)], grid[(i, j + 1)]))
                if j < frequency - i - 1:
                    triangles.append((grid[(i + 1, j)], grid[(i + 1, j + 1)], grid[(i, j + 1)]))
    kept = []
    for tri in triangles:
        zs = [verts[v][2] for v in tri]
        if min(zs) >= -1e-9 and max(zs) > 1e-9:
            a, b, c = (verts[v] for v in tri)
            normal = ((b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]),
                      (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                      (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
            centre = tuple(a[m] + b[m] + c[m] for m in range(3))
            kept.append(tri if sum(n * m for n, m in zip(normal, centre)) > 0 else (tri[0], tri[2], tri[1]))
    used = sorted({v for tri in kept for v in tri})
    renumber = {old: new for new, old in enumerate(used)}
    return [verts[v] for v in used], [tuple(renumber[v] for v in tri) for tri in kept]


# Maps a point of the unit sphere onto the outline: round the centre in the outline's own shape, scaled by the rise
# upward, the whole thing moved in from the outline by inset.
def place(recipe, unit, inset, lift):
    cx, cy = recipe["centre"]
    t = math.hypot(unit[0], unit[1])
    theta = math.atan2(unit[1], unit[0])
    rho = max(0.0, radius_at(recipe, theta) - inset) if t > 1e-12 else 0.0
    z = recipe["base"] + (recipe["rise"] - lift) * unit[2]
    return (cx + math.cos(theta) * rho * t, cy + math.sin(theta) * rho * t, z)


# Builds the geodesic solid: flat triangles over a half icosahedron cut to the frequency that suits the size, an inner
# set of the same triangles moved in by the thickness, and the rim between them along the foot.
def build(recipe):
    frequency = 2 if mean_radius(recipe) < SMALL_RADIUS else 4
    units, triangles = hemisphere(frequency)
    d = recipe["thickness"]
    outer = [place(recipe, u, 0.0, 0.0) for u in units]
    inner = [place(recipe, u, d, d) for u in units]
    verts = list(outer) + list(inner)
    count = len(units)
    faces = []
    edges = {}
    for tri in triangles:
        faces.append((tuple(tri), "outer"))
        faces.append(((tri[0] + count, tri[2] + count, tri[1] + count), "inner"))
        for a, b in ((tri[0], tri[1]), (tri[1], tri[2]), (tri[2], tri[0])):
            edges[(a, b)] = edges.get((a, b), 0) + 1
    for (a, b) in edges:
        if (b, a) not in edges:
            faces.append(((a, a + count, b + count, b), "rim"))
    return ShellSolid(verts, faces)


SHELL_TYPES.register("geodesic", ShellKind(build, "facet", profile))
