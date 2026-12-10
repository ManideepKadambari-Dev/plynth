# The numbers behind the baked wear layer (issue 161), without Blender: the sample directions, how ray hits turn
# into occlusion and thickness, and how an edge's signed angle turns into an edge value. numpy only.
import math

import numpy as np

# The vertex colour layer: red ambient occlusion (1 open, 0 closed in), green edge (0.5 flat, up to 1 on a sharp
# convex edge, down to 0 in a sharp concave corner), blue thickness (0 paper thin, 1 at the thickness limit or more),
# alpha 1.
LAYER = "Plynth_Shape"
# Rays a vertex casts for occlusion, and how far they look, in metres.
RAYS = 24
AO_DISTANCE = 1.0
# The thickness that reads as 1, in metres: a ray into the surface that finds nothing within it is as thick as that.
THICKNESS_LIMIT = 0.5
# Edges whose faces bend less than this many radians count as flat.
FLAT_ANGLE = math.radians(5.0)
# The bend that gives the full edge value, in radians.
FULL_ANGLE = math.pi / 2
# A ray starts this far off the surface, so it never hits the face it left.
OFFSET = 1e-4
GOLDEN_ANGLE = math.pi * (3.0 - math.sqrt(5.0))
NEUTRAL = (1.0, 0.5, 1.0, 1.0)


# Returns count directions on the upper half sphere (z up), spread evenly and weighted towards the pole as a cosine
# lobe, the same every time. Shape (count, 3).
def hemisphere(count):
    index = np.arange(count) + 0.5
    radius = np.sqrt(index / count)
    angle = index * GOLDEN_ANGLE
    z = np.sqrt(np.maximum(0.0, 1.0 - radius * radius))
    return np.stack([radius * np.cos(angle), radius * np.sin(angle), z], axis=1)


# Returns, for each normal, the directions of hemisphere(count) turned so z is that normal. Shape (n, count, 3).
def directions_around(normals, count):
    local = hemisphere(count)
    helper = np.where(np.abs(normals[:, 2:3]) < 0.9, np.array([[0.0, 0.0, 1.0]]), np.array([[1.0, 0.0, 0.0]]))
    tangent = np.cross(helper, normals)
    tangent /= np.maximum(np.linalg.norm(tangent, axis=1, keepdims=True), 1e-12)
    bitangent = np.cross(normals, tangent)
    return (local[None, :, 0:1] * tangent[:, None, :] + local[None, :, 1:2] * bitangent[:, None, :]
            + local[None, :, 2:3] * normals[:, None, :])


# Returns the occlusion value of each vertex from the distances of its rays (inf for a ray that hit nothing): 1 when
# every ray is free, less for every ray that hits, by how close the hit is. Shape (n,).
def occlusion(distances, limit=AO_DISTANCE):
    near = np.where(np.isfinite(distances) & (distances < limit), 1.0 - distances / limit, 0.0)
    return 1.0 - near.mean(axis=1) if near.shape[1] else np.ones(len(near))


# Returns the thickness value of each vertex from the distance a ray into the surface travels to the far side
# (inf for none within the limit): the distance over the limit, at most 1.
def thickness(distances, limit=THICKNESS_LIMIT):
    return np.where(np.isfinite(distances), np.minimum(distances / limit, 1.0), 1.0)


# Returns the edge value of each vertex from the signed bend of its sharpest edge in radians (positive where the
# faces form a convex edge, negative in a concave corner): 0.5 for a flat vertex.
def edge_value(angles):
    bend = np.where(np.abs(angles) < FLAT_ANGLE, 0.0, angles)
    return 0.5 + 0.5 * np.clip(bend / FULL_ANGLE, -1.0, 1.0)


# Returns, for every vertex, the signed angle of the edge at it with the largest bend. edges holds the two vertex
# indexes of each edge and angles the edge's signed angle. Shape (vertex_count,), 0 for a vertex on no bent edge.
def sharpest_angles(edges, angles, vertex_count):
    found = np.zeros(vertex_count, dtype=np.float64)
    order = np.argsort(np.abs(angles), kind="stable")
    for column in (0, 1):
        found_order = np.zeros(vertex_count, dtype=np.float64)
        found_order[edges[order, column]] = angles[order]
        stronger = np.abs(found_order) > np.abs(found)
        found = np.where(stronger, found_order, found)
    return found
