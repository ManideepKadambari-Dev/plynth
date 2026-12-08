import numpy as np
from mathutils import Vector, kdtree

from . import QualityCheck, finding, result
from ._common import plan_id, read_ints, read_points
from ._near_edges import near_pairs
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
    points = read_points(mesh)
    corners = read_ints(mesh.loop_triangles, "vertices", count * 3)
    tri = points[corners.reshape(-1, 3)]
    edges = np.stack([tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 1], tri[:, 0] - tri[:, 2]], axis=1)
    longest = np.linalg.norm(edges, axis=2).max(axis=1)
    area = 0.5 * np.linalg.norm(np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]), axis=1)
    height = np.where(longest > 0.0, 2.0 * area / np.maximum(longest, 1e-30), 0.0)
    thin = (longest > SLIVER_RATIO * height) & (area < SLIVER_AREA) & (longest > 0.0)
    return int(np.count_nonzero(thin))


# How far from an edge a point may be found by the quick grid search: twice ON_EDGE, plus room for the rounding of
# the single precision test below, which grows with the size of the coordinates.
def search_reach(points):
    scale = float(np.abs(points).max()) if len(points) else 0.0
    return 2.0 * ON_EDGE + 4e-6 * (scale + 1.0)


# Counts the points of a mesh that sit on an edge they do not belong to, inside its ends: a crack where one face
# has a corner the face beside it does not, which shows as a line or a gap. Only open and over shared edges are
# looked at, since an edge with two faces has no room for such a point. A quick grid search first finds the points
# that could be on such an edge, with room to spare; only those go into the tree and through the exact test, so
# the count is the one a tree of every point gives.
def t_vertices_of(mesh):
    edge_count = len(mesh.edges)
    if edge_count == 0:
        return 0
    edge_of_loop = read_ints(mesh.loops, "edge_index", len(mesh.loops))
    suspect = np.flatnonzero(np.bincount(edge_of_loop, minlength=edge_count) != 2)
    if not len(suspect):
        return 0
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    ends = read_ints(mesh.edges, "vertices", edge_count * 2)
    ends = ends.reshape(-1, 2)
    wide = points.astype(np.float64)
    pair_edges, pair_points = near_pairs(wide, ends, suspect, search_reach(wide))
    if not len(pair_edges):
        return 0
    return len(exact_t_vertices(points, ends, np.unique(pair_edges), np.unique(pair_points)))


# The exact test: puts the given points in a tree and, for each given edge, keeps the points of the tree that lie
# on it inside its ends. Returns the set of point numbers found.
def exact_t_vertices(points, ends, edges, chosen):
    tree = kdtree.KDTree(len(chosen))
    for index in chosen.tolist():
        tree.insert(points[index].tolist(), index)
    tree.balance()
    found = set()
    for edge in edges.tolist():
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
    return found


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
