import json
import re

from .errors import LinkError
from .parameters import EXTRA_CHANNELS, SRGB_CHANNELS

FORMAT = "plynth-export-materials"
VERSION = 1
BLENDS = ("opaque", "masked", "translucent")
CLASSES = ("metal", "wood", "stone", "brick", "concrete", "plaster", "ceramic", "glass", "fabric", "plastic",
           "ground", "light", "other")
CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")
# The packed image: occlusion in R, roughness in G, metallic in B, linear. Optional in a material's textures.
PACKED_CHANNEL = "orm"
FEATURES = ("emission", "transmission", "subsurface", "sheen", "clear_coat", "height", "specular")
MODELS = ("standard", "subsurface", "clear_coat", "sheen")

KEY = re.compile(r"^[A-Za-z0-9_]+$")
TEXTURE_FILE = re.compile(r"^Textures/[A-Za-z0-9_.-]+$")


# Reads and checks the materials file named by the job. Raises bad_job when it cannot be read or is wrong.
def read(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The materials file %s could not be read: %s" % (path, error))
    validate(doc)
    return doc


# Raises bad_job naming the first part of the materials file that is wrong.
def fail(where, what):
    raise LinkError("bad_job", "The materials file is not valid: %s %s." % (where, what))


# Checks a value is an object with at least the fields given.
def need(value, where, names):
    if not isinstance(value, dict):
        fail(where, "is not an object")
    for name in names:
        if name not in value:
            fail(where, "has no field %s" % name)


# Checks a value is a list of numbers of the given length.
def numbers(value, where, length):
    if not isinstance(value, list) or len(value) != length:
        fail(where, "is not %d numbers" % length)
    for item in value:
        if isinstance(item, bool) or not isinstance(item, (int, float)):
            fail(where, "is not %d numbers" % length)


# Checks a value is a number.
def number(value, where):
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        fail(where, "is not a number")


# Checks the whole file. Fields this module does not read are not checked, so a newer file still works.
def validate(doc):
    need(doc, "the file", ("format", "version", "building", "materials", "slots"))
    if doc["format"] != FORMAT:
        fail("format", "is not %s" % FORMAT)
    if isinstance(doc["version"], bool) or doc["version"] != VERSION:
        fail("version", "is not %d" % VERSION)
    if not isinstance(doc["materials"], list) or not isinstance(doc["slots"], list):
        fail("materials and slots", "are not lists")
    keys = set()
    for index, entry in enumerate(doc["materials"]):
        validate_material(entry, "materials[%d]" % index)
        if entry["key"] in keys:
            fail("materials[%d].key" % index, "is listed twice")
        keys.add(entry["key"])
    slots = set()
    weathering = doc.get("weathering")
    if weathering is not None:
        need(weathering, "weathering", ("amount", "dirt_height", "streaks", "edge_wear"))
        number(weathering["amount"], "weathering.amount")
        number(weathering["dirt_height"], "weathering.dirt_height")
    for index, slot in enumerate(doc["slots"]):
        where = "slots[%d]" % index
        need(slot, where, ("slot", "material"))
        if not isinstance(slot["slot"], str) or not KEY.match(slot["slot"]):
            fail(where + ".slot", "has the wrong form")
        if slot["material"] not in keys:
            fail(where + ".material", "names a material the file does not have")
        if slot["slot"].lower() in slots:
            fail(where + ".slot", "is listed twice")
        slots.add(slot["slot"].lower())


# Checks one material entry.
def validate_material(entry, where):
    need(entry, where, ("key", "class", "blend", "two_sided", "textures", "values", "settings"))
    if not isinstance(entry["key"], str) or not KEY.match(entry["key"]):
        fail(where + ".key", "has the wrong form")
    if entry["class"] not in CLASSES:
        fail(where + ".class", "is not a known class")
    if entry["blend"] not in BLENDS:
        fail(where + ".blend", "is not opaque, masked or translucent")
    if not isinstance(entry["two_sided"], bool):
        fail(where + ".two_sided", "is not true or false")
    clip = entry.get("opacity_clip")
    if clip is not None:
        number(clip, where + ".opacity_clip")
        if not 0.0 <= float(clip) <= 1.0:
            fail(where + ".opacity_clip", "is not between 0 and 1")
    need(entry["textures"], where + ".textures", CHANNELS)
    for channel in CHANNELS:
        file = entry["textures"][channel]
        if file is not None and (not isinstance(file, str) or not TEXTURE_FILE.match(file)
                                 or file.split("/")[-1].replace(".", "") == ""):
            fail("%s.textures.%s" % (where, channel), "is not a file in Textures/")
    packed = entry["textures"].get("orm")
    if packed is not None and (not isinstance(packed, str) or not TEXTURE_FILE.match(packed)
                               or packed.split("/")[-1].replace(".", "") == ""):
        fail(where + ".textures.orm", "is not a file in Textures/")
    for channel in EXTRA_CHANNELS:
        extra = entry["textures"].get(channel)
        if extra is not None and (not isinstance(extra, str) or not TEXTURE_FILE.match(extra)
                                  or extra.split("/")[-1].replace(".", "") == ""):
            fail("%s.textures.%s" % (where, channel), "is not a file in Textures/")
    validate_description(entry.get("description"), where + ".description")
    need(entry["values"], where + ".values", ("base_color", "roughness", "metallic", "opacity"))
    numbers(entry["values"]["base_color"], where + ".values.base_color", 3)
    for name in ("roughness", "metallic", "opacity"):
        number(entry["values"][name], "%s.values.%s" % (where, name))
    settings = entry["settings"]
    need(settings, where + ".settings", ("mapping", "tiling", "offset", "rotation", "world_tile_size", "tint",
                                         "roughness_scale", "metallic_scale", "normal_strength",
                                         "occlusion_strength", "emissive"))
    if settings["mapping"] not in ("uv", "world"):
        fail(where + ".settings.mapping", "is not uv or world")
    for name in ("tiling", "offset", "world_tile_size"):
        numbers(settings[name], "%s.settings.%s" % (where, name), 2)
    numbers(settings["tint"], where + ".settings.tint", 3)
    for name in ("rotation", "roughness_scale", "metallic_scale", "normal_strength", "occlusion_strength"):
        number(settings[name], "%s.settings.%s" % (where, name))
    emissive = settings["emissive"]
    if emissive is not None:
        need(emissive, where + ".settings.emissive", ("colour", "strength"))
        numbers(emissive["colour"], where + ".settings.emissive.colour", 3)
        number(emissive["strength"], where + ".settings.emissive.strength")
    breakup = settings.get("breakup")
    if breakup is not None:
        need(breakup, where + ".settings.breakup", ("macro", "detail_normal"))
        number(breakup["macro"], where + ".settings.breakup.macro")
        number(breakup["detail_normal"], where + ".settings.breakup.detail_normal")


# Checks the optional engine neutral description of a material entry.
def validate_description(found, where):
    if found is None:
        return
    need(found, where, ("features", "depth_off", "overrides", "not_carried"))
    for name in ("features", "depth_off", "not_carried"):
        if not isinstance(found[name], list) or any(item not in FEATURES for item in found[name]):
            fail("%s.%s" % (where, name), "is not a list of known features")
    need(found["overrides"], where + ".overrides", ("blend", "model", "two_sided"))
    if found["overrides"]["blend"] not in BLENDS:
        fail(where + ".overrides.blend", "is not opaque, masked or translucent")
    if found["overrides"]["model"] not in MODELS:
        fail(where + ".overrides.model", "is not a known surface model")
    if not isinstance(found["overrides"]["two_sided"], bool):
        fail(where + ".overrides.two_sided", "is not true or false")


# Returns a material's description. An entry without one gets the 0.4.3 meaning: no features, its own blend and
# two sided setting and the standard model.
def description_of(entry):
    found = entry.get("description")
    if found is not None:
        return found
    return {"features": [], "depth_off": [], "not_carried": [],
            "overrides": {"blend": entry["blend"], "model": "standard", "two_sided": bool(entry["two_sided"])}}


# Returns the asset name for a texture file, for example Textures/OakPlanks_BaseColor.jpg becomes
# T_OakPlanks_BaseColor.
def texture_asset_name(file):
    stem = file.split("/")[-1].rsplit(".", 1)[0]
    return "T_" + re.sub(r"[^A-Za-z0-9_-]", "_", stem)[:120]


# Returns True when a material key is a decal's: the library names its decals Decal..., and a decal picture must stay
# sharp close up (issue 125).
def is_decal_key(key):
    return key.lower().startswith("decal")


# Returns the textures to import: one entry for each file the materials use, with its asset name, the channel it
# is read as, whether it is sRGB and whether only decals show it. A file used for two channels keeps the first, which only happens with a
# broken file. Two files that would get one name get a number added to the later one.
def texture_list(doc):
    found = {}
    names = set()
    others = set()
    for entry in doc["materials"]:
        decal = is_decal_key(entry["key"])
        for channel in CHANNELS + (PACKED_CHANNEL,) + EXTRA_CHANNELS:
            file = entry["textures"].get(channel)
            if file is not None and not decal:
                others.add(file)
            if file is None or file in found:
                continue
            name = texture_asset_name(file)
            base = name
            count = 1
            while name.lower() in names:
                count += 1
                name = "%s_%d" % (base, count)
            names.add(name.lower())
            found[file] = {"file": file, "asset": name, "channel": channel, "srgb": channel in SRGB_CHANNELS,
                           "decal": decal}
    for file in others:
        found[file]["decal"] = False
    return list(found.values())


# Returns the material entry for a key, or None.
def material_by_key(doc, key):
    for entry in doc["materials"]:
        if entry["key"] == key:
            return entry
    return None
