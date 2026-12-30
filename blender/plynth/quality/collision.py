import bmesh
import numpy as np


TOLERANCE = 1e-4


# Says whether every edge of the mesh joins exactly two faces.
def is_closed(mesh):
    bm = bmesh.new()
    bm.from_mesh(mesh)
    closed = len(bm.faces) > 0 and all(len(edge.link_faces) == 2 for edge in bm.edges)
    bm.free()
    return closed


# Says whether the mesh is convex: every vertex lies on one side of the plane of every face, give or take the
# tolerance in metres.
def is_convex(mesh, tolerance=TOLERANCE):
    count = len(mesh.polygons)
    if count == 0:
        return False
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    for polygon in mesh.polygons:
        distances = (points - np.array(polygon.center)) @ np.array(polygon.normal)
        if distances.max() > tolerance and distances.min() < -tolerance:
            return False
    return True
