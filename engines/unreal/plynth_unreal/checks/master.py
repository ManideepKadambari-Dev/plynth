import hashlib
import json

import unreal

from .. import check_cache, texture_settings, ue
from .. import master as master_graph
from ..context import MAKER_VERSION
from ..master import FEATURE_TEXTURES, TAG_MASTER_PROBLEMS, TAG_SHADING_MODE
from ..parameters import (ALL_DEFAULT_ROLES, MAP_PARAMETERS, MASTER_NAME, SHADING_MODELS, default_for,
                          expected_parameters, feature_switches)
from ..registry import check
from ..steps import instances

# The library calls that list a material's parameter names, by the kind of parameter.
NAME_LISTS = {
    "switch": "get_static_switch_parameter_names",
    "texture": "get_texture_parameter_names",
    "scalar": "get_scalar_parameter_names",
    "vector": "get_vector_parameter_names",
}

# Features that an engine version may not let Python connect: said once in the result's notes, not a finding.
ENGINE_LIMITS = ("displacement", "coat_normal", "subsurface_color", "custom_data", "specular", "opacity",
                 "shading_model")
# Problems another check reports: a master built without the night collection is the night check's.
REPORTED_ELSEWHERE = ("night",)

# The folder, inside Master/, where the check makes its short lived instances.
SCRATCH = "_MasterCheck"
# The name the compile answers are kept under in the check results file.
COMPILE_CACHE = "master/compile"
# How the compile test shows each feature: the surface model and blend a material with that feature gets, so the
# parts of the graph only that model or blend reads are compiled too (issue 212: the subsurface model reads a map
# the standard model never does). Features not listed use the standard model and the opaque blend.
FEATURE_LOOKS = dict((name, {"model": name, "blend": "opaque"}) for name in SHADING_MODELS if name != "standard")
FEATURE_LOOKS["transmission"] = {"model": "standard", "blend": "translucent"}


# Checks the master has every parameter of the tables, that no feature fell back to doing nothing, that each
# switch turned on alone still compiles, and that it and the far version's material are saved with every use the
# sends need, so a packaged game never shows the default material on them. What this engine cannot show at all is
# said once in the result's notes (issue 189), so a correct master passes.
@check("master", 45)
def run(ctx):
    far = far_usage_problems(ctx)
    if not ctx.pack:
        if far:
            return "fail", "%d master problems: %s." % (len(far), "; ".join(far))
        return "pass", "Pack with materials is off, so there is no master material."
    material = ue.load(ctx.master_folder + "/" + MASTER_NAME)
    if not isinstance(material, unreal.Material):
        return "fail", "%s is missing from %s." % (MASTER_NAME, ctx.master_folder)
    problems = []
    missing = missing_parameters(found_parameters(material))
    if missing:
        problems.append("%s lacks %s" % (MASTER_NAME, ", ".join(missing[:8])))
    for item in [part for part in str(ue.get_tag(material, TAG_MASTER_PROBLEMS) or "").split(",") if part]:
        if item in REPORTED_ELSEWHERE:
            continue
        if item in ENGINE_LIMITS:
            ctx.result.note(limit_note(item))
        else:
            problems.append("could not build %s" % item)
    problems += usage_problems(material, MASTER_NAME) + far
    problems += default_texture_problems(ctx)
    if not missing:
        problems += cached_compile_problems(ctx, material)
    if problems:
        return "fail", "%d master problems: %s." % (len(problems), "; ".join(problems[:10]))
    return "pass", "The master has every parameter, each feature switch compiles on its own (shading model by %s)." % (
        ue.get_tag(material, TAG_SHADING_MODE) or "unknown")


# Returns what uses of the agreed list a Plynth master lacks, as problems naming it.
def usage_problems(material, name):
    missing = master_graph.missing_usages(material)
    if not missing:
        return []
    return ["%s is not marked for use with %s, so a packaged game shows the default material there" % (
        name, ", ".join(item.replace("MATUSAGE_", "") for item in missing))]


