import json

import bmesh
import bpy
import numpy as np

from . import COLLISION_KIND, mesh_hash
from . import shape_rules as rules
from .. import scene

PART_ATTRIBUTE = "plynth_part"


# Returns the name of every material slot of an object, "" for an empty slot.
def slot_names(obj):
    return [m.name if m is not None else "" for m in obj.data.materials]


# Returns the material index of every face of a mesh as a list.
def face_indexes(mesh):
    indexes = np.zeros(len(mesh.polygons), dtype=np.int32)
    if len(mesh.polygons):
        mesh.polygons.foreach_get("material_index", indexes)
    return indexes


# Returns the names of the slots that at least one face of the object uses, in name order.
def used_slots(obj):
    names = slot_names(obj)
    return sorted({names[i] if 0 <= i < len(names) else "" for i in face_indexes(obj.data).tolist()})


# Returns the world space height of the middle of an object's box, or 0 for an object with no vertices.
def centre_height(obj):
    bounds = scene.world_bounds([obj])
    return (bounds[0][2] + bounds[1][2]) / 2.0 if bounds else 0.0


# Gives every face of each part its part number in an integer face attribute, so after the parts are joined
# and cut apart, the meshes that hold faces of a part can still be told.
def mark_parts(parts, numbers):
    for obj, number in zip(parts, numbers):
        mesh = obj.data
        attribute = mesh.attributes.get(PART_ATTRIBUTE)
        if attribute is not None:
            mesh.attributes.remove(attribute)
        attribute = mesh.attributes.new(PART_ATTRIBUTE, "INT", "FACE")
        if len(mesh.polygons):
            attribute.data.foreach_set("value", np.full(len(mesh.polygons), number, dtype=np.int32))


# Returns the set of part numbers that have a face in the mesh of an object.
def part_numbers(obj):
    attribute = obj.data.attributes.get(PART_ATTRIBUTE)
    if attribute is None or not len(obj.data.polygons):
        return set()
    values = np.zeros(len(obj.data.polygons), dtype=np.int32)
    attribute.data.foreach_get("value", values)
    return set(values.tolist())


# Takes the part number attribute off an object's mesh again.
def drop_part_marks(obj):
    attribute = obj.data.attributes.get(PART_ATTRIBUTE)
    if attribute is not None:
        obj.data.attributes.remove(attribute)


# Takes the slots no face uses out of an object and puts the rest in name order.
def tidy_slots(obj):
    mesh = obj.data
    materials = list(mesh.materials)
    if not materials or not len(mesh.polygons):
        return
    indexes = face_indexes(mesh)
    used = sorted(set(indexes.tolist()))
    keys = {i: (materials[i].name if 0 <= i < len(materials) and materials[i] is not None else "") for i in used}
    order = sorted(used, key=lambda i: (keys[i], i))
    position = {old: new for new, old in enumerate(order)}
    mapped = np.array([position[i] for i in indexes.tolist()], dtype=np.int32)
    mesh.materials.clear()
    for old in order:
        mesh.materials.append(materials[old] if 0 <= old < len(materials) else None)
    mesh.polygons.foreach_set("material_index", mapped)
    mesh.update()


# Cuts the faces whose slot is in names out of an object into a new object with the given name, in the same
# collections and with the same custom properties, and returns it. The faces leave the object. Both then hold
# only the slots their faces use. Returns None when no face or every face is taken.
def take_faces(obj, names, new_name):
    mesh = obj.data
    slots = slot_names(obj)
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.faces.ensure_lookup_table()
    chosen = {face.index for face in bm.faces
              if (slots[face.material_index] if 0 <= face.material_index < len(slots) else "") in names}
    if not chosen or len(chosen) == len(bm.faces):
        bm.free()
        return None
    other = bm.copy()
    other.faces.ensure_lookup_table()
    bmesh.ops.delete(other, geom=[f for i, f in enumerate(other.faces) if i not in chosen], context="FACES")
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index in chosen], context="FACES")
    new_mesh = mesh.copy()
    new_mesh.name = new_name
    other.to_mesh(new_mesh)
    other.free()
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    new_mesh.update()
    taken = bpy.data.objects.new(new_name, new_mesh)
    for collection in obj.users_collection:
        collection.objects.link(taken)
    for key in obj.keys():
        if key.startswith("plynth_"):
            taken[key] = obj[key]
    tidy_slots(obj)
    tidy_slots(taken)
    return taken


# Splits the faces that show a translucent slot out of an object into a mesh named glass_name. Returns
# (the object with the other faces or None, the glass object or None). An object whose every face is translucent
# is renamed to glass_name and returned as the glass; an object with none is returned as it is.
def split_translucent(obj, translucent, glass_name):
    shown = set(used_slots(obj)) & set(translucent)
    if not shown:
        return obj, None
    glass = take_faces(obj, shown, glass_name)
    if glass is not None:
        return obj, glass
    obj.name = glass_name
    obj.data.name = glass_name
    return None, obj


