import math

import bmesh

from . import Step, clean_faces
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 25
MAX_SIDES = 4
# A wall counts as curved from this bulge on, as in core (kMinBulge).
MIN_BULGE = 0.001
# Faces of a curved wall that meet at less than this are shaded as one smooth surface. An arc segment turns at most
# 7.5 degrees, so a real corner is never smoothed.
SMOOTH_ANGLE = math.radians(20.0)
# The plynth_side values of the inside and outside faces of a wall.
SIDE_FACES = (0, 1)


# Welds the near point pairs the bevel leaves (clean_faces.welded), then splits every wall face with more than four
# corners into triangles chosen for their shape, so no long thin triangle runs across a flat wall, and unfolds the
# sliver triangles a point kept on a straight edge leaves. The cuts leave large faces with a bridged hole, and the
# viewers that read the FBX cannot fill those correctly, so a wall face can vanish there. Then the faces of curved walls
# are shaded smooth, and every face whose UVs are flat gets new ones: a rounded corner piece can have usable UVs as a
# whole and still leave one of its triangles flat.
def run(ctx):
    curved = curved_walls(ctx)
    for floor_id, walls in ctx.state.get("walls_objects", {}).items():
        bm = clean_faces.welded(walls.data)
        changed = bm is not None
        if bm is None:
            bm = bmesh.new()
            bm.from_mesh(walls.data)
        big = [face for face in bm.faces if len(face.verts) > MAX_SIDES]
        if big:
            clean_faces.triangulate_fair(bm, big)
            bm.normal_update()
            clean_faces.unfold_slivers(bm)
            changed = True
        if smooth_curves(bm, list(walls.get("plynth_walls", [])), curved.get(floor_id, set())):
            changed = True
        if changed:
            bm.to_mesh(walls.data)
        bm.free()
        meshes.reproject_flat_uvs(walls)


# Returns, for each floor id of the job's plan, the ids of its curved walls.
def curved_walls(ctx):
    out = {}
    for floor in (ctx.params.get("plan") or {}).get("floors", []):
        out[floor["id"]] = {wall["id"] for wall in floor.get("walls", [])
                            if abs(wall.get("bulge") or 0.0) >= MIN_BULGE}
    return out


# Shades the side faces of curved walls as one smooth surface: an edge between two side faces of the same side and
# material, at least one of them on a curved wall, that meet at less than SMOOTH_ANGLE stays soft, and every other
# edge of those faces stays hard, so jambs, tops and ends keep their sharp corners. Straight walls stay flat.
# Returns True when any face was smoothed.
def smooth_curves(bm, wall_names, curved):
    wall_layer = bm.faces.layers.int.get("plynth_wall")
    side_layer = bm.faces.layers.int.get("plynth_side")
    if wall_layer is None or side_layer is None or not curved:
        return False
    curved_index = {i for i, name in enumerate(wall_names) if name in curved}
    if not curved_index:
        return False
    bm.normal_update()
    soft = set()
    for edge in bm.edges:
        faces = edge.link_faces
        if len(faces) != 2:
            continue
        a, b = faces
        if a[side_layer] not in SIDE_FACES or a[side_layer] != b[side_layer]:
            continue
        if a.material_index != b.material_index:
            continue
        if a[wall_layer] not in curved_index and b[wall_layer] not in curved_index:
            continue
        if a.normal.length == 0.0 or b.normal.length == 0.0 or a.normal.angle(b.normal) >= SMOOTH_ANGLE:
            continue
        soft.add(edge)
    if not soft:
        return False
    faces = {face for edge in soft for face in edge.link_faces}
    for face in faces:
        face.smooth = True
        for edge in face.edges:
            edge.smooth = edge in soft
    return True


BUILD_STEPS.register("triangulate", Step(ORDER, "Triangulating large faces", run))
