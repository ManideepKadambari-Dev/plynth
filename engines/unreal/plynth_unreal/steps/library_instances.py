from .. import instance_plan, library_manifest, ue
from ..master import TAG_SHADING_MODE
from ..registry import step
from . import instances
from .library_meshes import asset_folder


# Makes the material instances of each library asset, MI_<key>, in the asset's own folder, with the master as parent
# and the textures of Library/Textures, then puts them on the slots of the library meshes. An instance the user
# changed is left as it is. Nothing is deleted.
@step("library_instances", 75, "material_failed",
      applies=lambda ctx: ctx.job["library"] is not None and ctx.pack and ctx.send_parts())
def run(ctx):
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
        slots = dict((slot["slot"].lower(), slot["material"]) for slot in entry["doc"]["slots"])
        made[(item["id"], item["variant"])] = (keys, slots)
    for (asset_id, variant, mesh_name), path in ctx.library_meshes.items():
        keys, slots = made.get((asset_id, variant), ({}, {}))
        put_on_slots(ctx, ue.load(path), keys, slots)


# Makes or updates one material instance of a library asset and returns it. A slot that shows a library material gets
# that material's shared instance; any other material gets MI_<asset>_<material> in the asset's own folder.
def make_instance(ctx, item, folder, material, texture_assets):
    wanted = instance_plan.plan(material, texture_assets)
    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)
    return instances.build(ctx, material, wanted, parent, mode, (folder, "asset:" + item["id"]))


# Puts the instance of each slot on a library mesh. A slot that holds a material of the user's own is left alone.
def put_on_slots(ctx, mesh, keys, slots):
    if mesh is None:
        return
    for index, slot in enumerate(mesh.get_editor_property("static_materials")):
        current = ue.try_get(slot, "material_interface")
        if current is not None and not own_or_default(current):
            continue
        for name in ue.try_get(slot, "material_slot_name", ""), ue.try_get(slot, "imported_material_slot_name", ""):
            key = slots.get(str(name or "").lower())
            if key is not None and key in keys:
                if current != keys[key]:
                    mesh.set_material(index, keys[key])
                break


# True for the engine's default material or a material Plynth made for the library.
def own_or_default(material):
    path = ue.package_path(material.get_path_name())
    return path.startswith("/Engine/") or ue.get_tag(material, library_manifest.TAG_LIBRARY) != ""
