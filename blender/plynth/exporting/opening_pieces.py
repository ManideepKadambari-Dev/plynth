import json
import os

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

from . import Step, glass_rules, mesh_hash, rooms, sanitize, unique_name, will_write
from .. import exporters, scene
from ..exporters import fbx  # noqa: F401
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

SPLIT_ORDER = 26
APART_ORDER = 54
PIVOT_ORDER = 58
WRITE_ORDER = 66
LEAF_ATTRIBUTE = "plynth_leaf"
HINGE_POINT = "plynth_hinge"
HINGE_OPEN = "plynth_hinge_open"
PIECE = "plynth_piece"
PIECE_NAMES = {"door": ("leaf", "Leaf"), "window": ("sash", "Sash")}
FILE_PROFILES = ("unreal",)
SIDECAR_FORMAT = "plynth-openings"
# Version 2 (0.6.0): a piece may carry "still" and "glass_only", as its glass is in the building's glass mesh. Version 3
# (0.6.0) adds "rooms", the building's room ids in the order of the room index its windows carry (room_rules). The reader
# in the Unreal engine folder takes versions 1 to 3.
SIDECAR_VERSION = 3
HULL_MIN_THICKNESS = 0.02
HULL_PREFIX = "UCX_"


# Says whether the job's profile writes the moving pieces into a file of their own.
def own_file(ctx):
    return ctx.state["profile_id"] in FILE_PROFILES


# Returns the exported objects that are moving pieces: the ones still among the meshes and the ones held apart.
def pieces_of(ctx):
    found = []
    for obj in list(ctx.state["meshes"]) + list(ctx.state.get("opening_pieces", [])):
        if obj.type == "MESH" and obj.get(PIECE) and obj not in found:
            found.append(obj)
    return sorted(found, key=lambda o: o.name)


# Removes the material slots no face uses, keeping the order of the rest.
def compact_slots(mesh):
    count = len(mesh.polygons)
    if not count:
        return
    indexes = np.zeros(count, dtype=np.int32)
    mesh.polygons.foreach_get("material_index", indexes)
    used = sorted(set(int(i) for i in indexes if 0 <= i < len(mesh.materials)))
    if len(used) == len(mesh.materials) or not used:
        return
    materials = [mesh.materials[i] for i in used]
    position = {old: new for new, old in enumerate(used)}
    fixed = np.array([position.get(int(i), 0) for i in indexes], dtype=np.int32)
    mesh.materials.clear()
    for material in materials:
        mesh.materials.append(material)
    mesh.polygons.foreach_set("material_index", fixed)
    mesh.update()


# Takes the marked faces of a door or window object out into a new object. Returns the new object, or None when
# the object has no marked faces or nothing else.
def take_leaf(obj, taken):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    layer = bm.faces.layers.int.get(LEAF_ATTRIBUTE)
    if layer is None:
        bm.free()
        return None
    marked = [f for f in bm.faces if f[layer] == 1]
    if not marked or len(marked) == len(bm.faces):
        bm.free()
        return None
    other = bm.copy()
    other_layer = other.faces.layers.int.get(LEAF_ATTRIBUTE)
    bmesh.ops.delete(other, geom=[f for f in other.faces if f[other_layer] != 1], context="FACES")
    bmesh.ops.delete(bm, geom=marked, context="FACES")
    kind = obj.get("plynth_kind")
    part, word = PIECE_NAMES[kind]
    name = unique_name("%s_%s" % (obj.name.rsplit("_", 1)[0], word), taken)
    mesh = bpy.data.meshes.new(name)
    other.to_mesh(mesh)
    other.free()
    for material in obj.data.materials:
        mesh.materials.append(material)
    bm.to_mesh(obj.data)
    bm.free()
    piece = bpy.data.objects.new(name, mesh)
    for key in ("plynth_kind", "plynth_id", HINGE_POINT, HINGE_OPEN):
        if key in obj.keys():
            piece[key] = obj[key]
    piece[PIECE] = part
    for key in (HINGE_POINT, HINGE_OPEN):
        del obj[key]
    for collection in obj.users_collection:
        collection.objects.link(piece)
    compact_slots(mesh)
    compact_slots(obj.data)
    return piece


