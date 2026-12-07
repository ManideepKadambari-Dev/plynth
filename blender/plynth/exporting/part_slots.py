import bpy
import numpy as np

from . import Step
from .groups import is_standalone
from .part_rules import effective_sides, index_entries, missing_attributes, dominant_slot, pick
from ..registry import EXPORT_STEPS

ORDER = 25
BASE_PROPERTY = "plynth_base_slot"


# Reads one integer face attribute of a mesh as a list, or returns None when the mesh has none.
def read_face_ints(mesh, name):
    attribute = mesh.attributes.get(name)
    if attribute is None or attribute.domain != "FACE" or attribute.data_type != "INT":
        return None
    values = np.zeros(len(mesh.polygons), dtype=np.int32)
    attribute.data.foreach_get("value", values)
    return values.tolist()


# Turns face indexes into names through the list an object keeps beside them, -1 and unknown indexes into None.
def names_of(indexes, names):
    if indexes is None or names is None:
        return []
    names = list(names)
    return [names[i] if 0 <= i < len(names) else None for i in indexes]


# Reads what the rules need of every face of an object: wall, side word, opening, roof face and shared slot. A
# slot number past the last slot reads as the last slot, the one Blender shows the face with, so it never turns
# into an empty slot when the slots are written again.
def read_faces(obj):
    mesh = obj.data
    count = len(mesh.polygons)
    nothing = [None] * count
    walls = names_of(read_face_ints(mesh, "plynth_wall"), obj.get("plynth_walls")) or nothing
    rooms = names_of(read_face_ints(mesh, "plynth_room"), obj.get("plynth_rooms")) or nothing
    codes = read_face_ints(mesh, "plynth_side") or [-1] * count
    openings = names_of(read_face_ints(mesh, "plynth_opening"), obj.get("plynth_openings")) or nothing
    roof_faces = read_face_ints(mesh, "plynth_roof_face") or nothing
    slots = []
    indexes = np.zeros(count, dtype=np.int64)
    if count:
        mesh.polygons.foreach_get("material_index", indexes)
    indexes = np.clip(indexes, 0, max(len(mesh.materials) - 1, 0))
    for index in indexes.tolist():
        material = mesh.materials[index] if index < len(mesh.materials) else None
        slots.append(material.name if material is not None else "")
    areas = np.zeros(count, dtype=np.float64)
    if count:
        mesh.polygons.foreach_get("area", areas)
    return {"walls": walls, "sides": effective_sides(walls, codes, rooms), "openings": openings,
            "roof_faces": roof_faces, "slots": slots, "areas": areas.tolist(), "indexes": indexes.tolist()}


# Makes the copy of a shared slot's material that a part slot shows. The copy keeps the images and every custom
# property, and holds the shared slot's name in plynth_base_slot. A material that already has the part slot's
# name is moved aside first.
def make_copy(base, name):
    copy = base.copy()
    taken = bpy.data.materials.get(name)
    if taken is not None and taken != copy:
        taken.name = name + "_shared"
    copy.name = name
    copy[BASE_PROPERTY] = base.name
    return copy


# Gives one object its part slots: each face takes the first entry that matches it, the entry's slot shows a copy
# of the material of the shared slot most of its faces had, and the object's slots end up in name order with the
# shared slots no face uses any more left out. Returns the copies made as (name, base slot name, object name),
# how many faces kept a shared slot and the face attributes the object lacks.
def split_object(obj, entries, copies):
    mesh = obj.data
    lacking = missing_attributes(entries, set(mesh.attributes.keys()))
    if not len(mesh.polygons):
        return [], 0, lacking
    faces = read_faces(obj)
    lookup = index_entries(entries)
    material_of = {m.name: m for m in mesh.materials if m is not None}
    chosen = [pick(lookup, faces["walls"][i], faces["sides"][i], faces["openings"][i], faces["roof_faces"][i],
                   faces["slots"][i]) for i in range(len(mesh.polygons))]
    made = []
    final = []
    for entry_index, entry in enumerate(entries):
        take = [i for i, c in enumerate(chosen) if c == entry_index]
        if not take:
            continue
        base_name = dominant_slot([faces["slots"][i] for i in take], [faces["areas"][i] for i in take])
        base = material_of.get(base_name)
        if base is None:
            continue
        if entry["name"] not in copies:
            copies[entry["name"]] = make_copy(base, entry["name"])
        made.append((entry["name"], base.name, obj.name))
        for i in take:
            final.append((i, copies[entry["name"]]))
    replaced = dict(final)
    kept = 0
    keys = []
    for i in range(len(mesh.polygons)):
        material = replaced.get(i)
        if material is None:
            kept += 1
            index = faces["indexes"][i]
            material = mesh.materials[index] if index < len(mesh.materials) else None
        keys.append(material)
    by_name = {(m.name if m is not None else ""): m for m in keys}
    order = [by_name[key] for key in sorted(by_name)]
    position = {(m.name if m is not None else ""): number for number, m in enumerate(order)}
    indexes = np.array([position[m.name if m is not None else ""] for m in keys], dtype=np.int32)
    mesh.materials.clear()
    for material in order:
        mesh.materials.append(material)
    mesh.polygons.foreach_set("material_index", indexes)
    mesh.update()
    return made, kept, lacking


# Gives every object the job's part_slots name its own material slots, a copy of the shared slot's material
# for each part slot, in both profiles. An object of an older building.blend that lacks the face attributes keeps
# its shared slots where it cannot tell the faces apart, and the part_slots check warns. Runs before the
# materials are named, so the copies are named like any other material afterwards. An object made from a catalog
# asset (an asset stair) keeps its own slots whatever the job lists.
def run(ctx):
    ctx.state["part_slot_copies"] = {}
    ctx.state["part_slot_made"] = []
    ctx.state["part_slot_objects"] = []
    entries = ctx.params.get("part_slots") or []
    if not entries:
        return
    by_object = {}
    for entry in entries:
        by_object.setdefault(entry["object"], []).append(entry)
    meshes = {o.name: o for o in ctx.state["meshes"]}
    for name in sorted(by_object):
        obj = meshes.get(name)
        if obj is None or obj.type != "MESH" or obj.get("plynth_asset"):
            continue
        made, kept, lacking = split_object(obj, by_object[name], ctx.state["part_slot_copies"])
        ctx.state["part_slot_made"].extend(made)
        ctx.state["part_slot_objects"].append({"object": name, "kind": obj.get("plynth_kind"), "kept": kept,
                                               "lacking": lacking})


# Returns the job result's part_slots list: each part slot that got a face, its shared slot and the exported
# mesh that holds it (the first mesh of the group's floors that has a face of it for the unreal profile), in name
# order. Kit pieces and instance meshes never hold a part slot.
def report(ctx):
    holder = {}
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH" or is_standalone(obj):
            continue
        for material in obj.data.materials:
            if material is not None:
                holder.setdefault(material.name, obj.name)
    found = []
    for name, base, _ in sorted(ctx.state.get("part_slot_made", [])):
        if name in holder:
            found.append({"name": name, "base": base, "object": holder[name]})
    return found


EXPORT_STEPS.register("part_slots", Step(ORDER, "Giving every part its own material slot", run))
