import unreal

from .. import instance_plan, instance_state, library_manifest, ue
from ..context import value_hash
from ..errors import LinkError
from ..registry import step
from . import classes, instances
from .library_meshes import asset_folder
from .parents import GRAPH_VERSION


# Makes the material instances of each library asset, MI_<key>, in the asset's own folder, with the textures of
# Library/Textures, then puts them on the slots of the library meshes. An instance the user changed is left as it
# is. Nothing is deleted.
@step("library_instances", 75, "material_failed",
      applies=lambda ctx: ctx.job["library"] is not None and ctx.pack and ctx.send_parts())
def run(ctx):
    weathering = False
    made = {}
    for entry in ctx.library_docs:
        item = entry["item"]
        if item not in ctx.library["assets"]:
            continue
        folder = asset_folder(ctx, item)
        keys = {}
        for material in entry["doc"]["materials"]:
            instance = make_instance(ctx, item, folder, material, entry["texture_assets"], weathering)
            keys[material["key"]] = instance
        slots = dict((slot["slot"].lower(), slot["material"]) for slot in entry["doc"]["slots"])
        made[(item["id"], item["variant"])] = (keys, slots)
    for (asset_id, variant, mesh_name), path in ctx.library_meshes.items():
        keys, slots = made.get((asset_id, variant), ({}, {}))
        put_on_slots(ctx, ue.load(path), keys, slots)


# Makes or updates one material instance of a library asset and returns it.
def make_instance(ctx, item, folder, material, texture_assets, weathering):
    path = folder + "/" + instance_plan.instance_name(material)
    wanted = instance_plan.plan(material, texture_assets, weathering)
    class_name = instance_plan.class_instance_name(material)
    parent = ctx.class_instances.get(class_name)
    if parent is None:
        parent = class_instance(ctx, class_name, material["blend"])
    stamps = {}
    for parameter, name in wanted["textures"].items():
        texture = ue.load(ctx.library_textures_folder + "/" + name)
        stamps[parameter] = ue.get_tag(texture, ue.TAG_SOURCE) if texture is not None else ""
    source = value_hash("library_instance", item["key"], wanted, class_name, GRAPH_VERSION, stamps)
    instance = ue.load(path)
    if instance is not None:
        if instance_state.user_edited(ctx, instance):
            ue.warn("%s was changed after Plynth made it, so it is left as it is" % path)
            ctx.edited.append(path)
            ctx.result.asset(path, ue.kind_of(instance), "unchanged")
            return instance
        if ue.get_tag(instance, ue.TAG_SOURCE) == source and isinstance(instance, unreal.MaterialInstanceConstant):
            ctx.result.asset(path, ue.kind_of(instance), "unchanged")
            return instance
    action = "created" if instance is None else "updated"
    if instance is None:
        tools = unreal.AssetToolsHelpers.get_asset_tools()
        instance = tools.create_asset(instance_plan.instance_name(material), folder, unreal.MaterialInstanceConstant,
                                      unreal.MaterialInstanceConstantFactoryNew())
        if not isinstance(instance, unreal.MaterialInstanceConstant):
            raise LinkError("material_failed", "Unreal Engine could not make the material %s." % material["key"])
    instances.fill(ctx, instance, wanted, parent)
    ue.set_tag(instance, library_manifest.TAG_LIBRARY, "asset:" + item["id"])
    ue.set_tag(instance, ue.TAG_SOURCE, source)
    instance_state.record(instance)
    ctx.result.asset(path, ue.kind_of(instance), action)
    return instance


# Returns the class instance of a name, making it when no material of the building used its class.
def class_instance(ctx, name, blend):
    path = ctx.materials_folder + "/" + name
    existing = ue.load(path)
    if existing is None:
        ue.make_folder(ctx.materials_folder)
        existing = classes.make(ctx, name, blend)
        ctx.claim(existing, path, "created")
    ctx.class_instances[name] = existing
    return existing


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
