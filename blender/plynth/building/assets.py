import json
import os
import re

import bpy
from mathutils import Matrix

from . import Step, count, material_names, materials, report
from .loose_parts import mesh_needs_viewer_fix
from .. import meshes, shading
from ..registry import BUILD_STEPS

ORDER = 60


# Appends every asset the items use once, then places each item as an instance of its asset collection, or as a
# real copy of its objects when it has its own materials or hidden parts. The appended collections stay out of
# the scene. An asset that cannot be loaded leaves out its items and each one is reported at its marker.
def run(ctx):
    ctx.state["asset_uv_maps"] = {}
    loaded = {}
    failed = {}
    for asset in ctx.params["assets"]:
        collection, why = load_asset(asset)
        if collection is None:
            failed[asset["id"]] = why
        else:
            loaded[asset["id"]] = collection
    ctx.state["asset_collections"] = loaded
    ctx.state["asset_hulls"] = {asset["id"]: load_hulls(asset) for asset in ctx.params["assets"]
                                if asset["id"] in loaded}
    ctx.state["asset_materials"] = [entry for asset in ctx.params["assets"] if asset["id"] in loaded
                                    for entry in prepare_materials(ctx, asset, loaded[asset["id"]])]
    for floor in ctx.params["floors"]:
        for item in floor["items"]:
            collection = loaded.get(item["asset"])
            if collection is None:
                why = failed.get(item["asset"], "The asset is not in the job.")
                report(ctx, "asset_load_failed", "error", "The asset %s could not be loaded: %s" % (item["asset"], why),
                       floor["id"], item["id"])
                continue
            if item.get("materials") or item.get("hidden_parts"):
                place_copy(ctx, floor, item, collection)
            else:
                place(ctx, floor, item, collection)
            count(ctx, "items")
        place_railing_assets(ctx, floor, loaded, failed)


# Gives every material of an appended asset that the job lists the image maps of the job, so each one has image
# nodes with absolute full size paths whatever the asset file held. The appended material may carry a number
# suffix when another asset had the same name, so each is matched by its asset's own name, which the entry keeps as
# source_name. Returns one entry for the materials file per material.
def prepare_materials(ctx, asset, collection):
    wanted = {entry["name"]: entry["maps"] for entry in asset.get("materials", [])}
    by_name = {entry["name"]: entry for entry in asset.get("materials", [])}
    glows = {glow["slot"]: glow for glow in asset.get("glows", [])}
    found = []
    for obj in collection.all_objects:
        if obj.type != "MESH":
            continue
        for mat in obj.data.materials:
            if mat is not None and mat not in found:
                found.append(mat)
    entries = []
    # An asset cleaned before its maps were moved into the first UV map names the UV map of a material. The same
    # move is made here, so the build, the exports and the engines all read the first UV map.
    named = {}
    for mat in found:
        name = listed_name(mat, wanted)
        if name is not None:
            named[mat.name] = wanted[name].get("uv_map") or by_name[name].get("uv_map") or None
    first_uv_maps(collection.all_objects, named)
    for mat in found:
        name = listed_name(mat, wanted)
        if name is None:
            continue
        maps = {k: (v.replace("\\", "/") if v else None) for k, v in wanted[name].items() if k != "uv_map"}
        ctx.state["asset_uv_maps"][(asset["id"], name)] = None
        values = by_name[name].get("surface")
        try:
            shading.apply_maps(mat, maps, None, values)
        except shading.MapError as error:
            report(ctx, "material_failed", "warning", "The material %s of asset %s could not be loaded: %s" % (
                name, asset["id"], error), None, None)
            continue
        listed = {"name": mat.name, "source_name": source_name(mat), "material": None, "surface": None,
                  "asset": asset["id"], "maps": maps, "alpha_mode": "blend" if maps.get("opacity") else "opaque"}
        add_source_surface(listed, mat, by_name[name])
        materials.add_extra_values(listed, maps, values)
        glow = glows.get(name)
        if glow:
            make_glow(mat, glow)
            listed["emission"] = materials.emission_of((glow["colour"], glow["strength"]))
        materials.mark_glass(listed, mat)
        entries.append(listed)
    return entries


# Carries what the asset's model file said about a material into its materials file entry: "two_sided" when it
# shows both sides (the material then keeps both sides in Blender too), and for a material with an opacity map
# "alpha_source" ("mask" or "blend") with the "alpha_cutoff" a mask is cut at.
def add_source_surface(listed, mat, entry):
    if entry.get("two_sided"):
        mat.use_backface_culling = False
        listed["two_sided"] = True
    if entry.get("alpha_mode") in ("mask", "blend") and listed["maps"].get("opacity"):
        listed["alpha_source"] = entry["alpha_mode"]
        if entry["alpha_mode"] == "mask" and entry.get("alpha_cutoff") is not None:
            listed["alpha_cutoff"] = float(entry["alpha_cutoff"])


# Moves the UV map each named material's pictures are laid out in into the first UV map of the objects' meshes, on
# the faces of that material. named is {material name: UV map name or None}.
def first_uv_maps(objects, named):
    meshes.unify_object_uv_maps(objects, named)