# Cuts an object that has more slots than limit into objects of at most limit slots, slots in name order: the
# first keeps the name, the next ones get _2, _3 and so on from namer, which returns a free name for a wanted
# one. Returns the objects in order. A limit of zero or less changes nothing.
def cut_slots(obj, limit, namer):
    chunks = rules.chunk_slots(used_slots(obj), limit)
    found = [obj]
    for number, chunk in enumerate(chunks[1:], start=2):
        piece = take_faces(obj, set(chunk), namer(rules.part_name(obj.name, number)))
        if piece is not None:
            found.append(piece)
    return found


# Describes one mesh object for the output: its name, the slots it has, its triangles and whether a slot of it is
# translucent. With covered, the names of the meshes that have collision meshes, it also gives what an engine needs to
# tell meshes apart (Unreal 2.0): the hash of the mesh data, its slot names in slot order and its collision word, the one
# a part model keeps in plynth_collision_kind or "ucx" for a mesh with collision meshes, else "none". A mesh of a
# building with the inside apart also says its zone, "inside" or "outside".
def mesh_summary(obj, translucent, covered=None):
    obj.data.calc_loop_triangles()
    slots = sorted({m.name for m in obj.data.materials if m is not None})
    found = {"name": obj.name, "slots": len(slots), "triangles": len(obj.data.loop_triangles),
             "translucent": any(name in translucent for name in slots)}
    if obj.get("plynth_zone") in ("inside", "outside"):
        found["zone"] = obj["plynth_zone"]
    if covered is not None:
        found["hash"] = mesh_hash.object_hash(obj)
        found["slot_names"] = [m.name if m is not None else "" for m in obj.data.materials]
        found["collision"] = (obj.get("plynth_collision_kind") or "ucx") if obj.name in covered else "none"
    return found


# Returns the id of the floor an object belongs to: the floor a joined mesh was marked with, else the name of the
# collection it was built in (a floor's id), or "" for an object that sits directly in the scene.
def floor_of(obj):
    marked = obj.get("plynth_floor")
    if marked:
        return str(marked)
    for collection in obj.users_collection:
        if collection != bpy.context.scene.collection:
            return collection.name
    return ""


# Counts the triangles of the parts for each floor they belong to, as {floor id: triangles}.
def floor_triangles(parts):
    found = {}
    for obj in parts:
        obj.data.calc_loop_triangles()
        floor = floor_of(obj)
        found[floor] = found.get(floor, 0) + len(obj.data.loop_triangles)
    return found


# Marks a mesh made by joining the parts with the floor they are on: the floor itself when they are all on one,
# else the triangles each floor gave it, as JSON text.
def mark_floors(joined, counts):
    if len(counts) == 1:
        joined["plynth_floor"] = next(iter(counts))
    elif counts:
        joined["plynth_floor_triangles"] = json.dumps(counts, sort_keys=True)


# Returns {floor id: triangles} for a mesh joined from several floors, scaled to the mesh's own triangles (a piece
# cut from the joined mesh keeps the mark of the whole), or {} for a mesh of one floor.
def floor_spread(obj, triangles):
    text = obj.get("plynth_floor_triangles")
    if not text:
        return {}
    counts = {floor: int(count) for floor, count in json.loads(text).items()}
    total = sum(counts.values())
    if total <= 0 or total == triangles:
        return counts
    scaled = {floor: int(round(count * triangles / total)) for floor, count in counts.items()}
    biggest = max(scaled, key=lambda floor: scaled[floor])
    scaled[biggest] += triangles - sum(scaled.values())
    return {floor: count for floor, count in scaled.items() if count > 0}


# Returns {floor id: triangles} for one mesh, from the floors it was joined from or the one floor it is on.
def floor_counts(obj):
    obj.data.calc_loop_triangles()
    triangles = len(obj.data.loop_triangles)
    return floor_spread(obj, triangles) or {floor_of(obj): triangles}


# Describes one mesh object for the performance report: its summary, the floor it belongs to ("" with
# floor_triangles when it joins several floors) and the names of its material slots, so core can count draw calls
# and the textures each floor needs. covered is as for mesh_summary.
def performance_summary(obj, translucent, covered=None):
    entry = mesh_summary(obj, translucent, covered)
    spread = floor_spread(obj, entry["triangles"])
    entry["floor"] = "" if spread else floor_of(obj)
    if spread:
        entry["floor_triangles"] = dict(sorted(spread.items()))
    entry["materials"] = sorted({m.name for m in obj.data.materials if m is not None})
    return entry


# Describes the meshes among the named objects of one written file: returns (the slots over all of them, the list
# of mesh summaries in the order the names have). Collision meshes and lights are left out. covered is as for
# mesh_summary.
def file_summary(names, translucent, covered=None):
    found = []
    for name in names:
        obj = bpy.data.objects.get(name)
        if obj is None or obj.type != "MESH" or obj.get("plynth_kind") in (COLLISION_KIND, "lod"):
            continue
        found.append(performance_summary(obj, translucent, covered))
    return sum(entry["slots"] for entry in found), found
