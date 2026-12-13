import json
import os

import bpy

from . import Step, pascal, sanitize, will_write
from . import part_glass, part_kinds, performance
from . import shape_rules as rules
from .groups import group_of
from .split_meshes import floor_of
from . import cull_rules
from .instances import (asset_extent, asset_meshes, list_items, matrix_rows, placement_id, placing_empties,
                        remove_placements)
from ..registry import EXPORT_STEPS

ORDER = 14
WRITE_ORDER = 62
PARTS_SUFFIX = "_parts.json"
FRAME = {"units": "metres", "up": "z"}


# Returns the shaping words of the job.
def shaping_of(ctx):
    return ctx.params.get("shaping") or {}


# Says whether the job asks for the parts to be apart from the shell.
def parts_apart(ctx):
    return bool(shaping_of(ctx).get("parts_apart"))


# Counts the material slots over the meshes of an asset's collection.
def slot_count(meshes):
    names = set()
    for source in meshes:
        for slot in source.material_slots:
            names.add(slot.material.name if slot.material else "")
    return len(names)


# Counts the triangles of the meshes of an asset.
def triangle_count(meshes):
    total = 0
    for source in meshes:
        source.data.calc_loop_triangles()
        total += len(source.data.loop_triangles)
    return total


# Returns the variant of a real copy of an asset from the properties the build left on it: (hidden part names,
# [(slot material name, library material id)]).
def copy_variant(obj):
    hidden = json.loads(obj.get("plynth_variant_hidden") or "[]")
    materials = [tuple(pair) for pair in json.loads(obj.get("plynth_variant_materials") or "[]")]
    return hidden, materials


# Returns every library placement of the scene as a dictionary: the object that placed it (an empty that
# instances the asset's collection, or the real copy the build made for an asset with its own look, a stair
# asset or a part asset), its asset, kind, group, hidden parts, slot materials, mesh count of slots and triangles.
# The real copies carry their variant in properties the build set (assets.copy_asset).
def library_placements(ctx, empties):
    groups = ctx.params["groups"]
    found = []
    for empty in empties:
        kind = empty.get("plynth_kind")
        if not part_kinds.is_part(kind) or kind == "stair":
            continue
        group = group_of(groups, kind, empty.get("plynth_id") or None)
        if group is None:
            continue
        meshes = asset_meshes(empty.instance_collection)
        found.append({"object": empty, "asset": empty.get("plynth_asset") or empty.instance_collection.name,
                      "kind": kind, "group": group, "hidden": [], "materials": [], "slots": slot_count(meshes),
                      "triangles": triangle_count(meshes)})
    for obj in bpy.data.objects:
        if obj.type != "MESH" or not obj.get("plynth_asset") or obj.get("plynth_generator"):
            continue
        kind = obj.get("plynth_kind")
        if obj.get("plynth_variant_hidden") is None or not part_kinds.is_part(kind):
            continue
        group = group_of(groups, kind, obj.get("plynth_id") or None)
        if group is None:
            continue
        hidden, materials = copy_variant(obj)
        obj.data.calc_loop_triangles()
        found.append({"object": obj, "asset": obj["plynth_asset"], "kind": kind, "group": group, "hidden": hidden,
                      "materials": materials, "slots": slot_count([obj]), "triangles": len(obj.data.loop_triangles)})
    return found


# Returns the largest side in metres of the asset a placing object stands for, before its placement.
def asset_size(obj):
    if obj.type == "EMPTY":
        return max(asset_extent(obj.instance_collection, asset_meshes(obj.instance_collection)))
    return max(float(side) for side in obj.dimensions)