# Gives every door leaf and every sash of a window that opens its own mesh object, kept in the same groups as
# the door or window, so the frame stays in the building and the part that swings can be moved on its own.
# Runs after the part slots, so the pieces show the slot materials. An object of an older building.blend that
# has no marked faces keeps its leaf.
def split(ctx):
    ctx.state["opening_pieces"] = []
    taken = {o.name.lower() for o in bpy.data.objects}
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH" or obj.get("plynth_kind") not in PIECE_NAMES or HINGE_POINT not in obj.keys():
            continue
        piece = take_leaf(obj, taken)
        if piece is not None:
            ctx.state["meshes"].append(piece)


# Takes the pieces out of the meshes the group files are made from, when the profile writes them into a file of
# their own.
def set_apart(ctx):
    if not own_file(ctx):
        return
    apart = [o for o in ctx.state["meshes"] if o.get(PIECE)]
    ctx.state["meshes"] = [o for o in ctx.state["meshes"] if not o.get(PIECE)]
    ctx.state["opening_pieces"] = apart


# Moves the origin of every piece to its hinge. In a file of their own the pieces sit at the origin with their
# points relative to the hinge, so any importer gets the hinge as the pivot whatever it does with node moves; in
# the group files each piece's node sits on its hinge.
def set_pivots(ctx):
    for obj in pieces_of(ctx):
        if obj.get("plynth_pivot_done"):
            continue
        hinge = Vector(obj[HINGE_POINT])
        obj.data.transform(Matrix.Translation(-hinge))
        obj.data.update()
        obj.location = (0.0, 0.0, 0.0) if own_file(ctx) else hinge
        obj["plynth_pivot_done"] = 1
    if own_file(ctx):
        make_hulls(ctx)


# Gives each piece one box shaped collision mesh named UCX_<piece>_00, as a physics engine needs a solid shape. A piece
# without points gets none.
def make_hulls(ctx):
    hulls = [o for o in ctx.state.get("opening_pieces", []) if o.get("plynth_kind") == "collision"]
    for obj in hulls:
        bpy.data.objects.remove(obj, do_unlink=True)
    objects = [o for o in ctx.state.get("opening_pieces", []) if o.get("plynth_kind") != "collision"]
    for piece in objects:
        if not len(piece.data.vertices):
            continue
        points = np.zeros(len(piece.data.vertices) * 3, dtype=np.float64)
        piece.data.vertices.foreach_get("co", points)
        points = points.reshape(-1, 3)
        low, high = points.min(axis=0), points.max(axis=0)
        for axis in range(3):
            if high[axis] - low[axis] < HULL_MIN_THICKNESS:
                middle = (high[axis] + low[axis]) / 2.0
                low[axis], high[axis] = middle - HULL_MIN_THICKNESS / 2.0, middle + HULL_MIN_THICKNESS / 2.0
        name = "%s%s_00" % (HULL_PREFIX, piece.name)
        mesh = bpy.data.meshes.new(name)
        bm = bmesh.new()
        corners = [bm.verts.new((x, y, z)) for x in (low[0], high[0]) for y in (low[1], high[1])
                   for z in (low[2], high[2])]
        bmesh.ops.convex_hull(bm, input=corners)
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        bm.to_mesh(mesh)
        bm.free()
        hull = bpy.data.objects.new(name, mesh)
        hull["plynth_kind"] = "collision"
        hull["plynth_collision_for"] = piece.name
        for collection in piece.users_collection or [bpy.context.scene.collection]:
            collection.objects.link(hull)
        ctx.state["opening_pieces"].append(hull)


# Returns the start of the names of the files of the export: the group file name without a group's ending.
def export_stem(params):
    stems = [sanitize(os.path.splitext(group["file"])[0]) for group in params["groups"]]
    if len(stems) == 1:
        return stems[0]
    prefix = os.path.commonprefix(stems).rstrip("_")
    return prefix or stems[0]


