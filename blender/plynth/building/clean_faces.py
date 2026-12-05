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
# A triangle whose longest edge is more than this many times its height and whose area is below SLIVER_AREA is a
# sliver, as in plynth.quality.topology.
SLIVER_RATIO = 50.0
SLIVER_AREA = 1e-4
# Edges shorter than this have no length. Far below the thinnest ledge a slab may have (1e-7 m).
DEGENERATE_LENGTH = 1e-9
# How many times the slivers are looked for again after an edge was turned.
MAX_PASSES = 8
# How far the tip of a sliver may lie from the plane of the triangle beside it for the two to count as one plane.
PLANE_DISTANCE = 1e-6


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
# Edges between faces that must stay apart are marked as seams for the merge and the marks taken off after. Edges
# with no length, which a cut can leave between two points at one place, are collapsed first: a face that keeps one
# is split later into a triangle with no area whose long edge four faces share.
def merge_faces(bm):
    bmesh.ops.dissolve_degenerate(bm, dist=DEGENERATE_LENGTH, edges=bm.edges[:])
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


# Returns how many times longer the longest edge of a triangle of three points is than its height: infinite for a
# triangle with no area.
def thinness(a, b, c):
    longest = max((b - a).length, (c - b).length, (a - c).length)
    twice_area = (b - a).cross(c - a).length
    if longest <= 0.0:
        return 0.0
    if twice_area <= 0.0:
        return math.inf
    return longest * longest / twice_area


# Says whether the segment from v to c meets the segment from a to b inside it, in the plane with normal n. v may lie
# on the segment from a to b itself, as the tip of a triangle with no area does.
def crosses_inside(a, b, v, c, n):
    d1 = b - a
    d2 = c - v
    det = d1.cross(d2).dot(n)
    if abs(det) <= 1e-18:
        return False
    t = (v - a).cross(d2).dot(n) / det
    s = (v - a).cross(d1).dot(n) / det
    return 0.0 < t < 1.0 and -1e-9 <= s < 1.0


# Turns the long edge of every sliver triangle to the other diagonal of the two triangles beside it, when both are
# one plane with the same material and face values and the turn leaves them less thin. A quad beside it is split in
# two first. A point left on a straight edge, kept because a face beside it needs it, can otherwise end as the tip
# of a triangle with no area along that edge. Returns how many edges were turned or quads split.
def unfold_slivers(bm):
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    turned = 0
    for _ in range(MAX_PASSES):
        changed = False
        for face in list(bm.faces):
            if not face.is_valid or len(face.verts) != 3:
                continue
            a, b, c = (vert.co for vert in face.verts)
            if thinness(a, b, c) <= SLIVER_RATIO or face.calc_area() >= SLIVER_AREA:
                continue
            edge = max(face.edges, key=lambda e: e.calc_length())
            if len(edge.link_faces) != 2:
                continue
            other = edge.link_faces[1] if edge.link_faces[0] == face else edge.link_faces[0]
            if len(other.verts) not in (3, 4) or other.material_index != face.material_index:
                continue
            if any(face[layer] != other[layer] for layer in layers):
                continue
            normal = other.normal
            if normal.length == 0.0:
                continue
            p, q = (vert.co.copy() for vert in edge.verts)
            tip = next(vert.co.copy() for vert in face.verts if vert not in edge.verts)
            if abs((tip - p).dot(normal)) > PLANE_DISTANCE:
                continue
            if len(other.verts) == 4:
                if any(abs((vert.co - p).dot(normal)) > PLANE_DISTANCE for vert in other.verts):
                    continue
                bmesh.ops.triangulate(bm, faces=[other], quad_method="BEAUTY", ngon_method="BEAUTY")
                bm.normal_update()
                turned += 1
                changed = True
                continue
            far = next(vert.co.copy() for vert in other.verts if vert not in edge.verts)
            if not crosses_inside(p, q, tip, far, normal):
                continue
            before = max(thinness(p, q, tip), thinness(p, q, far))
            after = max(thinness(p, tip, far), thinness(tip, q, far))
            if after >= before:
                continue
            if bmesh.ops.rotate_edges(bm, edges=[edge], use_ccw=False)["edges"]:
                turned += 1
                changed = True
        if not changed:
            break
    return turned


# Cleans one object's mesh in place with merge_faces and, when triangulate is true, triangulate_big and
# unfold_slivers. The result is kept only when the shape is the same (shape_of); otherwise the mesh stays as it was.
# A mesh other objects share is left alone. Returns True when the mesh changed.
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
        turned = 0
        if triangulate:
            triangulate_big(bm)
            bm.normal_update()
            turned = unfold_slivers(bm)
        bm.normal_update()
        if (len(bm.faces), len(bm.verts)) == counts and not turned:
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
