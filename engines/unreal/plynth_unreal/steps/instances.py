import unreal

from .. import instance_plan, instance_state, ue
from ..context import value_hash
from ..errors import LinkError
from ..master import GRAPH_VERSION, MODE_EXPRESSION, TAG_SHADING_MODE
from ..parameters import BLEND_MODES, SHADING_MODELS
from ..registry import step


# Makes or updates one material instance for each material of the materials file, MI_<key>, with the master as
# parent. An instance the user changed is left as it is and listed in ctx.edited. What a material shows that the
# master cannot carry is listed in ctx.not_exact by instance name.
@step("instances", 70, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    weathering = ctx.doc.get("weathering") is not None
    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)
    ctx.not_exact = {}
    for entry in ctx.doc["materials"]:
        path = ctx.materials_folder + "/" + instance_plan.instance_name(entry)
        wanted = instance_plan.plan(entry, ctx.texture_assets, weathering)
        source_hash = value_hash("instance", wanted, GRAPH_VERSION, mode, texture_stamps(ctx, wanted))
        if wanted["not_exact"]:
            ctx.not_exact[instance_plan.instance_name(entry)] = wanted["not_exact"]
            ue.warn("material_not_exact: %s does not show %s" % (instance_plan.instance_name(entry),
                                                                 ", ".join(wanted["not_exact"])))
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
        fill(ctx, instance, wanted, parent, mode)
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


# Clears an instance and sets its parent, the switches, maps, values and property overrides of the plan.
def fill(ctx, instance, wanted, parent, mode=None):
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
        texture = ue.load(ctx.master_folder + "/" + asset_name)
        if texture is None:
            raise LinkError("material_failed", "The material %s uses the default texture %s, which was not made."
                            % (instance.get_name(), asset_name))
        library.set_material_instance_texture_parameter_value(instance, parameter, texture)
    for name, number in wanted["scalars"].items():
        library.set_material_instance_scalar_parameter_value(instance, name, number)
    for name, values in wanted["vectors"].items():
        library.set_material_instance_vector_parameter_value(instance, name, unreal.LinearColor(*values))
    set_overrides(instance, wanted["overrides"], mode)
    library.update_material_instance(instance)


# Sets the instance's property overrides: the blend mode and two sided setting, and the shading model when the master
# lets instances choose it. An override that is not needed is cleared, so the master's value shows.
def set_overrides(instance, wanted, mode):
    overrides = ue.try_get(instance, "base_property_overrides")
    if overrides is None:
        if wanted["two_sided"] or wanted["blend"] != "opaque" or wanted["model"] != "standard":
            ue.warn("this engine has no material instance overrides; %s keeps the master's blend, model and sides"
                    % instance.get_name())
        return
    blend = ue.enum_value("BlendMode", BLEND_MODES[wanted["blend"]])
    ue.try_set(overrides, "override_blend_mode", wanted["blend"] != "opaque")
    if blend is not None:
        ue.try_set(overrides, "blend_mode", blend)
    ue.try_set(overrides, "override_two_sided", bool(wanted["two_sided"]))
    ue.try_set(overrides, "two_sided", bool(wanted["two_sided"]))
    if mode != MODE_EXPRESSION:
        model = ue.enum_value("MaterialShadingModel", SHADING_MODELS[wanted["model"]])
        ue.try_set(overrides, "override_shading_model", wanted["model"] != "standard")
        if model is not None:
            ue.try_set(overrides, "shading_model", model)
    ue.try_set(instance, "base_property_overrides", overrides)
