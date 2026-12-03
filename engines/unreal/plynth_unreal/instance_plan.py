import re

from .parameters import DEFAULT_DETAIL_NORMAL, FEATURES, MAP_PARAMETERS, PARENT_CHANNELS, VALUE_PARAMETERS, default_of

# The glow of the light strip is Blender's emission strength times this to get Unreal's EmissiveStrength. It is
# one number so the headless run can tune it by looking at the night pictures.
EMISSIVE_STRENGTH_SCALE = 1.0

# The values the parents start with; an instance sets a value only when the material's value differs from it.
VALUE_DEFAULTS = {"BaseColor": (0.8, 0.8, 0.8), "Roughness": 0.5, "Metallic": 0.0, "Opacity": 1.0}

CLASS_PREFIX = "MI_Class_"
INSTANCE_PREFIX = "MI_"


# Returns the text in PascalCase with only letters and digits, for asset names.
def pascal(text):
    return "".join(part[:1].upper() + part[1:] for part in re.split(r"[^A-Za-z0-9]+", str(text)) if part)


# Returns the asset name of the class instance a material is a child of.
def class_instance_name(entry):
    name = CLASS_PREFIX + pascal(entry["class"])
    if entry["blend"] != "opaque":
        name += "_" + pascal(entry["blend"])
    return name


# Returns the asset name of a material's instance.
def instance_name(entry):
    return INSTANCE_PREFIX + entry["key"]


# Returns True when two numbers are the same to the precision the file keeps.
def close(left, right):
    return abs(float(left) - float(right)) < 1e-6


# Returns True when two lists of numbers are the same to that precision.
def close_all(left, right):
    return len(left) == len(right) and all(close(a, b) for a, b in zip(left, right))


# Works out what a material's instance sets, from its entry in the materials file and the texture asset names
# by file. Anything at its default is left out, so the class instance decides it. The result holds only plain
# values: switches, scalars and vectors by parameter name, textures by parameter name to asset name, the parents'
# default textures by parameter name to asset name, and the two sided setting. weathering says the file has the
# building's weathering, which every building material that is not furniture blends. Nothing here needs the
# engine.
def plan(entry, texture_assets, weathering=False):
    blend = entry["blend"]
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
    if weathering and entry.get("asset") is None and blend in FEATURES["weathering"].blends:
        switches["UseWeathering"] = True
    found = {"switches": switches, "scalars": scalars, "vectors": vectors, "textures": textures,
             "two_sided": bool(entry["two_sided"])}
    if defaults:
        found["defaults"] = defaults
    return found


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