# Returns the use problems of the far version's material, when the send has a far version.
def far_usage_problems(ctx):
    far = getattr(ctx, "far_proxy", None)
    if not far:
        return []
    material = ue.load(far["material"])
    if not isinstance(material, unreal.Material):
        return []
    return usage_problems(material, far["material"].rsplit("/", 1)[-1])


# Returns the texture parameters of the master with the default texture role and the channel each is read as.
def sampler_defaults():
    found = {}
    for channel, (_, map_name, _) in MAP_PARAMETERS.items():
        found[map_name] = (default_for(channel), channel)
    found.update(FEATURE_TEXTURES)
    return found


# Returns what is wrong with the master's default textures: each must exist and have the settings of the sampler
# that reads it, because the engine fails every material that compiles such a sampler and shows its grey checker.
def default_texture_problems(ctx):
    problems = []
    for parameter, (role, channel) in sorted(sampler_defaults().items()):
        name = ALL_DEFAULT_ROLES[role][0]
        texture = ue.load(ctx.master_folder + "/" + name)
        if not texture_settings.is_texture(texture):
            problems.append("the default texture %s of %s is missing" % (name, parameter))
            continue
        problem = texture_settings.problem(texture, channel)
        if problem:
            problems.append("the default texture %s of %s %s, so a material that reads %s shows the engine's "
                            "checker" % (name, parameter, problem, parameter))
    return problems


# Returns the note for a feature this engine version cannot show, for example its displacement output.
def limit_note(feature):
    version = ue.engine_version() or "this version"
    return "Unreal Engine %s has no %s output for the master material, so that look is left out." % (
        version, feature.replace("_", " "))


# Returns what did not compile, from the check results file when the master is the same saved asset as when every
# switch last compiled (issue 175), else by making the test instances again. Only a clean answer is kept.
def cached_compile_problems(ctx, material):
    cache = check_cache.open_cache(ctx)
    key = compile_key(ctx, material) if cache is not None else None
    if key is not None and cache.recall(COMPILE_CACHE, key) == []:
        return []
    problems = compile_problems(ctx, material)
    if key is not None:
        cache.remember(COMPILE_CACHE, key, problems)
    return problems


# Returns the key of the compile test: the maker and engine versions, the master's source and the state of its
# saved file, and the switches tried. None when the master has no source or unsaved changes.
def compile_key(ctx, material):
    try:
        source = ue.get_tag(material, ue.TAG_SOURCE)
        state = ue.package_state(ctx.master_folder + "/" + MASTER_NAME, ue.dirty_packages())
        if not source or state is None:
            return None
        text = json.dumps([MAKER_VERSION, ue.engine_version(), source, state, sorted(feature_switches().items()),
                           FEATURE_LOOKS], sort_keys=True)
    except Exception:
        return None
    return hashlib.sha1(text.encode("utf-8")).hexdigest()


# Returns the parameter names the master has, by kind. A kind this engine cannot list comes back as None.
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


# Returns the sorted names the tables expect that the found parameters do not have.
def missing_parameters(found):
    missing = []
    for name, kind in expected_parameters().items():
        names = found.get(kind)
        if names is not None and name not in names:
            missing.append(name)
    return sorted(missing)


# Turns each feature's switch on alone in a short lived instance, with the surface model and blend that feature
# brings, and returns what did not compile.
def compile_problems(ctx, material):
    problems = []
    folder = ctx.master_folder + "/" + SCRATCH
    ue.make_folder(folder)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    library = unreal.MaterialEditingLibrary
    try:
        for feature, switch in sorted(feature_switches().items()):
            instance = tools.create_asset("T_%s" % feature, folder, unreal.MaterialInstanceConstant,
                                          unreal.MaterialInstanceConstantFactoryNew())
            if instance is None:
                problems.append("could not make a test instance for %s" % feature)
                continue
            library.set_material_instance_parent(instance, material)
            library.set_material_instance_static_switch_parameter_value(instance, switch, True)
            look = FEATURE_LOOKS.get(feature, {"model": "standard", "blend": "opaque"})
            instances.set_overrides(instance, dict(look, two_sided=False), ue.get_tag(material, TAG_SHADING_MODE))
            library.update_material_instance(instance)
            if not compiles(instance):
                problems.append("does not compile with %s on" % switch)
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
