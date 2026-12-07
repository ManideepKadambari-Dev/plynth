import os
import re

BASE_COLOR = {"basecolor", "albedo", "diffuse", "diff", "color", "colour", "col", "base"}
NORMAL = {"normal", "nor", "nrm", "norm"}
ROUGHNESS = {"roughness", "rough", "rgh"}
GLOSSINESS = {"gloss", "glossiness"}
METALLIC = {"metallic", "metalness", "metal", "mtl"}
OPACITY = {"opacity", "alpha", "mask"}
OCCLUSION = {"ao", "ambientocclusion", "occlusion", "ambient"}
PACKED = {"arm", "orm"}
IGNORED = {"preview", "thumb", "thumbnail"}
EMISSION = {"emission", "emissive", "emit", "glow"}
HEIGHT = {"height", "displacement", "disp", "bump"}
SPECULAR = {"specular", "spec"}
TRANSMISSION = {"transmission"}
TRANSLUCENCY = {"translucency"}
SUBSURFACE = {"subsurface", "sss"}
SHEEN = {"sheen"}
COAT = {"coat", "clearcoat"}
DIRECTX = {"dx", "directx"}
OPENGL = {"gl", "opengl"}

TABLE = {}
for _kind, _words in (("base_color", BASE_COLOR), ("normal", NORMAL), ("roughness", ROUGHNESS),
                      ("gloss", GLOSSINESS), ("metallic", METALLIC), ("opacity", OPACITY),
                      ("occlusion", OCCLUSION), ("packed", PACKED), ("ignored", IGNORED),
                      ("emission", EMISSION), ("height", HEIGHT), ("specular", SPECULAR),
                      ("transmission", TRANSMISSION), ("translucency", TRANSLUCENCY),
                      ("subsurface", SUBSURFACE), ("sheen", SHEEN), ("coat", COAT)):
    for _word in _words:
        TABLE[_word] = _kind


# Two words that name one extra channel together: the second word alone would mean another channel or none.
PAIRS = {("coat", "roughness"): "coat_roughness", ("coat", "rough"): "coat_roughness",
         ("clearcoat", "roughness"): "coat_roughness", ("clearcoat", "rough"): "coat_roughness",
         ("coat", "normal"): "coat_normal", ("clearcoat", "normal"): "coat_normal",
         ("sheen", "roughness"): "sheen_roughness", ("sheen", "rough"): "sheen_roughness",
         ("sheen", "tint"): "sheen_tint", ("specular", "tint"): "specular_tint", ("spec", "tint"): "specular_tint",
         ("subsurface", "radius"): "subsurface_radius", ("sss", "radius"): "subsurface_radius"}


# Splits a file name into lower case tokens at _ - space and dot, and where a lower case letter or digit
# meets a capital (NormalDX gives normal and dx). "clear" followed by "coat" is one word.
def tokens(filename):
    stem = os.path.splitext(os.path.basename(filename))[0]
    stem = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", stem)
    stem = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", stem)
    parts = [part.lower() for part in re.split(r"[_\-\s.]+", stem) if part]
    merged = []
    for part in parts:
        if part == "coat" and merged and merged[-1] == "clear":
            merged[-1] = "clearcoat"
        else:
            merged.append(part)
    return merged


# Finds the channel word of a list of words, the last one that is in the table. Returns (kind, first, last):
# the channel and the positions of its first and last word (two for a pair such as coat roughness), or
# (None, None, None).
def find_channel(parts, table=None):
    table = TABLE if table is None else table
    for position in range(len(parts) - 1, -1, -1):
        if position > 0 and (parts[position - 1], parts[position]) in PAIRS:
            return PAIRS[(parts[position - 1], parts[position])], position - 1, position
        if parts[position] in table:
            return table[parts[position]], position, position
    return None, None, None


# Says what a file name means: (kind, convention). kind is base_color, normal, roughness, gloss, metallic,
# opacity, occlusion, packed, ignored or None; convention is opengl, directx or None. The last known word
# in the name decides, because the channel comes last in most names (metal_plate_diff is a base color).
def classify(filename):
    parts = tokens(filename)
    joined = "".join(parts)
    kind = find_channel(parts)[0]
    convention = None
    if "directx" in joined or any(part in DIRECTX for part in parts):
        convention = "directx"
    elif "opengl" in joined or any(part in OPENGL for part in parts):
        convention = "opengl"
    return kind, convention


# Sorts files into groups: {"channels": {channel: [files]}, "gloss": [...], "packed": [...], "ignored": [...],
# "unmatched": [...]}. Each list is in name order.
def group(files):
    result = {"channels": {}, "gloss": [], "packed": [], "ignored": [], "unmatched": []}
    for path in sorted(files, key=lambda item: item.lower()):
        kind, _ = classify(path)
        if kind is None:
            result["unmatched"].append(path)
        elif kind in ("gloss", "packed", "ignored"):
            result[kind].append(path)
        else:
            result["channels"].setdefault(kind, []).append(path)
    return result


# Returns {channel: file} for the files, taking the largest by rank(file) when several fit a channel.
def match(files, rank=lambda path: 0):
    groups = group(files)
    return {channel: max(found, key=lambda path: (rank(path), path))
            for channel, found in groups["channels"].items()}
