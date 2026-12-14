import math

import bmesh
import bpy

from . import Step, clean_faces, report
from . import materials as materials_step
from . import roofs
from .. import meshes, partial
from ..registry import BUILD_STEPS

ORDER = 24
LOOK_ORDER = 57
NORMALS_ORDER = 109
# The objects the project's own bevel width also rounds: slabs and Plynth's own doors and windows.
LOOK_KINDS = ("slab", "door", "window")
ANGLE = math.radians(30.0)
# A bevel of width w on an edge of length L moves the volume by about L * w * w * SHAPE_FACTOR (the flat corner a
# one segment bevel cuts from a square edge; more segments cut less), more on edges sharper than square: the factor
# is divided by the sine of the angle between the faces, no less than MIN_SINE. The result may move the volume by
# VOLUME_MARGIN times the sum of that over every rounded edge, plus MIN_VOLUME, and never by more than MAX_SHARE of
# the volume, before it counts as broken.
SHAPE_FACTOR = 0.5
MIN_SINE = 0.25
VOLUME_MARGIN = 1.5
MIN_VOLUME = 1e-9
# The same check for a mesh that is not closed, where a volume depends on where the mesh lies and says nothing: the
# bevel may move the surface area by the rounded edges' length times their width times AREA_FACTOR, plus MIN_AREA.
AREA_FACTOR = 2.0
MIN_AREA = 1e-9
MAX_SHARE = 0.5
TOP_SIDE = 3
WEIGHT = "bevel_weight_edge"
SKIPPED = "plynth_bevel_skipped"
# The face attribute slabs.py gives a side face a wall face meets in one plane: 1 at its bottom edge, 2 at its top.
FLUSH = "plynth_flush"
# The face attribute slabs.py gives the cover faces that lie on the walls below a slab and under the walls above it.
COVER = "plynth_cover"
LEVEL_TOLERANCE = 1e-5
# Faces whose normals differ by less than this (as 1 minus the cosine of the angle) lie in one plane, and UVs nearer
# than UV_TOLERANCE are the same.
FLAT = 1e-6
UV_TOLERANCE = 1e-6
# A flat edge that leaves a corner to be rounded at less than this to another edge there is removed first.
CLOSE_ANGLE = math.radians(10.0)
# Weighted normals: how strongly large faces win, and the angle above which an edge stays hard.
NORMAL_WEIGHT = 50
SHARP_ANGLE = math.radians(30.0)


# Returns the bevel width and segments the build uses and whether the width is the project's own (look "bevel").
# The project's width is applied without Blender's overlap clamp, which otherwise shrinks every edge to fit the
# shortest one.
def bevel_settings(ctx):
    settings = ctx.params.get("settings") or {}
    segments = settings.get("bevel_segments", 1)
    look = ctx.params.get("look") or {}
    if look.get("bevel") is not None:
        return float(look["bevel"]), segments, True
    return settings.get("bevel_width", 0.0), segments, False


# Rounds the sharp edges of every walls object with a Bevel modifier. Skipped when the width is 0. If the
# result is damaged the walls stay sharp and bevel_failed is reported.
def run(ctx):
    width, segments, own = bevel_settings(ctx)
    if width <= 0:
        return
    for floor_id, walls in ctx.state.get("walls_objects", {}).items():
        bevel(ctx, floor_id, walls, width, segments, own_width=own)
        mend_cap_corners(walls)


# Gives the walls' top and bottom faces back the corner pieces the bevel adds to them. Where several top or bottom
# faces meet at a rounded corner, the bevel fills the corner with a new flat face that takes the values, slot and
# UVs of the side face beside it: the top or bottom gets a piece of the outside slot that wears like a corner, and
# the rounded faces get a u there that differs from the slab's. Each such piece takes the values and slot of the top
# or bottom face beside it in its plane and UVs in world X and Y, and each upright face's corner on it takes the u of
# the point straight above or below. Returns how many pieces were mended.
def mend_cap_corners(walls):
    bm = bmesh.new()
    bm.from_mesh(walls.data)
    sides = bm.faces.layers.int.get("plynth_side")
    uv = bm.loops.layers.uv.get(meshes.UV_NAME)
    if sides is None or uv is None:
        bm.free()
        return 0
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    pieces = 0
    mended = set()
    for face in bm.faces:
        if face[sides] == TOP_SIDE or abs(face.normal.z) < 1.0 - 1e-6:
            continue
        cap = next((other for edge in face.edges for other in edge.link_faces if other is not face
                    and other[sides] == TOP_SIDE and other.normal.dot(face.normal) > 1.0 - 1e-6), None)
        if cap is None:
            continue
        for layer in layers:
            face[layer] = cap[layer]
        face.material_index = cap.material_index
        for loop in face.loops:
            loop[uv].uv = (loop.vert.co.x, loop.vert.co.y)
        mended.update(face.verts)
        pieces += 1
    if pieces:
        for face in bm.faces:
            if face[sides] == TOP_SIDE or abs(face.normal.z) > 1e-3:
                continue
            for loop in face.loops:
                if loop.vert not in mended:
                    continue
                partner = next((other for other in face.loops if other.vert not in mended
                                and (other.vert.co.xy - loop.vert.co.xy).length <= LEVEL_TOLERANCE), None)
                if partner is not None:
                    loop[uv].uv = (partner[uv].uv.x, loop[uv].uv.y)
        bm.to_mesh(walls.data)
        walls.data.update()
    bm.free()
    return pieces


