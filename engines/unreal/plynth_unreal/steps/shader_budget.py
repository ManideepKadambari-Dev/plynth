import unreal

from .. import kept, shader_budget, ue
from ..master import MODE_EXPRESSION, TAG_SHADING_MODE
from ..parameters import BLEND_MODES, SHADING_MODELS
from ..registry import step


# Counts the different switch and override combinations of the material instances this send keeps, which is the
# number of shader permutations of the master it uses (issue 254), and puts it in the result and the report's notes.
@step("shader_budget", 87, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    parent = ctx.parents.get("master")
    by_override = parent is None or ue.get_tag(parent, TAG_SHADING_MODE) != MODE_EXPRESSION
    found = []
    for path, (instance, wanted) in sorted(ctx.made_instances.items()):
        if wanted is not None:
            found.append(shader_budget.plan_combination(wanted, by_override))
            continue
        read = read_combination(kept.real(instance), by_override)
        if read is not None:
            found.append(read)
    permutations = shader_budget.count(found)
    ctx.result.shader_permutations = permutations
    if found:
        ctx.result.note(shader_budget.summary(permutations, len(found)))


# Returns the combination an instance the user changed really has, read from the engine, or None when it cannot
# be read.
def read_combination(instance, by_override):
    library = unreal.MaterialEditingLibrary
    try:
        switches = dict((name, bool(library.get_material_instance_static_switch_parameter_value(instance, name)))
                        for name in shader_budget.STATIC_SWITCHES)
    except Exception:
        return None
    overrides = ue.try_get(instance, "base_property_overrides")
    blend, model, two_sided = "opaque", "standard", False
    if overrides is not None:
        if ue.try_get(overrides, "override_blend_mode", False):
            blend = name_of(BLEND_MODES, "BlendMode", ue.try_get(overrides, "blend_mode"), blend)
        if ue.try_get(overrides, "override_shading_model", False):
            model = name_of(SHADING_MODELS, "MaterialShadingModel", ue.try_get(overrides, "shading_model"), model)
        if ue.try_get(overrides, "override_two_sided", False):
            two_sided = bool(ue.try_get(overrides, "two_sided", False))
    return shader_budget.combination(blend, model, two_sided, switches, by_override)


# Returns the neutral name of an engine enum value from a table of neutral name to engine name, or the fallback.
def name_of(table, enum_name, value, fallback):
    for name, engine_name in table.items():
        if value is not None and ue.enum_value(enum_name, engine_name) == value:
            return name
    return fallback