# Makes a material glow with its colour at its strength (a lamp asset's glow of the job, issue 291): the emission of its
# principled shader, so the bulb, tube or diffuser of the asset looks lit in the 3D view and renders, and the export
# carries the glow to the engine.
def make_glow(mat, glow):
    shader = next((node for node in mat.node_tree.nodes if node.type == "BSDF_PRINCIPLED"), None)
    if shader is None:
        return
    colour = glow["colour"]
    shader.inputs["Emission Color"].default_value = (float(colour[0]), float(colour[1]), float(colour[2]), 1.0)
    shader.inputs["Emission Strength"].default_value = float(glow["strength"])


# The name each appended asset material has in its own blend file, by the material's pointer. Blender adds .001 to a
# name the scene already has, so the name in the scene can differ from the asset's own; the asset's own name is what
# the library lists the material's maps under, and X and X.001 are two materials of their own (issue 284).
SOURCE_NAMES = {}


# Notes the asset's own name of every material just appended and drops the materials no object uses, which were only
# appended to learn their names.
def note_source_names(names, appended):
    for name, mat in zip(names, appended):
        if mat is None:
            continue
        if mat.users == 0:
            bpy.data.materials.remove(mat)
            continue
        SOURCE_NAMES[mat.as_pointer()] = name


# Returns the name a material has in its asset's own blend file, or its name in the scene when it came from no asset.
def source_name(mat):
    return SOURCE_NAMES.get(mat.as_pointer(), mat.name)


# Returns the name of the job's list a material stands for: its asset's own name when the list has it, else that name
# without Blender's number, for a list made before names kept their number. None when the list has neither.
def listed_name(mat, wanted):
    return material_names.listed(source_name(mat), wanted)


# Appends the collection of one asset from its blend file and makes its meshes safe for the 3D view, which an
# asset imported before that cleanup may still need. A mesh that is already safe is only checked with bulk reads,
# not copied into a bmesh. Returns the collection and an empty reason, or None and
# the reason.
def load_asset(asset):
    path = asset["blend_file"]
    if not os.path.isfile(path):
        return None, "%s does not exist." % os.path.basename(path)
    try:
        with bpy.data.libraries.load(path, link=False, relative=False) as (source, target):
            if asset["collection"] not in source.collections:
                return None, "it has no collection named %s." % asset["collection"]
            target.collections = [asset["collection"]]
            names = list(source.materials)
            # A copy: Blender puts the loaded materials into the list it was given, in place of the names.
            target.materials = list(names)
    except Exception as error:
        return None, str(error)
    collection = target.collections[0]
    if collection is None:
        return None, "the collection could not be appended."
    note_source_names(names, target.materials)
    done = set()
    for obj in collection.all_objects:
        if obj.type == "MESH" and obj.data.name not in done:
            done.add(obj.data.name)
            if mesh_needs_viewer_fix(obj.data):
                meshes.make_viewer_safe(obj.data)
    return collection, ""


# Returns the collision an asset's own model file brought, which the cleanup keeps in its blend file in a
# collection named <collection>_collision that is in no scene: each hull's corners and faces in the asset's own
# space, in the form the hull cache keeps. Nothing of it stays loaded. An asset without one gives an empty list.
def load_hulls(asset):
    name = asset["collection"] + "_collision"
    try:
        with bpy.data.libraries.load(asset["blend_file"], link=False, relative=False) as (source, target):
            if name not in source.collections:
                return []
            target.collections = [name]
    except Exception:
        return []
    holder = target.collections[0]
    if holder is None:
        return []
    found = []
    for obj in sorted(holder.all_objects, key=lambda o: o.name):
        if obj.type != "MESH" or not obj.data.polygons:
            continue
        mesh = obj.data
        mesh.transform(Matrix.Translation(-holder.instance_offset) @ obj.matrix_world)
        found.append({"vertices": [[float(c) for c in v.co] for v in mesh.vertices],
                      "faces": [[int(i) for i in p.vertices] for p in mesh.polygons]})
    for obj in list(holder.all_objects):
        mesh = obj.data if obj.type == "MESH" else None
        bpy.data.objects.remove(obj, do_unlink=True)
        if mesh is not None and mesh.users == 0:
            bpy.data.meshes.remove(mesh)
    bpy.data.collections.remove(holder)
    return found


