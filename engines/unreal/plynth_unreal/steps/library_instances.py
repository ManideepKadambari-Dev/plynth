import re
import time

from .. import instance_plan, library_manifest, light_scale, link_bundle, mesh_settings, ue
from ..master import TAG_SHADING_MODE
from ..registry import step
from . import instances
from .library_meshes import asset_folder, freed_at_times


# Makes the material instances of each library asset, MI_<key>, in the asset's own folder, with the master as parent
# and the textures of Library/Textures, then puts them on the slots of the library meshes together with the Nanite
# setting library_meshes noted, so a mesh is built again only when that setting
# changed. Meshes are saved and freed a few at a time. An instance the user changed is left as it is. Nothing
# is deleted.
@step("library_instances", 75, "material_failed",
      applies=lambda ctx: ctx.job["library"] is not None and ctx.pack and ctx.send_parts())
def run(ctx):
    started = time.monotonic()
    ctx.texture_cache = {}
    made = {}
    for entry in ctx.library_docs:
        item = entry["item"]
        if item not in ctx.library["assets"]:
            continue
        folder = asset_folder(ctx, item)
        keys = {}
        for material in entry["doc"]["materials"]:
            instance = make_instance(ctx, item, folder, material, entry["texture_assets"])
            keys[material["key"]] = instance
        slots = dict((slot_key(slot["slot"]), slot["material"]) for slot in entry["doc"]["slots"])
        entries = dict((material["key"], material) for material in entry["doc"]["materials"])
        made[(item["id"], item["variant"])] = (keys, slots, entries)
    ctx.texture_cache = None
    instances_done = time.monotonic()
    waiting = getattr(ctx, "library_nanite", {})
    ctx.library_slot_plans = {}
    done = []
    for (asset_id, variant, mesh_name), path in ctx.library_meshes.items():
        keys, slots, entries = made.get((asset_id, variant), ({}, {}, {}))
        mesh = ue.load(path)
        nanite_changed = mesh is not None and path in waiting and mesh_settings.set_nanite(mesh, waiting[path], apply=False)
        put_on_slots(ctx, mesh, keys, slots, nanite_changed)
        ctx.library_slot_plans[path] = {"keys": keys, "slots": slots, "entries": entries}
        mesh = None
        done = freed_at_times(done, path)
    link_bundle.save_and_free(done)
    ue.log("instance times: %s" % ", ".join("%s %.1f s" % (k, v) for k, v in instances.TIMES.items()))
    ue.log("library instances: %.1f s making the material instances, %.1f s putting them on %d meshes" % (
        instances_done - started, time.monotonic() - instances_done, len(ctx.library_meshes)))


# Returns the form a slot name is looked up by: lower case, with every character the engine does not keep in a slot
# name as "_", so a file's "flowerBox.001" and the engine's "flowerBox_001" are the same slot.
def slot_key(name):
    return re.sub(r"[^a-z0-9_]", "_", str(name or "").lower())


# Makes or updates one material instance of a library asset and returns it. A slot that shows a library material gets
# that material's shared instance; any other material gets MI_<asset>_<material> in the asset's own folder. The glow of
# a lamp's bulb follows the send's light scale (issue 290).
def make_instance(ctx, item, folder, material, texture_assets):
    glow = (material.get("settings") or {}).get("emissive")
    scale = light_scale.glow_scale(ctx) if isinstance(glow, dict) and glow.get("follows_lights") else 1.0
    wanted = instance_plan.plan(material, texture_assets, glow_scale=scale)
    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)
    return instances.build(ctx, material, wanted, parent, mode, (folder, "asset:" + item["id"]))


# Puts the instance of each slot on a library mesh in one edit, so the engine builds the mesh once and not once for
# each slot (issue 175). A slot that holds a material of the user's own is left alone. With build set the mesh is
# built even when no slot changed, for a setting that waits for it.
def put_on_slots(ctx, mesh, keys, slots, build=False):
    if mesh is None:
        return
    entries = list(mesh.get_editor_property("static_materials"))
    changed = []
    for index, slot in enumerate(entries):
        current = ue.try_get(slot, "material_interface")
        if current is not None and not own_or_default(current):
            continue
        for name in ue.try_get(slot, "material_slot_name", ""), ue.try_get(slot, "imported_material_slot_name", ""):
            key = slots.get(slot_key(name))
            if key is not None and key in keys:
                if current != keys[key]:
                    changed.append((index, keys[key]))
                break
    if not changed:
        if build:
            mesh_settings.apply_changes(mesh)
        return
    if not build and link_bundle.set_materials(mesh, changed):
        return
    if not set_all(mesh, entries, changed):
        for index, material in changed:
            mesh.set_material(index, material)


# Gives the slots their new materials and sets the whole list at once, filling an empty slot name the way the
# engine's own set_material does. Returns False when this engine does not take the list.
def set_all(mesh, entries, changed):
    try:
        for index, material in changed:
            slot = entries[index]
            slot.set_editor_property("material_interface", material)
            if not slot_name(slot, "material_slot_name"):
                slot.set_editor_property("material_slot_name", material.get_name())
            if not slot_name(slot, "imported_material_slot_name"):
                slot.set_editor_property("imported_material_slot_name", unique_name(entries, index, material.get_name()))
        mesh.set_editor_property("static_materials", entries)
        return True
    except Exception as error:
        ue.warn("could not set the slots of %s at once (%s), setting each" % (mesh.get_name(), error))
        return False


# Returns the text of a slot's name, empty when it has none.
def slot_name(slot, prop):
    value = str(ue.try_get(slot, prop, "") or "")
    return "" if value == "None" else value


# Returns the name with _1, _2 and so on added until no other slot's imported name is the same.
def unique_name(entries, index, name):
    taken = set(slot_name(slot, "imported_material_slot_name") for other, slot in enumerate(entries) if other != index)
    found = name
    count = 0
    while found in taken:
        count += 1
        found = "%s_%d" % (name, count)
    return found


# True for the engine's default material or a material Plynth made for the library.
def own_or_default(material):
    path = ue.package_path(material.get_path_name())
    return path.startswith("/Engine/") or ue.get_tag(material, library_manifest.TAG_LIBRARY) != ""
