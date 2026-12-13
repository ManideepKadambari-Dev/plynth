import json
import os

import bmesh
import bpy
import numpy as np
from mathutils import Vector

from . import Step, file_format, mesh_hash, unique_name, will_write
from . import glass_rules, part_glass, split_meshes
from . import zone_rules as rules
from .lightmap_rules import LIGHTMAP_UV_NAME
from .lightmap_uvs import add_lightmap
from .. import meshes, scene, surfaces
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS
from .opening_pieces import export_stem

ORDER = 63
CLEAN_ORDER = 63.5
SIDECAR_FORMAT = "plynth-export-exterior"
SIDECAR_VERSION = 1
EXTERIOR_WORD = "_Exterior"
MAX_PLANE_AREA = 60.0
BACK_LOOK = ((0.03, 0.03, 0.035), 0.9, 0.0, 1.0)
COLLECTION = "PlynthExterior"
PLANE_SIDE = 5


# Returns the mesh objects the written group files hold, in file order, without collision meshes and lights.
def written_meshes(ctx):
    found = []
    seen = set()
    for entry in ctx.state["written_files"]:
        if entry.get("role"):
            continue
        for name in entry["objects"]:
            obj = bpy.data.objects.get(name)
            if obj is None or obj.type != "MESH" or obj.get("plynth_kind") == "collision" or name in seen:
                continue
            seen.add(name)
            found.append(obj)
    return found


# Returns the collection the copies live in, made when it is not there yet.
def holding_collection():
    found = bpy.data.collections.get(COLLECTION)
    if found is None:
        found = bpy.data.collections.new(COLLECTION)
        bpy.context.scene.collection.children.link(found)
    return found


# Returns the flags of a mesh's faces (1 inside), or None when it has none.
def flags_of(mesh):
    attribute = mesh.attributes.get(rules.FACE_ATTRIBUTE)
    if attribute is None or attribute.domain != "FACE":
        return None
    values = np.zeros(len(mesh.polygons), dtype=np.int32)
    if len(values):
        attribute.data.foreach_get("value", values)
    return values


# Takes the lightmap map, the leaf marks and the room map off a copy's mesh. The copies are joined, so a map they carry
# would line up with another mesh's maps by position; the joined meshes get their own again (finish_maps), and the
# outside only version carries no room map, which only the building's glass and the far version use.
def drop_own_maps(mesh):
    for name in (LIGHTMAP_UV_NAME, glass_rules.LEAF_UV, glass_rules.ROOM_UV):
        layer = mesh.uv_layers.get(name)
        if layer is not None:
            mesh.uv_layers.remove(layer)


# Gives each joined mesh its UV maps in the order of the building's files: the glass gets the leaf marks as its second
# map (all 0, as nothing swings in this version), then every mesh gets its lightmap map, unwrapped for the joined mesh.
def finish_maps(ctx, made):
    translucent = set((ctx.params.get("shaping") or {}).get("translucent_slots") or [])
    merged = glass_rules.merges(ctx.params.get("shaping") or {})
    for other in bpy.context.view_layer.objects:
        other.select_set(False)
    for obj in made:
        slots = set(split_meshes.used_slots(obj))
        if merged and slots and slots <= translucent:
            part_glass.order_glass_uvs(obj)
        if len(obj.data.polygons):
            add_lightmap(obj)


# Makes a copy of an object with its own mesh, linked into the holding collection, and keeps only its outside
# faces: nothing for an object that is inside altogether, everything for one that is outside altogether, and for
# a mixed one the faces that are not flagged inside. Returns the copy, or None when nothing is left.
def outside_copy(obj, collection):
    zone = obj.get(rules.ZONE_PROPERTY)
    if zone == rules.INSIDE:
        return None
    twin = obj.copy()
    twin.data = obj.data.copy()
    collection.objects.link(twin)
    drop_own_maps(twin.data)
    flags = None if zone == rules.OUTSIDE else flags_of(twin.data)
    if flags is not None and flags.any():
        bm = bmesh.new()
        bm.from_mesh(twin.data)
        bm.faces.ensure_lookup_table()
        doomed = [bm.faces[i] for i in np.flatnonzero(flags).tolist()]
        bmesh.ops.delete(bm, geom=doomed, context="FACES")
        bm.to_mesh(twin.data)
        bm.free()
        twin.data.update()
    if not len(twin.data.polygons):
        discard(twin)
        return None
    return twin


