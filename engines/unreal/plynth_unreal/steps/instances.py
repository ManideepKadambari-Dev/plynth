import unreal

from .. import instance_plan, instance_state, ue
from ..context import value_hash
from ..errors import LinkError
from ..registry import step
from .parents import GRAPH_VERSION


# Makes or updates one material instance for each material of the materials file, MI_<key>, with its class
# instance as parent. An instance the user changed is left as it is and listed in ctx.edited.
@step("instances", 70, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    weathering = ctx.doc.get("weathering") is not None
    for entry in ctx.doc["materials"]:
        path = ctx.materials_folder + "/" + instance_plan.instance_name(entry)
        wanted = instance_plan.plan(entry, ctx.texture_assets, weathering)
        class_name = instance_plan.class_instance_name(entry)
        source_hash = value_hash("instance", wanted, class_name, GRAPH_VERSION, texture_stamps(ctx, wanted))
        instance = ue.load(path)
        if instance is not None:
            if instance_state.user_edited(ctx, instance):
                ue.warn("%s was changed after Plynth made it, so it is left as it is" % path)
                ctx.edited.append(path)
                ctx.claim(instance, path, "unchanged")
                ctx.instances[entry["key"]] = instance
                continue
            if ctx.unchanged(instance, source_hash) and isinstance(instance, unreal.MaterialInstanceConstant):
                ctx.claim(instance, path, "unchanged")
                ctx.instances[entry["key"]] = instance
                continue
        action = "created" if instance is None else "updated"
        if instance is None:
            instance = make(ctx, entry)
        fill(ctx, instance, wanted, ctx.class_instances[class_name])
        ctx.claim(instance, path, action, source_hash)
        instance_state.record(instance)
        ctx.instances[entry["key"]] = instance


# Makes an empty material instance for a material entry.
def make(ctx, entry):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    instance = tools.create_asset(instance_plan.instance_name(entry), ctx.materials_folder,
                                  unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    if not isinstance(instance, unreal.MaterialInstanceConstant):
        raise LinkError("material_failed", "Unreal Engine could not make the material %s." % entry["key"])
    return instance


# Returns the source fingerprints of the textures an instance uses, so a new texture updates the instance.
def texture_stamps(ctx, wanted):
    stamps = {}
    for parameter, asset_name in wanted["textures"].items():
        texture = ue.load(ctx.textures_folder + "/" + asset_name)
        stamps[parameter] = ue.get_tag(texture, ue.TAG_SOURCE) if texture is not None else ""
    return stamps


# Clears an instance and sets its parent, the switches, maps, values and two sided setting of the plan.
def fill(ctx, instance, wanted, parent):
    library = unreal.MaterialEditingLibrary
    library.set_material_instance_parent(instance, parent)
    library.clear_all_material_instance_parameters(instance)
    for name, state in wanted["switches"].items():
        library.set_material_instance_static_switch_parameter_value(instance, name, state)
    for parameter, asset_name in wanted["textures"].items():
        texture = ue.load(ctx.textures_folder + "/" + asset_name)
        if texture is None:
            raise LinkError("material_failed", "The material %s uses the texture %s, which was not imported."
                            % (instance.get_name(), asset_name))
        library.set_material_instance_texture_parameter_value(instance, parameter, texture)
    for parameter, asset_name in wanted.get("defaults", {}).items():
        texture = ue.load(ctx.materials_folder + "/" + asset_name)
        if texture is None:
            raise LinkError("material_failed", "The material %s uses the default texture %s, which was not made."
                            % (instance.get_name(), asset_name))
        library.set_material_instance_texture_parameter_value(instance, parameter, texture)
    for name, number in wanted["scalars"].items():
        library.set_material_instance_scalar_parameter_value(instance, name, number)
    for name, values in wanted["vectors"].items():
        library.set_material_instance_vector_parameter_value(instance, name, unreal.LinearColor(*values))
    set_two_sided(instance, wanted["two_sided"])
    library.update_material_instance(instance)


# Overrides the instance's two sided setting when it is two sided, and clears the override when it is not.
def set_two_sided(instance, two_sided):
    overrides = ue.try_get(instance, "base_property_overrides")
    if overrides is None:
        if two_sided:
            ue.warn("this engine has no material instance overrides; %s keeps its parent's sides" % instance.get_name())
        return
    ue.try_set(overrides, "override_two_sided", bool(two_sided))
    ue.try_set(overrides, "two_sided", bool(two_sided))
    ue.try_set(instance, "base_property_overrides", overrides)