# Returns True when an edge has a neighbour at either end shorter than limit, so a bevel of half that width
# would run past the neighbour's far end.
def short_neighbour(edge, limit):
    for vert in edge.verts:
        for other in vert.link_edges:
            if other is not edge and other.calc_length() < limit:
                return True
    return False


# Returns True when the edge is level and is the bottom edge of a face marked FLUSH 1 or the top edge of a face marked
# FLUSH 2: a wall face meets the face there in one plane, so rounding it would cut a groove along the floor line.
def flush_edge(edge, flush):
    a, b = edge.verts
    if abs(a.co.z - b.co.z) > LEVEL_TOLERANCE:
        return False
    for face in edge.link_faces:
        marks = face[flush]
        if not marks:
            continue
        heights = [vert.co.z for vert in face.verts]
        if marks & 1 and abs(a.co.z - min(heights)) <= LEVEL_TOLERANCE:
            return True
        if marks & 2 and abs(a.co.z - max(heights)) <= LEVEL_TOLERANCE:
            return True
    return False


# Marks the sharp edges of the walls for the bevel, leaving out the edges of the top and bottom faces: a slab,
# a floor or the ground covers those, and a rounded edge there shows as a groove along the outside wall. The
# edges of a slab face where a wall face meets it in one plane (FLUSH) and the edges of a slab's cover faces (COVER),
# which lie on the walls, stay sharp for the same reason. With
# min_neighbour above 0, an edge next to an edge shorter than that stays sharp, so a bevel without the overlap
# clamp cannot overlap; those edges get the SKIPPED mark so a second pass can round them.
def mark_edges(walls, min_neighbour=0.0):
    bm = bmesh.new()
    bm.from_mesh(walls.data)
    sides = bm.faces.layers.int.get("plynth_side")
    flush = bm.faces.layers.int.get(FLUSH)
    cover = bm.faces.layers.int.get(COVER)
    weights = bm.edges.layers.float.get(WEIGHT) or bm.edges.layers.float.new(WEIGHT)
    skipped = bm.edges.layers.int.get(SKIPPED) or bm.edges.layers.int.new(SKIPPED) if min_neighbour > 0.0 else None
    for edge in bm.edges:
        faces = edge.link_faces
        if len(faces) != 2 or edge.calc_face_angle(0.0) < ANGLE:
            continue
        if sides is not None and any(face[sides] == TOP_SIDE for face in faces):
            continue
        if flush is not None and flush_edge(edge, flush):
            continue
        if cover is not None and any(face[cover] for face in faces):
            continue
        if min_neighbour > 0.0 and short_neighbour(edge, min_neighbour):
            edge[skipped] = 1
            continue
        edge[weights] = 1.0
    clear_corners(bm, weights)
    bm.to_mesh(walls.data)
    bm.free()


# Says whether the edge lies between two faces that may become one: one plane, the same material and face values and
# the same UVs at both ends, sharing no other edge.
def mergeable(edge, layers, uv):
    if len(edge.link_faces) != 2:
        return False
    a, b = edge.link_faces
    if a.material_index != b.material_index or any(a[layer] != b[layer] for layer in layers):
        return False
    if a.normal.length == 0.0 or a.normal.dot(b.normal) < 1.0 - FLAT:
        return False
    if len(set(a.edges) & set(b.edges)) != 1:
        return False
    if uv is not None:
        for vert in edge.verts:
            ua = next(loop[uv].uv for loop in a.loops if loop.vert is vert)
            ub = next(loop[uv].uv for loop in b.loops if loop.vert is vert)
            if (ua - ub).length > UV_TOLERANCE:
                return False
    return True


