import unreal

from . import library_manifest, ue
from .context import value_hash
from .parameters import OLD_CLASS_PREFIX, expected_parameters

# The tag that holds the fingerprint of what Plynth last wrote to an instance.
TAG_VALUES = "PlynthValues"

# The fingerprint written when the engine would not show an instance's parameters. Such an instance is never
# overwritten, since nothing can tell whether the user changed it.
UNKNOWN = "unknown"


# Returns the names of every static switch the master has.
def switch_names():
    return sorted(name for name, kind in expected_parameters().items() if kind == "switch")


# Returns the name an override entry stands for.
def override_name(item):
    return str(ue.try_get(ue.try_get(item, "parameter_info"), "name", ""))


# Returns an instance's own overrides of one kind as a dict of name to the converted value.
def overrides(instance, prop, convert):
    found = {}
    for item in instance.get_editor_property(prop) or []:
        found[override_name(item)] = convert(item.get_editor_property("parameter_value"))
    return found


# Returns a scalar rounded so a value the engine stores in single precision reads back the same.
def scalar_value(value):
    return round(float(value), 5)


# Returns a color as four rounded numbers.
def color_value(value):
    return [round(float(getattr(value, name)), 5) for name in ("r", "g", "b", "a")]


# Returns the package path of a texture, or an empty text.
def texture_value(value):
    return ue.package_path(value.get_path_name()) if value is not None else ""


# Returns a static switch's value on an instance or on the material at the top of the chain, or None.
def switch_value(target, name):
    library = unreal.MaterialEditingLibrary
    try:
        if isinstance(target, unreal.MaterialInstanceConstant):
            return bool(library.get_material_instance_static_switch_parameter_value(target, name))
        return bool(library.get_material_default_static_switch_parameter_value(target, name))
    except Exception:
        return None


# Returns what an instance sets itself: its parent, its scalar, color and texture overrides, the static
# switches whose value differs from its parent's and the property overrides. The opacity level of a cut-out is
# listed only when the instance sets it, so an instance made before that setting keeps its fingerprint. Returns None
# when the engine will not show it.
def snapshot(instance):
    try:
        parent = ue.try_get(instance, "parent")
        state = {
            "parent": ue.package_path(parent.get_path_name()) if parent is not None else "",
            "scalars": overrides(instance, "scalar_parameter_values", scalar_value),
            "vectors": overrides(instance, "vector_parameter_values", color_value),
            "textures": overrides(instance, "texture_parameter_values", texture_value),
            "switches": {},
        }
        for name in switch_names():
            own = switch_value(instance, name)
            inherited = switch_value(parent, name) if parent is not None else None
            if own is not None and own != inherited:
                state["switches"][name] = own
        sides = ue.try_get(instance, "base_property_overrides")
        state["two_sided"] = [bool(ue.try_get(sides, "override_two_sided", False)),
                              bool(ue.try_get(sides, "two_sided", False))]
        state["blend"] = [bool(ue.try_get(sides, "override_blend_mode", False)),
                          str(ue.try_get(sides, "blend_mode", ""))]
        state["model"] = [bool(ue.try_get(sides, "override_shading_model", False)),
                          str(ue.try_get(sides, "shading_model", ""))]
        if ue.try_get(sides, "override_opacity_mask_clip_value", False):
            state["opacity_clip"] = scalar_value(ue.try_get(sides, "opacity_mask_clip_value", 0.0))
        return state
    except Exception as error:
        ue.warn("could not read the parameters of %s: %s" % (instance.get_name(), error))
        return None


# Returns the fingerprint of an instance's current parameters.
def fingerprint(instance):
    state = snapshot(instance)
    return UNKNOWN if state is None else value_hash("values", state)


# Returns the fingerprint an instance of 0.4.3 or earlier would have had, without the property override keys that
# came with the master, so an old instance Plynth made can still be told from one the user changed.
def legacy_fingerprint(instance):
    state = snapshot(instance)
    if state is None:
        return UNKNOWN
    state.pop("blend", None)
    state.pop("model", None)
    return value_hash("values", state)


# Notes on an instance what Plynth wrote to it, so a later change by the user can be seen.
def record(instance):
    ue.set_tag(instance, TAG_VALUES, fingerprint(instance))


# Returns True when an asset at a Plynth instance's path is the user's: it is not this building's, or its
# parameters differ from what Plynth last wrote. An instance from before Plynth wrote the note counts as
# Plynth's, so it is made again once. A shared instance is Plynth's when it carries the library tag.
def user_edited(ctx, instance, shared=False):
    if shared:
        if not ue.get_tag(instance, library_manifest.TAG_LIBRARY):
            return True
    elif ue.get_tag(instance, ue.TAG_BUILDING) != ctx.building:
        return True
    return values_changed(instance)


# Returns True when an instance's parameters differ from what Plynth last wrote to it, or cannot be read.
def values_changed(instance):
    stored = ue.get_tag(instance, TAG_VALUES)
    if not stored:
        return False
    if not isinstance(instance, unreal.MaterialInstanceConstant):
        return True
    parent = ue.try_get(instance, "parent")
    if parent is not None and parent.get_name().startswith(OLD_CLASS_PREFIX):
        current = legacy_fingerprint(instance)
    else:
        current = fingerprint(instance)
    return current == UNKNOWN or current != stored
