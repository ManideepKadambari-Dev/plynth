import hashlib
import json
import re

# What Plynth last wrote to the components of a Blueprint it makes (issue 289), the way instance_state keeps it for
# material instances. Each send notes, for each component it writes, a short fingerprint of every value below as the
# plan set it. The next send reads the component's values before it writes: a value that is no longer what Plynth
# wrote was changed in the editor, and it stays when the plan would now change it, with a note in the send report.
# Nothing here needs the engine; components.py reads and sets the values.

# The metadata tag on the Blueprint asset that holds the fingerprints, as JSON: component name in lower case to
# {property: fingerprint}.
TAG_VALUES = "PlynthComponentValues"

# The component values that are kept when the user changed them. A value a component class does not have is left out.
# They are the values a user tunes in the Blueprint editor: the place, the look and the reach and strength of lights.
TRANSFORM = ("relative_location", "relative_rotation", "relative_scale3d")
GUARDED = TRANSFORM + (
    "override_materials", "cast_shadow", "visible", "hidden_in_game", "ld_max_draw_distance", "min_draw_distance",
    "instance_start_cull_distance", "instance_end_cull_distance", "instance_min_draw_distance",
    "emissive_light_source", "affect_distance_field_lighting", "affect_dynamic_indirect_lighting",
    "visible_in_ray_tracing",
    "intensity", "intensity_units", "attenuation_radius", "cast_shadows", "max_draw_distance",
    "max_distance_fade_range", "light_color", "temperature", "use_temperature", "indirect_lighting_intensity",
    "volumetric_scattering_intensity", "specular_scale", "affects_world", "use_inverse_squared_falloff",
    "light_falloff_exponent", "inner_cone_angle", "outer_cone_angle", "source_radius", "soft_source_radius",
    "source_length", "source_width", "source_height", "barn_door_angle", "barn_door_length",
)
# Digits numbers keep before they are compared, so a value the engine stores in single precision reads back the same.
DIGITS = 4
# A memory address in the text of an object, which differs between two reads of the same value.
ADDRESS = re.compile(r"\s*\(?0x[0-9A-Fa-f]+\)?")
# The struct fields a value is compared by, for the engine's vectors, rotators and colours.
FIELDS = (("x", "y", "z"), ("pitch", "yaw", "roll"), ("r", "g", "b", "a"))


# Returns a value as plain numbers, text and lists, so two reads of the same value compare equal.
def plain(value):
    if value is None or isinstance(value, (bool, str)):
        return value
    if isinstance(value, int):
        return value
    if isinstance(value, float):
        return round(value, DIGITS) + 0.0
    if isinstance(value, (list, tuple)):
        return [plain(item) for item in value]
    if isinstance(value, dict):
        return dict((str(key), plain(item)) for key, item in sorted(value.items()))
    for names in FIELDS:
        if all(hasattr(value, name) for name in names):
            return [plain(getattr(value, name)) for name in names]
    path = getattr(value, "get_path_name", None)
    if callable(path):
        try:
            return "object:" + str(path())
        except Exception:
            pass
    name = getattr(value, "name", None)
    if isinstance(name, str) and isinstance(getattr(value, "value", None), int):
        return "enum:" + name
    export = getattr(value, "export_text", None)
    if callable(export):
        try:
            return "struct:" + str(export())
        except Exception:
            pass
    return ADDRESS.sub("", str(value))


# Returns a short fingerprint of a value.
def fingerprint(value):
    text = json.dumps(plain(value), sort_keys=True)
    return hashlib.sha1(text.encode("utf-8")).hexdigest()[:10]


# Reads the fingerprints a Blueprint holds from the tag's text. Text that is not a record gives an empty one.
def parse(text):
    try:
        found = json.loads(text) if text else {}
    except ValueError:
        return {}
    if not isinstance(found, dict):
        return {}
    return dict((str(name).lower(), values) for name, values in found.items() if isinstance(values, dict))


# Returns the record as the tag's text, in a fixed order so the same record gives the same text.
def dump(record):
    return json.dumps(record, sort_keys=True, separators=(",", ":"))


# Returns the values of a component with its empty material slots filled from the plan. A slot is empty when the material it
# showed was deleted, which is no choice of the user's. Plynth's own materials on the other slots then follow the plan too,
# as what Plynth wrote can no longer be compared.
def without_lost_materials(before, after):
    held, planned = before.get("override_materials"), after.get("override_materials")
    if not held or not planned or not any(item is None and wanted is not None for item, wanted in zip(held, planned)):
        return before
    filled = [planned[index] if index < len(planned) and (item is None or made_by_plynth(item)) else item
              for index, item in enumerate(held)]
    # The engine's own list is handed back where it can be, as a list of another type has another fingerprint.
    return dict(before, override_materials=planned if filled == list(planned) else filled)


# True for an asset in the folder Plynth writes to.
def made_by_plynth(asset):
    path = getattr(asset, "get_path_name", None)
    return callable(path) and str(path()).startswith("/Game/Plynth/")


# Works out which values of one component stay as the user set them. before and after are the component's values
# before and after Plynth wrote the plan into it, last the fingerprints Plynth noted the last time (None when it noted
# none, as for a component made before 0.6.1 or a new one, which then is Plynth's). A value stays when the user changed
# it (it is no longer what Plynth wrote) and the plan would change it now. skip lists values that are never kept.
# Returns (the names of the values that stay, the fingerprints of the plan's values to note).
def decide(before, after, last, skip=()):
    kept = []
    wrote = {}
    for name in sorted(after):
        planned = fingerprint(after[name])
        wrote[name] = planned
        if name in skip or name not in before or not last or name not in last:
            continue
        held = fingerprint(before[name])
        if held != last[name] and held != planned:
            kept.append(name)
    return kept, wrote


# Returns the sentence of the send report that names the components whose values the user changed and Plynth kept.
# kept maps a component name to the names of its values. At most limit components are named.
def kept_sentence(blueprint, kept, limit=8):
    names = sorted(kept)
    shown = ", ".join("%s (%s)" % (name, ", ".join(kept[name])) for name in names[:limit])
    more = " and %d more" % (len(names) - limit) if len(names) > limit else ""
    return ("%s: %d components keep values you changed in Unreal, which the plan would have changed: %s%s. Set a value "
            "back to what Plynth wrote, or remove the component, to let the next send write the plan again."
            % (blueprint, len(names), shown, more))
