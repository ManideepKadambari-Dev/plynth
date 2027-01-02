
import copy

from . import library_manifest
from .materials_file import description_of
from .parameters import (DEFAULT_DETAIL_NORMAL, EXTRA_MAPS, MAP_PARAMETERS, PARENT_CHANNELS, UNMAPPED_CHANNELS,
                         VALUE_PARAMETERS, WEATHERING_BLENDS, default_of)

# The glow of the light strip is Blender's emission strength times this to get Unreal's EmissiveStrength. It is
# one number so the headless run can tune it by looking at the night pictures.
EMISSIVE_STRENGTH_SCALE = 1.0
# The brightest a lamp's bulb glows once scaled (issue 290), as a glow only strip (accent_glow MAX_STRENGTH): small
# faces that glow very brightly make Lumen's bounce light noisy.
MAX_LAMP_GLOW = 1000.0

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
# default textures by parameter name to asset name, the property overrides (blend, shading model, two sided, and
# for a cut-out the opacity level it is cut at when the file gives one) and
# the names of what the master cannot show ("not_exact"). weathering says the file has the
# building's weathering, which every building material that is not furniture blends. Nothing here needs the
# engine. glow_scale multiplies the glow of a lamp asset's bulb (emissive "follows_lights", in nits): the level's light
# scale, so the bulb is as much brighter than its surroundings as its light is (issue 290).
def plan(entry, texture_assets, weathering=False, shape_wear=False, glow_scale=1.0):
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
    settings_plan(entry["settings"], switches, scalars, vectors, glow_scale)
    defaults = breakup_plan(entry["settings"].get("breakup"), switches, scalars)
    if weathering and entry.get("asset") is None and blend in WEATHERING_BLENDS:
        switches["UseWeathering"] = True
    # Issue 245: the building's surfaces read the baked shape layer to place the copy's wear and dirt. The engine
    # imports only the first vertex colour layer of a file, which is the painted weathering when the building has
    # it, so then the weathering keeps the vertex colours and the variation spreads evenly.
    if shape_wear and not weathering and entry.get("asset") is None and blend in WEATHERING_BLENDS:
        switches["UseShapeWear"] = True
    model, not_exact = extras_plan(entry, description, blend, texture_assets, switches, scalars, vectors, textures)
    found = {"switches": switches, "scalars": scalars, "vectors": vectors, "textures": textures,
             "two_sided": bool(overrides["two_sided"]),
             "overrides": {"blend": blend, "model": model, "two_sided": bool(overrides["two_sided"])},
             "not_exact": not_exact}
    if blend == "masked" and entry.get("opacity_clip") is not None:
        found["overrides"]["opacity_clip"] = round(float(entry["opacity_clip"]), 5)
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
def settings_plan(settings, switches, scalars, vectors, glow_scale=1.0):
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
        if emissive.get("follows_lights"):
            scalars["EmissiveStrength"] = round(min(float(emissive["strength"]) * float(glow_scale), MAX_LAMP_GLOW), 4)
        else:
            scalars["EmissiveStrength"] = float(emissive["strength"]) * EMISSIVE_STRENGTH_SCALE


# The look of window glass far away (issue 253): opaque, dark with a little of the glass colour, smooth and with a
# strong reflection, so it reads as glass without the cost of a see-through material.
FAR_GLASS_SHADE = (0.01, 0.012, 0.016)
FAR_GLASS_SCALE = 0.05
FAR_GLASS_ROUGHNESS = 0.05
FAR_GLASS_SPECULAR = 1.0
# What an opaque glass leaves out of the plan it is made from.
SEE_THROUGH_SWITCHES = ("UseTransmission", "UseTransmissionMap", "UseOpacityMap", "UseBaseColorMap", "UseHeight",
                        "UseDisplacement", "UseSpecularMap", "UseRoughnessMap", "UseMetallicMap", "UsePackedORM")
