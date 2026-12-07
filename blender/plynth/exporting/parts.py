import json
import os

import bpy

from . import Step, pascal, sanitize, will_write
from . import part_kinds
from . import shape_rules as rules
from .groups import group_of
from .instances import (asset_meshes, list_items, matrix_rows, placement_id, placing_empties,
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


# Takes every placement of a library asset out of the scene, with shaping.parts_apart on: items, set dressing,
# door and window assets, railing assets and part assets, each also when its asset is placed only once. The
# placements are kept in ctx.state["part_records"] for the parts file, every one a slot of the asset's shared
# mesh. A placement that turns the asset inside out keeps its matrix, so the engine places the same shared mesh
# with a negative scale and the library needs no mirrored mesh. The placing empties and their world collision go;
# the engine's library supplies the mesh and its hulls. A copy of an asset with its own look, a stair or any other real mesh stays a Plynth-made part.
def run(ctx):
    ctx.state["part_records"] = []
    ctx.state["parts_output"] = None
    if not parts_apart(ctx):
        return
    bpy.context.view_layer.update()
    groups = ctx.params["groups"]
    empties = placing_empties()
    ctx.state["item_output"] = list_items(ctx, empties, set())
    usable = {}
    for empty in empties:
        kind = empty.get("plynth_kind")
        if kind == "stair" or not part_kinds.is_part(kind):
            continue
        group = group_of(groups, kind, empty.get("plynth_id") or None)
        if group is None:
            continue
        asset = empty.get("plynth_asset") or empty.instance_collection.name
        usable.setdefault(asset, []).append((empty, kind, group))
    records = {}
    for asset in sorted(usable):
        found = usable[asset]
        meshes = asset_meshes(found[0][0].instance_collection)
        triangles = 0
        for source in meshes:
            source.data.calc_loop_triangles()
            triangles += len(source.data.loop_triangles)
        base = pascal(asset) or sanitize(asset) or "Asset"
        for empty, kind, group in found:
            written_kind = part_kinds.parts_file_kind(kind)
            key = (asset, written_kind)
            if key not in records:
                records[key] = {"mesh": base, "asset": asset, "kind": written_kind,
                                "library": {"asset": asset, "variant": ""}, "mirrored": False,
                                "slots": slot_count(meshes), "triangles": triangles, "placements": []}
            records[key]["placements"].append({"id": placement_id(empty, kind), "group": group,
                                               "matrix": rules.flatten(matrix_rows(empty))})
    remove_placements([empty for found in usable.values() for empty, _, _ in found])
    for entry in records.values():
        entry["placements"].sort(key=lambda p: (p["id"] or "", p["matrix"]))
    ctx.state["part_records"] = [records[key] for key in sorted(records)]


# Writes the parts file beside the group files, when the job asks for parts apart and the files were written:
# every library placement in the form of the instances file, with the library asset of each mesh. Fills the
# job output "parts".
def write(ctx):
    if not parts_apart(ctx) or not will_write(ctx) or not ctx.state.get("written"):
        return
    file_name = shaping_of(ctx).get("parts_file")
    if not file_name or not file_name.endswith(PARTS_SUFFIX):
        return
    stem = file_name[:-len(PARTS_SUFFIX)]
    fbx = next((f["file"] for f in ctx.state["written_files"] if f.get("role") == "parts"), stem + "_Parts.fbx")
    records = ctx.state["part_records"]
    document = {"format": "plynth-export-instances", "version": 1, "building": stem, "file": fbx, "frame": FRAME,
                "meshes": records}
    target = os.path.join(ctx.params["output_folder"], file_name)
    os.makedirs(ctx.params["output_folder"], exist_ok=True)
    with open(target, "w", encoding="utf-8") as handle:
        json.dump(document, handle, indent=2)
        handle.write("\n")
    seen = sorted({(r["asset"], r["library"]["variant"]) for r in records})
    ctx.state["parts_output"] = {"file": file_name, "placements": sum(len(r["placements"]) for r in records),
                                 "assets": [{"asset": a, "variant": v, "hidden_parts": [], "materials": {}}
                                            for a, v in seen]}


EXPORT_STEPS.register("parts", Step(ORDER, "Taking the parts out of the scene", run))
EXPORT_STEPS.register("write_parts_file", Step(WRITE_ORDER, "Writing the parts file", write))