# Removes a copy and its mesh from the file.
def discard(twin):
    data = twin.data
    bpy.data.objects.remove(twin, do_unlink=True)
    if data.users == 0:
        bpy.data.meshes.remove(data)


# Groups the cut faces of openings (side 4) of a bmesh into tunnels: faces that share an edge are one opening.
def tunnels(bm, sides):
    cut = {face for face in bm.faces if face[sides] == rules.CUT}
    found = []
    while cut:
        start = cut.pop()
        group = [start]
        stack = [start]
        while stack:
            face = stack.pop()
            for edge in face.edges:
                for other in edge.link_faces:
                    if other in cut:
                        cut.discard(other)
                        group.append(other)
                        stack.append(other)
        found.append(group)
    return found


# Closes every opening of a copy that is open on the room side with a flat plane at the depth of the inside edge of
# the opening, so a window shows a flat back where the room was. The plane takes the slot Window_Back. Returns the
# number of planes made.
def close_openings(twin):
    mesh = twin.data
    if mesh.attributes.get("plynth_side") is None:
        return 0
    slot = surfaces.slot_index(twin, rules.BACK_SLOT)
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.faces.ensure_lookup_table()
    sides = bm.faces.layers.int.get("plynth_side")
    marks = bm.faces.layers.int.get(rules.FACE_ATTRIBUTE)
    uv = meshes.uv_layer(bm)
    made = 0
    for group in tunnels(bm, sides):
        edges = {e for face in group for e in face.edges if len(e.link_faces) == 1}
        points = {v for e in edges for v in e.verts}
        if len(points) < 3:
            continue
        axis = rules.tunnel_axis([tuple(face.normal) for face in group])
        if axis is None:
            continue
        every = {v for face in group for v in face.verts}
        depth_in = sum(v.co.x * axis[0] + v.co.y * axis[1] for v in points) / len(points)
        depth_all = sum(v.co.x * axis[0] + v.co.y * axis[1] for v in every) / len(every)
        outward = axis if depth_in < depth_all else (-axis[0], -axis[1])
        corners = rules.back_plane([tuple(v.co) for v in points], outward)
        width = (Vector(corners[1]) - Vector(corners[0])).length
        height = (Vector(corners[3]) - Vector(corners[0])).length
        if width * height > MAX_PLANE_AREA or width < 1e-4 or height < 1e-4:
            continue
        face = bm.faces.new([bm.verts.new(c) for c in corners])
        face.normal_update()
        if Vector(face.normal).dot(Vector((outward[0], outward[1], 0.0))) < 0.0:
            face.normal_flip()
        face.material_index = slot
        face[sides] = PLANE_SIDE
        if marks is not None:
            face[marks] = 0
        meshes.project_face(face, uv)
        made += 1
    if made:
        bm.normal_update()
        bm.to_mesh(mesh)
        mesh.update()
    bm.free()
    return made


# Gives the back plane material its dark neutral look the first time.
def prepare_back_material():
    fresh = bpy.data.materials.get(rules.BACK_SLOT) is None
    material = surfaces.material(rules.BACK_SLOT)
    if fresh:
        surfaces.apply_look(material, BACK_LOOK)
    return material


# Returns the description of one written mesh for the data file: name, triangles, the hash of its data, its slot
# names in slot order, whether a slot is translucent and the collision it carries (none: the version is for looking
# at from far away).
def describe(obj, translucent):
    obj.data.calc_loop_triangles()
    names = [m.name if m is not None else "" for m in obj.data.materials]
    return {"name": obj.name, "triangles": len(obj.data.loop_triangles), "hash": mesh_hash.object_hash(obj),
            "slot_names": names, "translucent": any(name in translucent for name in names), "collision": "none"}


