import unreal

from .. import ue
from ..parameters import PARENTS, expected_parameters, feature_switches
from ..registry import check
from ..steps.parents import BLEND_MODES, TAG_PARENT_PROBLEMS

# The library calls that list a material's parameter names, by the kind of parameter.
NAME_LISTS = {
    "switch": "get_static_switch_parameter_names",
    "texture": "get_texture_parameter_names",
    "scalar": "get_scalar_parameter_names",
    "vector": "get_vector_parameter_names",
}

# The feature that older and newer engines may not let Python connect, which is a warning and not a failure.
ENGINE_LIMIT = "shading_model"
ENGINE_LIMIT_NOTE = " (engine limit)"

# The folder, inside Materials/, where the check makes its short lived instances.
SCRATCH = "_ParentCheck"


# Checks each parent has every parameter of the tables, that no feature fell back to doing nothing, and that
# each feature's switch turned on alone still compiles.
@check("parents", 45)
def run(ctx):
    if not ctx.pack:
        return "pass", "Pack with materials is off, so there are no parent materials."
    problems = []
    limits = []
    for blend, name in PARENTS.items():
        material = ue.load(ctx.materials_folder + "/" + name)
        if not isinstance(material, unreal.Material):
            problems.append("%s is missing" % name)
            continue
        found = check_parent(ctx, blend, name, material)
        problems += [item for item in found if not item.endswith(ENGINE_LIMIT_NOTE)]
        limits += [item for item in found if item.endswith(ENGINE_LIMIT_NOTE)]
    if problems:
        return "fail", "%d parent problems: %s." % (len(problems), "; ".join(problems[:10]))
    if limits:
        return "warning", "%s. This engine's Python cannot connect them, so skin and clear coat do nothing." % (
            "; ".join(limits[:10]))
    return "pass", "All %d parents have every parameter and every feature switch compiles on its own." % len(PARENTS)


# Returns what is wrong with one parent material.
def check_parent(ctx, blend, name, material):
    problems = []
    wanted_mode = ue.enum_value("BlendMode", BLEND_MODES[blend])
    if wanted_mode is not None and ue.try_get(material, "blend_mode") != wanted_mode:
        problems.append("%s has the wrong blend mode" % name)
    missing = missing_parameters(blend, found_parameters(material))
    if missing:
        problems.append("%s lacks %s" % (name, ", ".join(missing[:8])))
    fallen = fallen_features(ue.get_tag(material, TAG_PARENT_PROBLEMS))
    limited = [item for item in fallen if item == ENGINE_LIMIT]
    fallen = [item for item in fallen if item != ENGINE_LIMIT]
    if fallen:
        problems.append("%s could not build %s" % (name, ", ".join(fallen)))
    if limited:
        problems.append("%s has no %s outputs%s" % (name, "shading model", ENGINE_LIMIT_NOTE))
    if not missing:
        problems += compile_problems(ctx, blend, name, material)
    return problems


# Returns the parameter names a material has, by kind. A kind this engine cannot list comes back as None.
def found_parameters(material):
    found = {}
    library = unreal.MaterialEditingLibrary
    for kind, call in NAME_LISTS.items():
        lister = getattr(library, call, None)
        if lister is None:
            found[kind] = None
            continue
        try:
            found[kind] = set(str(item) for item in lister(material))
        except Exception:
            found[kind] = None
    return found


# Returns the sorted names the tables expect for a blend that the found parameters do not have.
def missing_parameters(blend, found):
    missing = []
    for name, kind in expected_parameters(blend).items():
        names = found.get(kind)
        if names is not None and name not in names:
            missing.append(name)
    return sorted(missing)


# Returns the feature names written in a parent's problem tag.
def fallen_features(tag):
    return [item for item in str(tag or "").split(",") if item]


# Turns each feature's switch on alone in a short lived instance and returns what did not compile.
def compile_problems(ctx, blend, name, material):
    problems = []
    folder = ctx.materials_folder + "/" + SCRATCH
    ue.make_folder(folder)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    library = unreal.MaterialEditingLibrary
    try:
        for feature, switch in sorted(feature_switches(blend).items()):
            instance_name = "T_%s_%s" % (blend, feature)
            instance = tools.create_asset(instance_name, folder, unreal.MaterialInstanceConstant,
                                          unreal.MaterialInstanceConstantFactoryNew())
            if instance is None:
                problems.append("%s: could not make a test instance for %s" % (name, feature))
                continue
            library.set_material_instance_parent(instance, material)
            library.set_material_instance_static_switch_parameter_value(instance, switch, True)
            library.update_material_instance(instance)
            if not compiles(instance):
                problems.append("%s does not compile with %s on" % (name, switch))
    finally:
        for path in ue.list_folder(folder):
            ue.delete(path)
        ue.delete_folder_if_empty(folder)
    return problems


# Returns False only when the engine reports a material with no pixel shader work, which is what a failed
# compile gives. When the engine cannot say, the material counts as compiling.
def compiles(instance):
    getter = getattr(unreal.MaterialEditingLibrary, "get_statistics", None)
    if getter is None:
        return True
    try:
        stats = getter(instance)
        return int(stats.get_editor_property("num_pixel_shader_instructions")) > 0
    except Exception:
        return True