# Removes the flat edges that leave a corner where an edge will be rounded at less than CLOSE_ANGLE to another edge
# there, joining the faces on both sides, when they may become one face (mergeable). The bevel moves the corner along
# every edge there, and two edges that close together leave two points a fraction of a millimetre apart, which only
# sliver triangles can fill. Joining flat faces keeps the shape. Returns how many edges were removed.
def clear_corners(bm, weights):
    bm.normal_update()
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    uv = bm.loops.layers.uv.get(meshes.UV_NAME)
    corners = list(dict.fromkeys(vert for edge in bm.edges if edge[weights] > 0.0 for vert in edge.verts))
    removed = 0
    for vert in corners:
        if not vert.is_valid:
            continue
        for edge in list(vert.link_edges):
            if not edge.is_valid or edge[weights] > 0.0 or not near_another(edge, vert):
                continue
            if not mergeable(edge, layers, uv):
                continue
            faces = list(edge.link_faces)
            joined = bmesh.utils.face_join(faces, True)
            if joined is not None:
                removed += 1
    if removed:
        bm.normal_update()
    return removed


# Says whether the edge leaves vert at less than CLOSE_ANGLE to another edge of vert.
def near_another(edge, vert):
    direction = edge.other_vert(vert).co - vert.co
    if direction.length == 0.0:
        return False
    for other in vert.link_edges:
        if other is edge:
            continue
        along = other.other_vert(vert).co - vert.co
        if along.length > 0.0 and direction.angle(along) < CLOSE_ANGLE:
            return True
    return False


# Gives the weight of the bevel to the edges the first pass skipped and only those.
def mark_skipped(walls):
    bm = bmesh.new()
    bm.from_mesh(walls.data)
    skipped = bm.edges.layers.int.get(SKIPPED)
    weights = bm.edges.layers.float.get(WEIGHT) or bm.edges.layers.float.new(WEIGHT)
    if skipped is None:
        bm.free()
        return
    for edge in bm.edges:
        if edge[skipped]:
            edge[weights] = 1.0
    clear_corners(bm, weights)
    bm.to_mesh(walls.data)
    bm.free()


# Bevels one walls object and keeps the result only when it is still closed and the volume is about the same.
# With weighted true only the edges that carry a bevel weight are rounded (the kit pieces mark theirs). Other
# objects, such as build parts, pass their own sentence and plan id for the problem. With own_width the width is
# the project's: edges next to short ones stay sharp and the rest get the full width without the overlap clamp;
# when that result is not sound the clamped bevel is tried as without own_width, unless fallback is False.
def bevel(ctx, floor_id, walls, width, segments, weighted=False, message=None, plan_id=None, own_width=False,
          fallback=True):
    if own_width and not weighted and try_bevel(walls, width, segments, False, 2.0 * width, False, True, True):
        try_bevel(walls, width, segments, False, 0.0, True, True, skipped_only=True)
        if SKIPPED in walls.data.attributes:
            walls.data.attributes.remove(walls.data.attributes[SKIPPED])
        finish(walls)
        return
    if (fallback or not own_width) and try_bevel(walls, width, segments, weighted, 0.0, True, False):
        finish(walls)
        return
    report(ctx, "bevel_failed", "warning", message or "The wall edges could not be rounded, so they stay sharp.",
           floor_id, plan_id or floor_id)


# Returns how far a bevel of this width may move the surface area of a mesh that is not closed, whose edges to round
# carry a bevel weight: their length times their width times AREA_FACTOR, plus MIN_AREA.
def area_allowance(mesh, width):
    weights = mesh.attributes.get(WEIGHT)
    if weights is None or weights.domain != "EDGE":
        return MIN_AREA
    bm = bmesh.new()
    bm.from_mesh(mesh)
    layer = bm.edges.layers.float.get(WEIGHT)
    total = 0.0
    for edge in bm.edges:
        weight = edge[layer] if layer is not None else 0.0
        if weight > 0.0:
            total += edge.calc_length() * width * weight
    bm.free()
    return total * AREA_FACTOR + MIN_AREA