# Joins the copies into one mesh named <prefix><stem>_Exterior, and for a profile that shapes its meshes (Unreal)
# cuts the glass into a mesh of its own and splits meshes with too many slots, as the group files are. Returns the
# meshes in file order.
def make_meshes(ctx, copies, stem):
    from .profiles import unreal
    profile = ctx.state["profile"]
    base = (profile.mesh_prefix or "") + stem + EXTERIOR_WORD
    taken = {o.name.lower() for o in bpy.data.objects if o not in copies}
    shaping = ctx.params.get("shaping") or {}
    if profile.collision:
        return unreal.make_floor_meshes(shaping, base, None, copies, "exterior", taken)
    return [unreal.join_parts(copies, unique_name(base, taken), "exterior")]


# Writes the outside only version of the building: one mesh (the glass and the meshes with too many slots in their own
# meshes for an engine that wants that) made from the outside faces of every written mesh, every opening in an outside
# wall closed with a back plane, in <stem>_Exterior.fbx and its data file <stem>_exterior.json. Runs only with
# shaping.exterior_only, and only when the group files were written. The building's own meshes are not changed.
# Fills ctx.state["exterior_output"], None otherwise.
def run(ctx):
    ctx.state["exterior_output"] = None
    shaping = ctx.params.get("shaping") or {}
    if not shaping.get("exterior_only") or not will_write(ctx) or not ctx.state.get("written"):
        return
    stem = export_stem(ctx.params)
    collection = holding_collection()
    prepare_back_material()
    copies = []
    planes = 0
    for obj in written_meshes(ctx):
        twin = outside_copy(obj, collection)
        if twin is None:
            continue
        planes += close_openings(twin)
        copies.append(twin)
    if not copies:
        raise WorkerError("export_failed", "The outside only version has no outside faces to write.")
    made = make_meshes(ctx, copies, stem)
    finish_maps(ctx, made)
    translucent = set(shaping.get("translucent_slots") or [])
    file_name = file_format.in_format(stem + EXTERIOR_WORD + ".fbx", ctx.params)
    data_name = stem + "_exterior.json"
    folder = ctx.params["output_folder"]
    entries = [describe(obj, translucent) for obj in made]
    try:
        os.makedirs(folder, exist_ok=True)
        file_format.write(ctx.params, made, os.path.join(folder, file_name))
        text = json.dumps({"format": SIDECAR_FORMAT, "version": SIDECAR_VERSION, "unit": "m", "file": file_name,
                           "back_planes": planes, "meshes": entries}, indent=2) + "\n"
        with open(os.path.join(folder, data_name), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (file_name, error))
    ctx.state["exterior_output"] = {"file": file_name, "data": data_name, "meshes": len(made),
                                    "triangles": scene.triangle_count(made), "back_planes": planes}
    ctx.state["exterior_objects"] = made


# Takes the outside only meshes and the face flags out of the scene again, so the report sees the building as it was.
def clean(ctx):
    for obj in ctx.state.get("exterior_objects", []):
        data = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        if data.users == 0:
            bpy.data.meshes.remove(data)
    ctx.state["exterior_objects"] = []
    holder = bpy.data.collections.get(COLLECTION)
    if holder is not None:
        for obj in list(holder.objects):
            discard(obj)
        bpy.data.collections.remove(holder)
    for mesh in bpy.data.meshes:
        attribute = mesh.attributes.get(rules.FACE_ATTRIBUTE)
        if attribute is not None:
            mesh.attributes.remove(attribute)


EXPORT_STEPS.register("exterior_only", Step(ORDER, "Writing the outside only version", run))
EXPORT_STEPS.register("zone_cleanup", Step(CLEAN_ORDER, "Putting the building back as it was", clean))
