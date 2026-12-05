import math

import bmesh

from . import Step
from ..registry import BUILD_STEPS

ORDER = 22
# Faces whose normals differ by less than this lie in one plane. Small enough that no built bend is ever flattened.
ANGLE = math.radians(0.02)
# How much the area, the open edge length or the volume may move before a clean counts as a change of shape.
SHAPE_TOLERANCE = 1e-6
MAX_SIDES = 4


# Cleans the faces of every walls object before the bevel: faces of one plane with the same material, UVs and
# face values are merged and the points they no longer need are dropped. The walls stay as faces with many sides
# here; the triangulate step splits them after the bevel.
def run(ctx):
    for walls in ctx.state.get("walls_objects", {}).values():
        clean_object(walls, triangulate=False)


# Returns what a clean must not change: the area of each material, the length of the open and the shared by more
# than two faces edges, and the volume of a closed mesh.
def shape_of(bm):
    areas = {}
    for face in bm.faces:
        areas[face.material_index] = areas.get(face.material_index, 0.0) + face.calc_area()
    open_length = sum(edge.calc_length() for edge in bm.edges if len(edge.link_faces) != 2)
    closed = all(len(edge.link_faces) == 2 for edge in bm.edges)
    volume = bm.calc_volume(signed=True) if closed else None
    return areas, open_length, volume


# Returns True when two shapes from shape_of are the same within SHAPE_TOLERANCE of their size.
def same_shape(before, after):
    areas, open_length, volume = before
    areas_after, open_after, volume_after = after
    scale = max(1.0, sum(areas.values()))
    if set(areas) != set(areas_after):
        return False
    if any(abs(areas[k] - areas_after[k]) > SHAPE_TOLERANCE * scale for k in areas):
        return False
    if abs(open_length - open_after) > SHAPE_TOLERANCE * max(1.0, open_length):
        return False
    if (volume is None) != (volume_after is None):
        return False
    return volume is None or abs(volume - volume_after) <= SHAPE_TOLERANCE * max(1.0, abs(volume))


# Merges the faces of one plane that may become one face: same material, UVs that run on across their shared edge
# and the same value in every face attribute (wall, room, side, opening, roof face and the rest), so faces of
# different walls, sides, rooms or roof faces never merge. Then the points left on a straight edge are dropped.
# Edges between faces that must stay apart are marked as seams for the merge and the marks taken off after.
def merge_faces(bm):
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    marked = []
    for edge in bm.edges:
        if edge.seam:
            continue
        faces = edge.link_faces
        if len(faces) != 2 or any(faces[0][layer] != faces[1][layer] for layer in layers):
            edge.seam = True
            marked.append(edge)
    bmesh.ops.dissolve_limit(bm, angle_limit=ANGLE, use_dissolve_boundaries=False, verts=bm.verts[:],
                             edges=bm.edges[:], delimit={"MATERIAL", "SEAM", "SHARP", "UV"})
    for edge in marked:
        if edge.is_valid:
            edge.seam = False


# Splits every face with more than four corners into triangles chosen for their shape, so no long thin triangle
# runs across a flat face.
def triangulate_big(bm):
    big = [face for face in bm.faces if len(face.verts) > MAX_SIDES]
    if big:
        bmesh.ops.triangulate(bm, faces=big, quad_method="BEAUTY", ngon_method="BEAUTY")


# Cleans one object's mesh in place with merge_faces and, when triangulate is true, triangulate_big. The result is
# kept only when the shape is the same (shape_of); otherwise the mesh stays as it was. A mesh other objects share is
# left alone. Returns True when the mesh changed.
def clean_object(obj, triangulate=True):
    mesh = obj.data
    if mesh.users > 1 or not mesh.polygons:
        return False
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        counts = (len(bm.faces), len(bm.verts))
        before = shape_of(bm)
        merge_faces(bm)
        if triangulate:
            triangulate_big(bm)
        bm.normal_update()
        if (len(bm.faces), len(bm.verts)) == counts:
            return False
        if not same_shape(before, shape_of(bm)):
            return False
        bm.to_mesh(mesh)
        mesh.update()
        return True
    except Exception:
        return False
    finally:
        bm.free()


BUILD_STEPS.register("clean_faces", Step(ORDER, "Cleaning flat faces", run))