# Returns how far a bevel of this width may move the volume of a mesh whose edges to round carry a bevel weight: the
# volume the bevel should cut from those edges (see SHAPE_FACTOR) times VOLUME_MARGIN, plus MIN_VOLUME. A bevel that
# breaks the mesh or runs past the edges' neighbours moves it by far more.
def volume_allowance(mesh, width):
    weights = mesh.attributes.get(WEIGHT)
    if weights is None or weights.domain != "EDGE":
        return MIN_VOLUME
    bm = bmesh.new()
    bm.from_mesh(mesh)
    layer = bm.edges.layers.float.get(WEIGHT)
    total = 0.0
    for edge in bm.edges:
        weight = edge[layer] if layer is not None else 0.0
        if weight <= 0.0:
            continue
        sine = math.sin(edge.calc_face_angle(math.pi / 2.0)) if len(edge.link_faces) == 2 else 1.0
        offset = width * weight
        total += edge.calc_length() * offset * offset * SHAPE_FACTOR / max(sine, MIN_SINE)
    bm.free()
    return total * VOLUME_MARGIN + MIN_VOLUME


# Tidies a bevelled object other than walls (the triangulate step tidies those) so it keeps no sliver triangles, and
# gives its faces with flat UVs new ones.
def finish(obj):
    if obj.get("plynth_kind") != "walls":
        clean_faces.tidy_bevelled(obj)
    meshes.reproject_flat_uvs(obj)


# Applies one bevel and keeps it when it is sound: closed when it was closed and the volume moved no more than the
# bevel's width can explain (volume_allowance); a mesh that was open is judged by its surface area (area_allowance).
# Otherwise the mesh is put back as it was, a modifier left behind by a
# failed apply is removed, and False is returned (tidy is kept for callers and no longer changes this). With
# keep_skipped the mark of the edges left sharp stays for a second pass; skipped_only makes that pass round exactly
# those edges.
def try_bevel(walls, width, segments, weighted, min_neighbour, clamp, tidy, keep_skipped=False, skipped_only=False):
    backup = walls.data.copy()
    before = meshes.volume(walls)
    was_closed = meshes.is_manifold(walls)
    before_area = meshes.area(walls)
    try:
        if skipped_only:
            mark_skipped(walls)
        elif not weighted:
            mark_edges(walls, min_neighbour)
        allowed = volume_allowance(walls.data, width) if was_closed else area_allowance(walls.data, width)
        modifier = walls.modifiers.new("plynth_bevel", "BEVEL")
        modifier.width = width
        modifier.segments = segments
        modifier.limit_method = "WEIGHT"
        modifier.use_clamp_overlap = clamp
        meshes.apply_modifier(walls, modifier)
        if not weighted and WEIGHT in walls.data.attributes:
            walls.data.attributes.remove(walls.data.attributes[WEIGHT])
        if not keep_skipped and SKIPPED in walls.data.attributes:
            walls.data.attributes.remove(walls.data.attributes[SKIPPED])
        if was_closed:
            limit = min(allowed, MAX_SHARE * abs(before))
            ok = abs(meshes.volume(walls) - before) <= limit and meshes.is_manifold(walls)
        else:
            ok = abs(meshes.area(walls) - before_area) <= min(allowed, MAX_SHARE * before_area)
    except Exception:
        ok = False
    if not ok:
        for left in [m for m in walls.modifiers if m.name.startswith("plynth_bevel")]:
            walls.modifiers.remove(left)
        stale = walls.data
        name = stale.name
        walls.data = backup
        bpy.data.meshes.remove(stale)
        backup.name = name
        return False
    bpy.data.meshes.remove(backup)
    return True