SEE_THROUGH_TEXTURES = ("OpacityMap", "TransmissionMap", "BaseColorMap", "SpecularMap", "RoughnessMap",
                        "MetallicMap", "ORMMap")
SEE_THROUGH_SCALARS = ("Opacity", "Transmission")


# Returns the plan of the opaque version of a see-through material (issue 253): the same instance settings with the
# see-through parts taken out, the mean colour of the rooms behind it through the glass's own tint (a dark glass colour
# when rooms is None), a smooth surface and a strong reflection. It lights up at night
# (issue 270), as does the interior window made from it. It is masked like the interior window, so it hides the panes
# of the still door leaves and window sashes when the building's glass component asks for that (the master's opacity
# mask is 1 everywhere else, so it looks as an opaque one).
def opaque_glass_plan(entry, wanted, rooms=None):
    found = copy.deepcopy(wanted)
    for name in SEE_THROUGH_SWITCHES:
        found["switches"].pop(name, None)
    for name in SEE_THROUGH_TEXTURES:
        found["textures"].pop(name, None)
    for name in SEE_THROUGH_SCALARS:
        found["scalars"].pop(name, None)
    colour = [float(part) for part in entry["values"]["base_color"]]
    if rooms is None:
        shown = [FAR_GLASS_SCALE * c + shade for c, shade in zip(colour, FAR_GLASS_SHADE)]
    else:
        shown = [c * room for c, room in zip(colour, rooms)]
    found["vectors"]["BaseColor"] = [round(part, 6) for part in shown] + [1.0]
    found["scalars"]["Roughness"] = FAR_GLASS_ROUGHNESS
    found["switches"]["UseSpecular"] = True
    found["scalars"]["Specular"] = FAR_GLASS_SPECULAR
    found["switches"]["UseNightWindows"] = True
    found["overrides"] = {"blend": "masked", "model": "standard", "two_sided": found["two_sided"]}
    found["not_exact"] = []
    return found


# Returns the plan of the interior window version of a see-through material (issue 257): the opaque glass with the
# room pictures of the interiors atlas behind it, masked as the opaque glass is.
# interiors holds the atlas asset name, its columns, rows and room count, the back wall fraction and the room size in
# metres.
def interior_plan(entry, wanted, interiors):
    found = opaque_glass_plan(entry, wanted)
    found["switches"]["UseInteriorMapping"] = True
    found["textures"]["InteriorAtlas"] = interiors["asset"]
    found["vectors"]["InteriorGrid"] = [float(interiors["columns"]), float(interiors["rows"]),
                                        float(interiors["rooms"]), float(interiors["far_fraction"])]
    width, height, depth = interiors["room_size"]
    found["vectors"]["InteriorRoomSize"] = [round(width * 100.0, 3), round(height * 100.0, 3),
                                            round(depth * 100.0, 3), 0.0]
    return found


# Returns the plan of a material as a shared kit piece shows it, or None when it is the same. Kit pieces are shared
# by shape, so their UVs are in metres and carry no material's tile size; a material read from the UVs gets the tile
# size into its tiling instead, so a kit wall shows the texture at the scale of the shell.
def kit_plan(entry, wanted):
    tiling = kit_tiling(entry)
    if tiling is None:
        return None
    found = copy.deepcopy(wanted)
    found["vectors"]["Tiling"] = tiling + [0.0, 0.0]
    return found


# Returns the tiling a material needs on a shared kit piece (its tiling divided by its tile size in metres), or None
# when it needs none: a material read from the world, or one whose tile is one metre.
def kit_tiling(entry):
    settings = entry["settings"]
    if settings["mapping"] != "uv":
        return None
    width, height = [float(part) for part in settings["world_tile_size"]]
    if width <= 0.0 or height <= 0.0 or (close(width, 1.0) and close(height, 1.0)):
        return None
    tiling = [float(part) for part in settings["tiling"]]
    return [round(tiling[0] / width, 6), round(tiling[1] / height, 6)]
