import unreal

from .. import kept, texture_settings, ue
from ..parameters import EXTRA_MAPS, MAP_PARAMETERS
from ..registry import check
from ..steps import instances
from .master import compiles

# The channel each texture parameter of the master reads, so a bound texture can be checked against it.
PARAMETER_CHANNELS = dict((names[1], channel) for channel, names in MAP_PARAMETERS.items())
PARAMETER_CHANNELS.update((names[1], channel) for channel, names in EXTRA_MAPS.items())
PARAMETER_CHANNELS["ORMMap"] = "orm"

# Each switch that turns a map on, with the texture parameter it then reads.
MAP_SWITCHES = [(names[0], names[1]) for names in MAP_PARAMETERS.values()]
MAP_SWITCHES += [(switch, parameter) for switch, parameter in EXTRA_MAPS.values() if switch is not None]
MAP_SWITCHES.append(("UsePackedORM", "ORMMap"))


# Returns the texture overrides of an instance as parameter name to texture (None when the override holds none).
def bound_textures(instance):
    found = {}
    for value in ue.try_get(instance, "texture_parameter_values", []) or []:
        info = value.get_editor_property("parameter_info")
        found[str(info.get_editor_property("name"))] = value.get_editor_property("parameter_value")
    return found


# Returns the texture parameter names the master has, or None when this engine cannot list them.
def master_parameters(master):
    try:
        return set(str(name) for name in unreal.MaterialEditingLibrary.get_texture_parameter_names(master))
    except Exception:
        return None


# Returns what is wrong with the texture bindings of one instance made from a plan, as a list of short texts. Every
# map the plan sets must be bound to that very texture of Library/Textures (or the building's Textures) with the
# settings of its channel, every default the plan asks for must be that default, and no other parameter may point
# at a master default texture or at nothing.
def problems_of(ctx, name, instance, wanted, names):
    found = []
    bound = bound_textures(instance)
    for parameter, asset_name in wanted["textures"].items():
        texture = bound.get(parameter)
        expected = instances.texture_path(ctx, asset_name)
        if texture is None:
            found.append("%s %s is not bound, so the master's default shows" % (name, parameter))
            continue
        path = ue.package_path(texture.get_path_name())
        if path != expected:
            found.append("%s %s shows %s instead of %s" % (name, parameter, path, expected))
            continue
        if not texture_settings.is_texture(texture):
            found.append("%s %s is not a texture" % (name, parameter))
            continue
        channel = PARAMETER_CHANNELS.get(parameter)
        problem = texture_settings.problem(texture, channel) if channel else ""
        if problem:
            found.append("%s %s %s" % (name, parameter, problem))
    defaults = wanted.get("defaults", {})
    for parameter, texture in bound.items():
        if names is not None and parameter not in names:
            found.append("%s sets %s, which the master does not have" % (name, parameter))
        if parameter in wanted["textures"]:
            continue
        if texture is None:
            found.append("%s %s is bound to no texture" % (name, parameter))
            continue
        path = ue.package_path(texture.get_path_name())
        if parameter in defaults:
            if path != ctx.master_folder + "/" + defaults[parameter]:
                found.append("%s %s shows %s instead of the default %s" % (name, parameter, path, defaults[parameter]))
        elif path.startswith(ctx.master_folder + "/") or path.startswith("/Engine/"):
            found.append("%s %s shows the default texture %s" % (name, parameter, path))
    for switch, map_name in MAP_SWITCHES:
        if wanted["switches"].get(switch) and map_name not in wanted["textures"]:
            found.append("%s turns %s on without a texture for %s" % (name, switch, map_name))
    return found


# Checks every Plynth material instance this send keeps binds each texture its plan names, of the right channel,
# and none of the master's default textures where a real texture belongs, and that it compiles with its own switches
# and surface model. A grey or checker surface in the level comes from such a missing binding or from a material
# that does not compile, which the engine draws with its grey checker material (issue 212).
@check("material_textures", 52)
def run(ctx):
    if not ctx.pack:
        return "pass", "Pack with materials is off, so there are no material instances."
    master = ctx.parents.get("master")
    names = master_parameters(master) if master is not None else None
    problems = []
    checked = 0
    for path, (instance, wanted) in sorted(ctx.made_instances.items()):
        if wanted is None:
            continue
        checked += 1
        instance = kept.real(instance)
        if master is not None and ue.try_get(instance, "parent") is not master:
            problems.append("%s does not have the master as parent" % instance.get_name())
        problems += problems_of(ctx, instance.get_name(), instance, wanted, names)
        if not compiles(instance):
            problems.append("%s does not compile, so Unreal shows its grey checker material instead" %
                            instance.get_name())
    if problems:
        return "fail", "%d texture binding problems: %s." % (len(problems), "; ".join(problems[:10]))
    return "pass", ("All %d material instances compile and bind each of their textures, none shows a default by "
                    "mistake." % checked)