# Returns the plain description of one piece for the openings file: where its hinge is, how far it opens, how big it is,
# all in metres in the building's frame (Z up, right handed), the hash of its mesh data, its slot names in slot order and
# the collision it carries ("box" when it has a collision mesh, else "none").
def describe(piece, covered=()):
    points = np.zeros(len(piece.data.vertices) * 3, dtype=np.float64)
    piece.data.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    return {"mesh": piece.name, "opening": piece.get("plynth_id") or "", "kind": piece.get("plynth_kind"),
            "part": piece.get(PIECE), "hinge": [round(float(c), 5) for c in piece[HINGE_POINT]],
            "axis": [0.0, 0.0, 1.0], "open_angle": round(float(piece[HINGE_OPEN]), 3),
            "size": [round(float(c), 5) for c in (points.max(axis=0) - points.min(axis=0))],
            "triangles": scene.triangle_count([piece]), "hash": mesh_hash.object_hash(piece),
            "slots": [m.name if m is not None else "" for m in piece.data.materials],
            "collision": "box" if piece.name in covered else "none"}


# Takes the pieces' collision meshes out of the scene once they are written, so the export's own counts of
# collision meshes stay those of the group files.
def drop_hulls(ctx):
    held = ctx.state.get("opening_pieces", [])
    hulls = [o for o in held if o.get("plynth_kind") == "collision"]
    ctx.state["opening_pieces"] = [o for o in held if o not in hulls]
    for obj in hulls:
        bpy.data.objects.remove(obj, do_unlink=True)


# Returns what the openings file says of the still copy of a leaf (part_glass.leaf_glass): its mesh, hash, slot names,
# triangles and collision, the same words a piece has.
def describe_still(still, covered=()):
    return {"mesh": still.name, "hash": mesh_hash.object_hash(still),
            "slots": [m.name if m is not None else "" for m in still.data.materials],
            "triangles": scene.triangle_count([still]), "collision": "box" if still.name in covered else "none"}


# Writes the pieces and their collision into <name>_Openings.fbx and the openings file beside it, when the
# profile keeps them apart and the group files were written. A leaf whose glass went into the building's glass mesh
# has its still copy in the file too, named in its entry under "still"; a leaf of glass alone has none and says
# "glass_only": true instead. Fills ctx.state["openings_output"], None otherwise.
def write(ctx):
    ctx.state["openings_output"] = None
    objects = ctx.state.get("opening_pieces", [])
    stills = dict((o[glass_rules.STILL_MARK], o) for o in objects if o.get(glass_rules.STILL_MARK) is not None)
    pieces = [o for o in objects if o.get("plynth_kind") != "collision" and o.get(glass_rules.STILL_MARK) is None]
    if not own_file(ctx) or not ctx.state.get("written") or not will_write(ctx) or not pieces:
        drop_hulls(ctx)
        return
    stem = export_stem(ctx.params)
    file_name, data_name = stem + "_Openings.fbx", stem + "_openings.json"
    folder = ctx.params["output_folder"]
    try:
        os.makedirs(folder, exist_ok=True)
        exporters.write_file("fbx", objects, os.path.join(folder, file_name), "RELATIVE")
        covered = {o.get("plynth_collision_for") for o in objects if o.get("plynth_kind") == "collision"}
        entries = [describe(piece, covered) for piece in pieces]
        for entry in entries:
            if entry["mesh"] in stills:
                entry["still"] = describe_still(stills[entry["mesh"]], covered)
        for entry, piece in zip(entries, pieces):
            if piece.get(glass_rules.GLASS_ONLY_MARK):
                entry["glass_only"] = True
        _, order = rooms.table(ctx)
        text = json.dumps({"format": SIDECAR_FORMAT, "version": SIDECAR_VERSION, "unit": "m", "file": file_name,
                           "pieces": entries, "rooms": order}, indent=2) + "\n"
        with open(os.path.join(folder, data_name), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (file_name, error))
    ctx.state["openings_output"] = {"file": file_name, "data": data_name, "pieces": len(pieces),
                                    "triangles": sum(e["triangles"] for e in entries)}
    drop_hulls(ctx)


EXPORT_STEPS.register("opening_pieces", Step(SPLIT_ORDER, "Making the doors and windows that open", split))
EXPORT_STEPS.register("opening_pieces_apart", Step(APART_ORDER, "Keeping the moving pieces apart", set_apart))
EXPORT_STEPS.register("opening_pivots", Step(PIVOT_ORDER, "Putting each moving piece's pivot on its hinge",
                                             set_pivots))
EXPORT_STEPS.register("write_openings", Step(WRITE_ORDER, "Writing the moving pieces", write))