# Takes every placement of a library asset out of the scene, with shaping.parts_apart on: items, set dressing,
# door and window assets, railing assets, stair assets and part assets, each also when its asset is placed only
# once and each also when it is a real copy with its own look. A copy's variant (its hidden parts and slot
# materials) names its own library entry: asset plus the variant name core makes from the same words. The
# placements are kept in ctx.state["part_records"] for the parts file, every one a slot of the asset's shared
# mesh. A placement that turns the asset inside out keeps its matrix, so the engine places the same shared mesh
# with a negative scale and the library needs no mirrored mesh. The placing objects and their world collision go;
# the engine's library supplies the mesh and its hulls. What has no asset stays a Plynth-made part. When the job puts
# the glass of the parts into the building's glass mesh, the glass of every placement stays in the scene as an object
# of glass (part_glass.library_glass).
def run(ctx):
    ctx.state["part_records"] = []
    ctx.state["part_performance"] = []
    ctx.state["parts_output"] = None
    if not parts_apart(ctx):
        return
    bpy.context.view_layer.update()
    empties = placing_empties()
    ctx.state["item_output"] = list_items(ctx, empties, set())
    placed = library_placements(ctx, empties)
    records = {}
    variants = {}
    facts = {}
    for entry in placed:
        variant = part_kinds.variant_name(entry["hidden"], entry["materials"])
        base = pascal(entry["asset"]) or sanitize(entry["asset"]) or "Asset"
        written_kind = part_kinds.parts_file_kind(entry["kind"])
        key = (entry["asset"], variant, written_kind)
        variants[(entry["asset"], variant)] = entry
        if key not in records:
            records[key] = {"mesh": base + ("_" + variant if variant else ""), "asset": entry["asset"],
                            "kind": written_kind, "library": {"asset": entry["asset"], "variant": variant},
                            "mirrored": False, "slots": entry["slots"], "triangles": entry["triangles"],
                            "placements": []}
        obj = entry["object"]
        if key not in facts:
            meshes = asset_meshes(obj.instance_collection) if obj.type == "EMPTY" else [obj]
            textures, unknown = performance.asset_textures(meshes)
            facts[key] = {"mesh": records[key]["mesh"], "asset": entry["asset"], "variant": variant,
                          "slots": entry["slots"], "triangles": entry["triangles"], "textures": textures,
                          "textures_unknown": unknown, "floors": []}
        facts[key]["floors"].append(floor_of(obj))
        if "cull_distance" not in records[key] and cull_rules.is_prop(entry["kind"]):
            distance = cull_rules.distance_for((ctx.params.get("cull") or {}).get("classes"), asset_size(obj))
            records[key]["cull_distance"] = distance or 0.0
        records[key]["placements"].append({"id": placement_id(obj, entry["kind"]), "group": entry["group"],
                                           "matrix": rules.flatten(matrix_rows(obj))})
    ctx.state["library_glass"] = len(part_glass.library_glass(ctx, placed))
    remove_placements([entry["object"] for entry in placed])
    for record in records.values():
        record["placements"].sort(key=lambda p: (p["id"] or "", p["matrix"]))
    for record in records.values():
        if not record.get("cull_distance"):
            record.pop("cull_distance", None)
    ctx.state["part_records"] = [records[key] for key in sorted(records)]
    ctx.state["part_performance"] = [facts[key] for key in sorted(facts)]
    ctx.state["part_variants"] = {key: {"hidden_parts": sorted(entry["hidden"]),
                                        "materials": dict(entry["materials"])}
                                  for key, entry in variants.items()}


# Writes the parts file beside the group files, when the job asks for parts apart and the files were written:
# every library placement in the form of the instances file, with the library asset of each mesh, then every part model
# (a Plynth-made part written once, "model" on its record) with its placements. Fills the job output "parts".
def write(ctx):
    if not parts_apart(ctx) or not will_write(ctx) or not ctx.state.get("written"):
        return
    file_name = shaping_of(ctx).get("parts_file")
    if not file_name or not file_name.endswith(PARTS_SUFFIX):
        return
    stem = file_name[:-len(PARTS_SUFFIX)]
    fbx = next((f["file"] for f in ctx.state["written_files"] if f.get("role") == "parts"), stem + "_Parts.fbx")
    records = ctx.state["part_records"] + ctx.state.get("part_model_records", [])
    document = {"format": "plynth-export-instances", "version": 1, "building": stem, "file": fbx, "frame": FRAME,
                "meshes": records}
    target = os.path.join(ctx.params["output_folder"], file_name)
    os.makedirs(ctx.params["output_folder"], exist_ok=True)
    with open(target, "w", encoding="utf-8") as handle:
        json.dump(document, handle, indent=2)
        handle.write("\n")
    variants = ctx.state.get("part_variants", {})
    seen = sorted({(r["asset"], r["library"]["variant"]) for r in records if "library" in r})
    ctx.state["parts_output"] = {"file": file_name, "placements": sum(len(r["placements"]) for r in records),
                                 "meshes": ctx.state.get("part_performance", []),
                                 "assets": [{"asset": a, "variant": v,
                                             "hidden_parts": variants.get((a, v), {}).get("hidden_parts", []),
                                             "materials": variants.get((a, v), {}).get("materials", {})}
                                            for a, v in seen]}


EXPORT_STEPS.register("parts", Step(ORDER, "Taking the parts out of the scene", run))
EXPORT_STEPS.register("write_parts_file", Step(WRITE_ORDER, "Writing the parts file", write))