# Places the posts and panels of the railings that use catalog assets, each as an instance of its asset's
# collection like an opening asset: pivot at the location, turned about Z, scaled along its own axes. One asset
# that did not load is reported once for the railing and the style's own pieces stay, as core planned them.
def place_railing_assets(ctx, floor, loaded, failed):
    reported = set()
    for entry in floor.get("railing_assets", []):
        collection = loaded.get(entry["asset"])
        if collection is None:
            key = (entry["railing"], entry["asset"])
            if key not in reported:
                reported.add(key)
                why = failed.get(entry["asset"], "The asset is not in the job.")
                report(ctx, "asset_load_failed", "error", "The asset %s of railing %s could not be loaded: %s" % (
                    entry["asset"], entry["railing"], why), floor["id"], entry["railing"])
            continue
        empty = bpy.data.objects.new(entry["object"], None)
        empty.empty_display_type = "PLAIN_AXES"
        empty.empty_display_size = 0.1
        empty.instance_type = "COLLECTION"
        empty.instance_collection = collection
        empty.location = tuple(entry["location"])
        empty.rotation_euler = (0.0, 0.0, entry["rotation_z"])
        empty.scale = tuple(entry["scale"])
        empty["plynth_id"] = entry["railing"]
        empty["plynth_kind"] = "railing"
        empty["plynth_asset"] = entry["asset"]
        empty["plynth_role"] = entry["role"]
        ctx.state["collections"][floor["id"]].objects.link(empty)


# The turn of an item from the job: tilted about its own x then y, then turned about Z. rotation_x and rotation_y are
# left out of the job for an upright item.
def item_rotation(item):
    return (item.get("rotation_x", 0.0), item.get("rotation_y", 0.0), item["rotation_z"])


# The scale of an item along its asset's own axes, from the job. The job leaves it out for an item at its library size.
def item_scale(item):
    return tuple(item.get("scale", (1.0, 1.0, 1.0)))


# Makes the instance empty of one item in the floor collection at the placement from the job.
def place(ctx, floor, item, collection):
    empty = bpy.data.objects.new("%s_%s" % (item["asset"], item["id"]), None)
    empty.empty_display_type = "PLAIN_AXES"
    empty.empty_display_size = 0.1
    empty.instance_type = "COLLECTION"
    empty.instance_collection = collection
    empty.location = tuple(item["location"])
    empty.rotation_euler = item_rotation(item)
    empty.scale = item_scale(item)
    empty["plynth_id"] = item["id"]
    empty["plynth_kind"] = "item"
    empty["plynth_asset"] = item["asset"]
    ctx.state["collections"][floor["id"]].objects.link(empty)


# Returns a name without the number Blender adds to a repeated name.
def plain_name(name):
    return re.sub(r"\.\d{3}$", "", name)


# Makes one item with its own look as a real mesh instead of an instance: a copy of the asset's objects without
# the hidden parts, joined into one object named like the instance empty would be, with the library material of
# each listed slot on every face of that slot. A slot whose material is missing keeps the asset's own material.
# The mesh takes the empty's place, name, kind and plan id, so collision and export treat it like any item.
def place_copy(ctx, floor, item, collection):
    joined = copy_asset(ctx, floor, item["asset"], collection, "%s_%s" % (item["asset"], item["id"]),
                        item.get("hidden_parts", []), item.get("materials", []))
    joined.location = tuple(item["location"])
    joined.rotation_euler = item_rotation(item)
    joined.scale = item_scale(item)
    joined["plynth_id"] = item["id"]
    joined["plynth_kind"] = "item"
    joined["plynth_asset"] = item["asset"]


# Makes the real copy of an asset's objects without the hidden parts, joined into one object with the given name
# in the floor's collection, and puts the library material of each listed slot on its faces. Returns the object,
# an empty when nothing is left. Placing it and tagging it is left to the caller. Used for items and stairs.
def copy_asset(ctx, floor, asset_id, collection, name, hidden_parts, entries):
    hidden = {plain_name(part) for part in hidden_parts}
    overrides = {}
    for entry in entries:
        if entry.get("material"):
            overrides[entry["slot"]] = materials.item_slot_material(ctx, asset_id, entry)
    shift = Matrix.Translation(-collection.instance_offset)
    parts = []
    for source in sorted(collection.all_objects, key=lambda o: o.name):
        if source.type != "MESH" or plain_name(source.name) in hidden:
            continue
        mesh = source.data.copy()
        matrix = shift @ source.matrix_world
        meshes.transform_mesh(mesh, matrix)
        for index, mat in enumerate(mesh.materials):
            slot = listed_name(mat, overrides) if mat is not None else None
            if slot is not None and overrides[slot] is not None:
                mesh.materials[index] = overrides[slot]
        parts.append(bpy.data.objects.new(source.name, mesh))
    target = ctx.state["collections"][floor["id"]]
    for part in parts:
        target.objects.link(part)
    if not parts:
        joined = bpy.data.objects.new(name, None)
        joined.empty_display_size = 0.1
        target.objects.link(joined)
    else:
        joined = parts[0]
        if len(parts) > 1:
            with bpy.context.temp_override(active_object=joined, object=joined, selected_objects=parts,
                                           selected_editable_objects=parts):
                bpy.ops.object.join()
        joined.name = name
        joined.data.name = name
        ctx.state.setdefault("item_objects", []).append(
            {"name": joined.name, "slots": [m.name if m else "" for m in joined.data.materials]})
        joined["plynth_variant_hidden"] = json.dumps(sorted(hidden_parts))
        joined["plynth_variant_materials"] = json.dumps(
            sorted([entry["slot"], entry["material"]] for entry in entries if entry.get("material")))
    return joined


BUILD_STEPS.register("assets", Step(ORDER, "Placing furniture", run))