# Marks the upright corner edges of a slab or a roof for the bevel: an edge between two upright faces that meet at a
# corner. On a roof only the faces that lie flat on the outside wall count, so an eave stands as it is. An edge with an
# end where three or more faces meet on one edge (a roof's parapet standing on its edge strip) is left sharp: the
# bevel cannot round it and tears the faces there. Returns how many edges were marked.
def mark_corner_edges(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.normal_update()
    flush = bm.faces.layers.int.get(roofs.FLUSH_LAYER) if obj.get("plynth_kind") == "roof" else None
    weights = bm.edges.layers.float.get(WEIGHT) or bm.edges.layers.float.new(WEIGHT)
    marked = 0
    for edge in bm.edges:
        faces = edge.link_faces
        if len(faces) != 2 or edge.calc_length() < 1e-9:
            continue
        a, b = edge.verts
        if abs(a.co.z - b.co.z) < 0.99 * edge.calc_length():
            continue
        if any(abs(face.normal.z) > 1e-3 for face in faces) or edge.calc_face_angle(0.0) < ANGLE:
            continue
        if obj.get("plynth_kind") == "roof" and (flush is None or not all(face[flush] for face in faces)):
            continue
        if any(len(other.link_faces) > 2 for vert in edge.verts for other in vert.link_edges):
            continue
        edge[weights] = 1.0
        marked += 1
    bm.to_mesh(obj.data)
    bm.free()
    return marked


# Rounds the upright corners of slabs and flush roof edges with the walls' width and segments, so a wall corner and the
# slab and roof edge at the floor line round together. Slabs the project's own width already rounds are left to
# look_bevel.
def match_wall_corners(ctx, width, segments, own):
    found = [o for o in bpy.data.objects if o.type == "MESH" and "plynth_asset" not in o
             and (o.get("plynth_kind") == "roof" or (not own and o.get("plynth_kind") == "slab"))]
    for obj in sorted(partial.own_objects(ctx, found), key=lambda o: o.name):
        if obj.data.users > 1 or not obj.data.polygons:
            continue
        if not mark_corner_edges(obj):
            continue
        floor_id = obj.users_collection[0].name if obj.users_collection else None
        done = try_bevel(obj, width, segments, True, 0.0, False, True)
        if WEIGHT in obj.data.attributes:
            obj.data.attributes.remove(obj.data.attributes[WEIGHT])
        if roofs.FLUSH_LAYER in obj.data.attributes:
            obj.data.attributes.remove(obj.data.attributes[roofs.FLUSH_LAYER])
        if done:
            finish(obj)
        else:
            report(ctx, "bevel_failed", "warning", "The corners of %s could not be rounded, so they stay sharp."
                   % obj.name, floor_id, obj.get("plynth_id"))


# With the project's own bevel width, also rounds the edges of slabs and of Plynth's doors and windows (frames,
# leaves and sills), the same way as the walls but without the clamped try. Before the materials step, so the
# UVs are still in metres.
def look_bevel(ctx):
    width, segments, own = bevel_settings(ctx)
    if width <= 0:
        return
    match_wall_corners(ctx, width, segments, own)
    if not own:
        return
    found = [o for o in bpy.data.objects if o.type == "MESH" and o.get("plynth_kind") in LOOK_KINDS
             and "plynth_asset" not in o]
    for obj in sorted(partial.own_objects(ctx, found), key=lambda o: o.name):
        if obj.data.users > 1 or not obj.data.polygons:
            continue
        floor_id = obj.users_collection[0].name if obj.users_collection else None
        bevel(ctx, floor_id, obj, width, segments, message="The edges of %s could not be rounded, so they stay sharp."
              % obj.name, plan_id=obj.get("plynth_id"), own_width=True, fallback=False)


# Gives every built object weighted normals when the job's look asks for them: faces are smooth, edges sharper
# than SHARP_ANGLE stay hard, and each corner's normal leans to its largest face, so flat faces stay flat and
# bevels catch the light. Runs after every step that changes the meshes, so the normals are kept.
def weighted_normals(ctx):
    look = ctx.params.get("look") or {}
    if not look.get("weighted_normals"):
        return
    for obj in partial.own_objects(ctx, materials_step.built_objects()):
        if obj.data.users > 1 or not obj.data.polygons:
            continue
        try:
            set_weighted_normals(obj)
        except Exception as error:
            for left in [m for m in obj.modifiers if m.name == "plynth_weighted_normals"]:
                obj.modifiers.remove(left)
            report(ctx, "weighted_normals_failed", "warning",
                   "The normals of %s could not be weighted, so they stay as they were: %s" % (obj.name, error),
                   None, obj.get("plynth_id"))


# Shades one object smooth with hard edges by angle and applies a Weighted Normal modifier to it, keeping every
# data layer (UVs, vertex colours, face attributes).
def set_weighted_normals(obj):
    mesh = obj.data
    mesh.shade_smooth()
    mesh.set_sharp_from_angle(angle=SHARP_ANGLE)
    modifier = obj.modifiers.new("plynth_weighted_normals", "WEIGHTED_NORMAL")
    modifier.mode = "FACE_AREA"
    modifier.weight = NORMAL_WEIGHT
    modifier.keep_sharp = True
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    new_mesh = bpy.data.meshes.new_from_object(obj.evaluated_get(depsgraph), preserve_all_data_layers=True,
                                               depsgraph=depsgraph)
    old = obj.data
    name = old.name
    obj.modifiers.remove(modifier)
    obj.data = new_mesh
    if old.users == 0:
        bpy.data.meshes.remove(old)
    new_mesh.name = name


BUILD_STEPS.register("bevel", Step(ORDER, "Rounding edges", run))
BUILD_STEPS.register("look_bevel", Step(LOOK_ORDER, "Rounding slab and frame edges", look_bevel))
BUILD_STEPS.register("weighted_normals", Step(NORMALS_ORDER, "Weighting normals", weighted_normals))
