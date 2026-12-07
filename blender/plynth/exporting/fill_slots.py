import os
import tempfile

import bpy
import numpy as np

from . import Step, unique_name
from . import textures
from .. import shading, surfaces
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 43
NEUTRAL_WORD = "Neutral"
NEUTRAL_FOLDER = "plynth_neutral_looks"
FALLBACK_SURFACE = "Generated"
# Words of an object's kind and the surface whose neutral look an empty slot of it gets, first match wins.
KIND_SURFACES = (("door", "Door"), ("window", "Frame"), ("ceiling", "Ceiling"), ("threshold", "Threshold"),
                 ("floor", "Floor"), ("roof", "Roof"), ("stair", "Stair"), ("railing", "Frame"),
                 ("slab", "Wall_Outside"), ("wall", "Wall_Inside"))


# Returns the surface whose neutral look an empty slot of the object gets, from the words of its kind.
def surface_for(obj):
    kind = str(obj.get("plynth_instance_kind") or obj.get("plynth_kind") or "").lower()
    for word, surface in KIND_SURFACES:
        if word in kind:
            return surface
    return FALLBACK_SURFACE


# Returns the material the export already has for the neutral look of a surface, or None: a slot of the build
# that shows that look and is no part slot copy.
def existing_neutral(ctx, surface):
    for final in sorted(ctx.state["materials"]):
        info = ctx.state["materials"][final]
        entry = info["entry"] or {}
        if entry.get("surface") == surface and not entry.get("material") and not entry.get("asset") \
                and not info.get("base"):
            return info["material"]
    return None


# Makes a new material with the neutral look of a surface, its constant maps written to a folder of Blender's
# temporary folder, and adds it to the export's materials like a slot without a material. Returns it.
def new_neutral(ctx, surface):
    taken = {name.lower() for name in ctx.state["materials"]} | {m.name.lower() for m in bpy.data.materials}
    name = unique_name("%s_%s" % (NEUTRAL_WORD, surface), taken)
    folder = os.path.join(bpy.app.tempdir or tempfile.gettempdir(), NEUTRAL_FOLDER, name)
    try:
        os.makedirs(folder, exist_ok=True)
        maps = shading.write_neutral_maps(folder, surface, surfaces.LOOKS[surface])
    except OSError as error:
        raise WorkerError("export_failed", "The neutral look of %s could not be written: %s" % (surface, error))
    material = bpy.data.materials.new(name)
    shading.apply_maps(material, maps)
    ctx.state["materials"][material.name] = {"material": material, "original": material.name,
                                             "entry": {"name": material.name, "surface": surface}}
    return material


# Returns the slot index of every face of a mesh as an array.
def face_slots(mesh):
    indexes = np.zeros(len(mesh.polygons), dtype=np.int32)
    if len(mesh.polygons):
        mesh.polygons.foreach_get("material_index", indexes)
    return indexes


# Fills the empty slots of one object that faces use. A face whose slot number is past the last slot is put on
# the last one, which is the slot Blender shows it with; a mesh without slots gets one. Each empty slot then shows
# the neutral material of the object's surface. Returns what was done as {"object", "slots", "faces"}, or None.
def fill_object(ctx, obj, looks, made):
    mesh = obj.data
    if mesh is None or not len(mesh.polygons):
        return None
    indexes = face_slots(mesh)
    clamped = np.clip(indexes, 0, max(len(mesh.materials) - 1, 0))
    moved = int((clamped != indexes).sum())
    empty = sorted(slot for slot in set(clamped.tolist())
                   if slot >= len(mesh.materials) or mesh.materials[slot] is None)
    if not empty and not moved:
        return None
    if mesh.library is not None:
        obj.data = mesh.copy()
        mesh = obj.data
    if not len(mesh.materials):
        mesh.materials.append(None)
    if moved:
        mesh.polygons.foreach_set("material_index", clamped.astype(np.int32))
    if not empty:
        mesh.update()
        return {"object": obj.name, "slots": [], "faces": moved}
    surface = surface_for(obj)
    if surface not in looks:
        found = existing_neutral(ctx, surface)
        if found is None:
            found = new_neutral(ctx, surface)
            made.append(found.name)
        looks[surface] = found
    for slot in empty:
        mesh.materials[slot] = looks[surface]
    mesh.update()
    faces = int(np.isin(clamped, empty).sum())
    return {"object": obj.name, "slots": [looks[surface].name] * len(empty), "faces": faces}


# Plans and, when the job writes, writes the textures of the materials this step made, the way the textures step
# does for the others, under names no earlier texture has.
def collect_textures(ctx, names):
    if not names:
        return
    subset = {name: ctx.state["materials"][name] for name in names}
    plan, missing = textures.plan_textures(subset, ctx.state["profile"].texture_prefix)
    if (ctx.params.get("shaping") or {}).get("pack_orm"):
        textures.plan_orm(subset, plan, ctx.state["profile"].texture_prefix)
    taken = {os.path.splitext(entry["name"])[0].lower() for entry in ctx.state.get("texture_plan", [])}
    for entry in plan:
        stem, extension = os.path.splitext(entry["name"])
        entry["name"] = unique_name(stem, taken) + extension
    ctx.state["texture_missing"] = list(ctx.state.get("texture_missing", [])) + missing
    ctx.state["texture_plan"] = list(ctx.state.get("texture_plan", [])) + plan
    if not ctx.params["write"]:
        return
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"])
    budget = ctx.params.get("texture_budget")
    files = []
    try:
        os.makedirs(folder, exist_ok=True)
        for entry in plan:
            size, source = textures.entry_sizes(entry, budget)
            files.append(textures.write_entry(entry, folder, size, source, ctx))
    except OSError as error:
        raise WorkerError("export_failed", "The textures could not be copied: %s" % error)
    ctx.state["textures"] = list(ctx.state.get("textures", [])) + [entry["name"] for entry in plan]
    ctx.state["texture_files"] = sorted(list(ctx.state.get("texture_files", [])) + files,
                                        key=lambda entry: entry["file"])


# Gives every empty material slot that a face of an exported mesh uses the neutral material of the object's
# surface, so no slot reaches a file or an engine without a material. A neutral material the export already
# has is used again; a new one gets its textures collected here, since the textures step has run. The materials
# check then names each slot that shows a neutral look. What was done is kept in ctx.state["filled_slots"].
def run(ctx):
    done = []
    looks = {}
    made = []
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        filled = fill_object(ctx, obj, looks, made)
        if filled is not None:
            done.append(filled)
    collect_textures(ctx, made)
    ctx.state["filled_slots"] = done


EXPORT_STEPS.register("fill_slots", Step(ORDER, "Filling empty material slots", run))
