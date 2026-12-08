
from . import library_manifest
from .materials_file import description_of
from .parameters import (DEFAULT_DETAIL_NORMAL, EXTRA_MAPS, MAP_PARAMETERS, PARENT_CHANNELS, UNMAPPED_CHANNELS,
                         VALUE_PARAMETERS, WEATHERING_BLENDS, default_of)

# The glow of the light strip is Blender's emission strength times this to get Unreal's EmissiveStrength. It is
# one number so the headless run can tune it by looking at the night pictures.
EMISSIVE_STRENGTH_SCALE = 1.0

# The values the parents start with; an instance sets a value only when the material's value differs from it.
VALUE_DEFAULTS = {"BaseColor": (0.8, 0.8, 0.8), "Roughness": 0.5, "Metallic": 0.0, "Opacity": 1.0}

INSTANCE_PREFIX = "MI_"

# The switch each neutral feature turns on. Height is not here: it only goes on when the description sends it with
# depth, and it never does in 0.4.3.
FEATURE_SWITCHES = {"emission": "UseEmissive", "transmission": "UseTransmission", "subsurface": "UseSubsurface",
                    "sheen": "UseSheen", "clear_coat": "UseClearCoat", "specular": "UseSpecular"}

# The feature each extra channel belongs to.
CHANNEL_FEATURES = {
    "emission": "emission", "height": "height", "specular": "specular", "specular_tint": "specular",
    "transmission": "transmission", "subsurface": "subsurface", "subsurface_radius": "subsurface",
    "sheen": "sheen", "sheen_tint": "sheen", "sheen_roughness": "sheen", "coat": "clear_coat",
    "coat_roughness": "clear_coat", "coat_normal": "clear_coat",
}


# Returns the asset name of a material's instance.
def instance_name(entry):
    return INSTANCE_PREFIX + entry["key"]


# Returns the library reference of an entry that stands for a library material, or None. Such a material has one
# shared instance in Library/Materials, whatever the buildings that use it.
def shared_reference(entry):
    reference = entry.get("library")
    if isinstance(reference, dict) and reference.get("kind") == "material" and reference.get("id") and reference.get("key"):
        return reference
    return None


# Returns the asset name of a library material's shared instance: MI_<name>_<6 hex of what it holds>. The content
# covers the library key and every value the instance sets, so two buildings that show the material the same way
# share one instance and a building that shows it differently gets its own.
def shared_name(reference, content):
    return "%s%s_%s" % (INSTANCE_PREFIX, library_manifest.pascal(reference["id"]), content[:6])


# Returns True when two numbers are the same to the precision the file keeps.
def close(left, right):
    return abs(float(left) - float(right)) < 1e-6


# Returns True when two lists of numbers are the same to that precision.
def close_all(left, right):
    return len(left) == len(right) and all(close(a, b) for a, b in zip(left, right))


# Works out what a material's instance sets, from its entry in the materials file and the texture asset names
# by file. Anything at its default is left out, so the master decides it. The result holds only plain
# values: switches, scalars and vectors by parameter name, textures by parameter name to asset name, the master's
# default textures by parameter name to asset name, the property overrides (blend, shading model, two sided) and
# the names of what the master cannot show ("not_exact"). weathering says the file has the
# building's weathering, which every building material that is not furniture blends. Nothing here needs the
# engine.
def plan(entry, texture_assets, weathering=False):
    description = description_of(entry)
    overrides = description["overrides"]
    blend = overrides["blend"]
    channels = PARENT_CHANNELS[blend]
    switches, scalars, vectors, textures = {}, {}, {}, {}
    for channel in channels:
        file = entry["textures"][channel]
        if file is not None:
            switch_name, map_name, _ = MAP_PARAMETERS[channel]
            switches[switch_name] = True
            textures[map_name] = texture_assets[file]
    packed = entry["textures"].get("orm")
    if packed is not None:
        switches["UsePackedORM"] = True
        textures["ORMMap"] = texture_assets[packed]
    values = entry["values"]
    if "base_color" in channels and entry["textures"]["base_color"] is None:
        if not close_all(values["base_color"], VALUE_DEFAULTS["BaseColor"]):
            vectors["BaseColor"] = [float(part) for part in values["base_color"]] + [1.0]
    for channel in ("roughness", "metallic", "opacity"):
        name = VALUE_PARAMETERS[channel]
        if channel in channels and entry["textures"][channel] is None and not close(values[channel],
                                                                                   VALUE_DEFAULTS[name]):
            scalars[name] = float(values[channel])
    settings_plan(entry["settings"], switches, scalars, vectors)
    defaults = breakup_plan(entry["settings"].get("breakup"), switches, scalars)
    if weathering and entry.get("asset") is None and blend in WEATHERING_BLENDS:
        switches["UseWeathering"] = True
    model, not_exact = extras_plan(entry, description, blend, texture_assets, switches, scalars, vectors, textures)
    found = {"switches": switches, "scalars": scalars, "vectors": vectors, "textures": textures,
             "two_sided": bool(overrides["two_sided"]),
             "overrides": {"blend": blend, "model": model, "two_sided": bool(overrides["two_sided"])},
             "not_exact": not_exact}
    if defaults:
        found["defaults"] = defaults
    return found


