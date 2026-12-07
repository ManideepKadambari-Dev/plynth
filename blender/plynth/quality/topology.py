import numpy as np
from mathutils import Vector, kdtree

from . import QualityCheck, finding, result
from ._common import plan_id
from ..registry import QUALITY_CHECKS

ORDER = 82
# A sliver: a triangle whose longest edge is more than this many times its height, with an area below SLIVER_AREA.
SLIVER_RATIO = 50.0
SLIVER_AREA = 1e-4
# How near an edge a point must lie, inside its ends, to be a point on another face's edge.
ON_EDGE = 1e-5


# Counts the sliver triangles of a mesh: long, very thin triangles that shade unevenly across a flat face.
def slivers_of(mesh):
    mesh.calc_loop_triangles()
    count = len(mesh.loop_triangles)
    if count == 0:
        return 0
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    corners = np.empty(count * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("vertices", corners)
    tri = points[corners.reshape(-1, 3)]
    edges = np.stack([tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 1], tri[:, 0] - tri[:, 2]], axis=1)
    longest = np.linalg.norm(edges, axis=2).max(axis=1)
    area = 0.5 * np.linalg.norm(np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]), axis=1)
    height = np.where(longest > 0.0, 2.0 * area / np.maximum(longest, 1e-30), 0.0)
    thin = (longest > SLIVER_RATIO * height) & (area < SLIVER_AREA) & (longest > 0.0)
    return int(np.count_nonzero(thin))


# Counts the points of a mesh that sit on an edge they do not belong to, inside its ends: a crack where one face
# has a corner the face beside it does not, which shows as a line or a gap. Only open and over shared edges are
# looked at, since an edge with two faces has no room for such a point.
def t_vertices_of(mesh):
    edge_count = len(mesh.edges)
    if edge_count == 0:
        return 0
    edge_of_loop = np.empty(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("edge_index", edge_of_loop)
    suspect = np.flatnonzero(np.bincount(edge_of_loop, minlength=edge_count) != 2)
    if not len(suspect):
        return 0
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    ends = np.empty(edge_count * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", ends)
    ends = ends.reshape(-1, 2)
    tree = kdtree.KDTree(len(points))
    for index, co in enumerate(points.tolist()):
        tree.insert(co, index)
    tree.balance()
    found = set()
    for edge in suspect.tolist():
        first, second = int(ends[edge][0]), int(ends[edge][1])
        a, b = Vector(points[first].tolist()), Vector(points[second].tolist())
        direction = b - a
        length = direction.length
        if length < ON_EDGE:
            continue
        for co, index, _ in tree.find_range((a + b) / 2.0, length / 2.0 + ON_EDGE):
            if index == first or index == second:
                continue
            t = (co - a).dot(direction) / (length * length)
            if ON_EDGE / length < t < 1.0 - ON_EDGE / length and (a + direction * t - co).length <= ON_EDGE:
                found.add(index)
    return len(found)


# Warns for every building mesh with sliver triangles or points on another face's edge, naming the object. Collision
# meshes are left out: nobody sees their shading.
def run(ctx):
    warnings = []
    for obj in ctx.state["meshes"]:
        if obj.type != "MESH" or not obj.data.polygons:
            continue
        slivers = slivers_of(obj.data)
        points = t_vertices_of(obj.data)
        if slivers or points:
            parts = []
            if slivers:
                parts.append("%d sliver triangle%s" % (slivers, "" if slivers == 1 else "s"))
            if points:
                parts.append("%d point%s on another face's edge" % (points, "" if points == 1 else "s"))
            warnings.append(finding("%s has %s, which can shade unevenly." % (obj.name, " and ".join(parts)),
                                    obj.name, plan_id(obj)))
    if warnings:
        return result("warning", "Some meshes have thin triangles or points on other faces' edges.", warnings)
    return result("pass", "No mesh has sliver triangles or points on another face's edge.")


QUALITY_CHECKS.register("topology", QualityCheck(ORDER, "scene", "Clean topology", run))