# Adds what the description's features need: their switches, maps and numbers. Returns the surface model the
# instance shows and the names of what it cannot show. A feature the description could not carry stays off.
def extras_plan(entry, description, blend, texture_assets, switches, scalars, vectors, textures):
    model = description["overrides"]["model"]
    not_exact = list(description["not_carried"])
    on = [name for name in description["features"] if name not in description["not_carried"]]
    if model == "subsurface" and blend == "translucent":
        model = "standard"
        on = [name for name in on if name != "subsurface"]
        not_exact.append("subsurface")
    for name in on:
        if name in FEATURE_SWITCHES:
            switches[FEATURE_SWITCHES[name]] = True
    if "height" in on and "height" not in description["depth_off"]:
        switches["UseHeight"] = True
    files = entry["textures"]
    for channel, (use, parameter) in EXTRA_MAPS.items():
        file = files.get(channel)
        if file is not None and CHANNEL_FEATURES[channel] in on:
            if use is not None:
                switches[use] = True
            textures[parameter] = texture_assets[file]
    for channel in UNMAPPED_CHANNELS:
        if files.get(channel) is not None and channel not in not_exact:
            not_exact.append(channel)
    neutral_with_map(files, vectors, scalars, on)
    surface_plan(entry.get("surface_values") or {}, on, entry["settings"], scalars)
    return model, not_exact


# Sets the number beside a map that has no switch to the neutral value, so the map alone decides.
def neutral_with_map(files, vectors, scalars, on):
    if files.get("subsurface_radius") is not None and "subsurface" in on:
        vectors["SubsurfaceColor"] = [1.0, 1.0, 1.0, 1.0]
    if files.get("sheen_roughness") is not None and "sheen" in on:
        scalars["SheenRoughness"] = 1.0
    if files.get("coat_roughness") is not None and "clear_coat" in on:
        scalars["ClearCoatRoughness"] = 1.0


# Adds the numbers of the surface that differ from the master's defaults.
def surface_plan(values, on, settings, scalars):
    if "emission" in on and settings["emissive"] is None and "emission_strength" in values:
        strength = float(values["emission_strength"]) * EMISSIVE_STRENGTH_SCALE
        if not close(strength, default_of("EmissiveStrength")):
            scalars["EmissiveStrength"] = strength
    if "transmission" in on and "ior" in values and not close(values["ior"], default_of("RefractionIOR")):
        scalars["RefractionIOR"] = float(values["ior"])
    if "height" in on:
        if "height_scale" in values:
            scalars["HeightScale"] = float(values["height_scale"])
            scalars["DisplacementMagnitude"] = float(values["height_scale"]) * 100.0
        if "height_midlevel" in values:
            scalars["HeightMidlevel"] = float(values["height_midlevel"])
            scalars["DisplacementCenter"] = float(values["height_midlevel"])


# Adds tiling breakup (#119): macro variation read from the world and the parents' own detail normal, at the
# file's strengths. Returns the default textures it sets by parameter name, empty without breakup.
def breakup_plan(breakup, switches, scalars):
    if breakup is None:
        return {}
    switches["UseMacroVariation"] = True
    switches["MacroInWorld"] = True
    switches["UseDetailNormal"] = True
    if not close(breakup["macro"], default_of("MacroStrength")):
        scalars["MacroStrength"] = float(breakup["macro"])
    if not close(breakup["detail_normal"], default_of("DetailNormalStrength")):
        scalars["DetailNormalStrength"] = float(breakup["detail_normal"])
    return {"DetailNormalMap": DEFAULT_DETAIL_NORMAL["name"]}


# Adds the settings that are not at their defaults.
def settings_plan(settings, switches, scalars, vectors):
    if settings["mapping"] == "world":
        switches["UseWorldMapping"] = True
    tile = float(settings["world_tile_size"][0]) * 100.0
    if not close(tile, default_of("WorldTileSize")):
        scalars["WorldTileSize"] = tile
    for name, key in (("Tiling", "tiling"), ("Offset", "offset")):
        wanted = [float(part) for part in settings[key]]
        if not close_all(wanted, default_of(name)[:2]):
            vectors[name] = wanted + [0.0, 0.0]
    if not close_all(settings["tint"], (1.0, 1.0, 1.0)):
        vectors["Tint"] = [float(part) for part in settings["tint"]] + [1.0]
    for name, key in (("Rotation", "rotation"), ("RoughnessScale", "roughness_scale"),
                      ("MetallicScale", "metallic_scale"), ("NormalStrength", "normal_strength"),
                      ("OcclusionStrength", "occlusion_strength")):
        if not close(settings[key], default_of(name)):
            scalars[name] = float(settings[key])
    emissive = settings["emissive"]
    if emissive is not None:
        switches["UseEmissive"] = True
        vectors["EmissiveColor"] = [float(part) for part in emissive["colour"]] + [1.0]
        scalars["EmissiveStrength"] = float(emissive["strength"]) * EMISSIVE_STRENGTH_SCALE
