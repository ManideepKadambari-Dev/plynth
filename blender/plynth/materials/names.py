import os
import re

from . import map_math

BASE_COLOR = {"basecolor", "albedo", "diffuse", "diff", "color", "colour", "col", "base"}
NORMAL = {"normal", "nor", "nrm", "norm"}
ROUGHNESS = {"roughness", "rough", "rgh"}
GLOSSINESS = {"gloss", "glossiness", "smoothness", "smooth"}
METALLIC = {"metallic", "metalness", "metal", "mtl"}
OPACITY = {"opacity", "alpha", "mask"}
OCCLUSION = {"ao", "ambientocclusion", "occlusion", "ambient"}
PACKED = {"arm", "orm", "mra", "rma", "ordp"}
IGNORED = {"preview", "thumb", "thumbnail", "cavity", "curvature", "curv"}
EMISSION = {"emission", "emissive", "emit", "glow"}
HEIGHT = {"height", "displacement", "disp", "bump"}
SPECULAR = {"specular", "spec"}
TRANSMISSION = {"transmission"}
TRANSLUCENCY = {"translucency"}
SUBSURFACE = {"subsurface", "sss"}
SHEEN = {"sheen", "fuzz"}
COAT = {"coat", "clearcoat"}
DIRECTX = {"dx", "directx"}
OPENGL = {"gl", "opengl"}
# Words that stand in for a better one of the same channel: a diffuse beside a base color, a bump beside a
# displacement map.
LOW_RANK = {"diffuse", "diff", "bump"}
# Short channel words of Unreal style names (T_Rock_BC, T_Rock_N). They count only as the last word of a name
# with words before it, so a leading T or M is never read as one.
SHORT = {"bc": "base_color", "d": "base_color", "n": "normal", "r": "roughness", "m": "metallic"}
# Which channel each colour of a packed map holds: red, green, blue.
PACKED_LAYOUTS = {"arm": ("occlusion", "roughness", "metallic"), "orm": ("occlusion", "roughness", "metallic"),
                  "mra": ("metallic", "roughness", "occlusion"), "rma": ("roughness", "metallic", "occlusion"),
                  "ordp": ("occlusion", "roughness", "height")}
# Words at the end of a name that say nothing about the channel: conventions, sizes, versions, LODs and UDIMs.
TRAILING = DIRECTX | OPENGL | {"map", "tex", "texture", "srgb", "linear", "udim"}
TRAILING_PATTERN = re.compile(r"\d+(?:\.\d+)?k?|k|v\d+|lod\d*|\d+x\d+")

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


JOINED = {("clear", "coat"): "clearcoat", ("direct", "x"): "directx", ("open", "gl"): "opengl", ("or", "dp"): "ordp"}
# Word pairs that name one channel word, so the first word stays part of it in a set key.
COMPOUNDS = {("base", "color"), ("base", "colour"), ("ambient", "occlusion")}


# Splits a file name into lower case tokens at _ - space and dot, and where a lower case letter or digit
# meets a capital (NormalDX gives normal and dx). Words split at a capital inside one word are joined again:
# clear coat, direct x, open gl and or dp (ORDp).
def tokens(filename):
    stem = os.path.splitext(os.path.basename(filename))[0]
    stem = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", stem)
    stem = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", stem)
    parts = [part.lower() for part in re.split(r"[_\-\s.]+", stem) if part]
    merged = []
    for part in parts:
        if merged and (merged[-1], part) in JOINED:
            merged[-1] = JOINED[(merged[-1], part)]
        else:
            merged.append(part)
    return merged


# Says whether a word at the end of a name says nothing about the channel (4k, dx, v2, lod0).
def is_trailing(word):
    return word in TRAILING or TRAILING_PATTERN.fullmatch(word) is not None


# Finds the channel word of a list of words: the last word that is not a size, convention, version or LOD
# word decides, and when it names no channel the name has none (Rusty_Metal_Sheet_Grunge is not metallic).
# Returns (kind, first, last): the channel and the positions of its first and last word, or (None, None,
# None). Two words can name one channel (coat roughness, base color), and a colour word right before an
# opacity word names a base color whose alpha holds the opacity (Leaf_BaseColor_Alpha).
def find_channel(parts, table=None):
    table = TABLE if table is None else table
    last = len(parts) - 1
    while last >= 0 and is_trailing(parts[last]):
        last -= 1
    if last < 0:
        return None, None, None
    word = parts[last]
    if last > 0 and (parts[last - 1], word) in PAIRS:
        return PAIRS[(parts[last - 1], word)], last - 1, last
    kind = table.get(word)
    if kind is None and last > 0:
        kind = SHORT.get(word)
    if kind is None:
        return None, None, None
    first = last
    if kind == "opacity" and last > 0 and table.get(parts[last - 1]) == "base_color":
        kind = "base_color"
        first = last - 1
    if first > 0 and (parts[first - 1], parts[first]) in COMPOUNDS:
        first -= 1
    return kind, first, last


# Says whether a name says its picture holds the opacity in its alpha beside the base color (BaseColor_Alpha).
def alpha_is_opacity(filename, table=None):
    parts = tokens(filename)
    kind, first, last = find_channel(parts, table)
    return kind == "base_color" and first != last and (table or TABLE).get(parts[last]) == "opacity"


# Returns 0 when the channel word of a name stands in for a better one (diffuse, bump), else 1.
def word_rank(filename, table=None):
    parts = tokens(filename)
    _, first, last = find_channel(parts, table)
    return 0 if first is not None and any(part in LOW_RANK for part in parts[first:last + 1]) else 1


# Returns the channels a packed map holds as ((channel, colour index), ...): ARM and ORM hold occlusion,
# roughness and metallic in red, green and blue, MRA, RMA and ORDp their own orders. A packed name without
# a known order is read as ORM.
def packed_layout(filename):
    parts = tokens(filename)
    _, _, last = find_channel(parts)
    order = PACKED_LAYOUTS.get(parts[last] if last is not None else None, PACKED_LAYOUTS["orm"])
    return tuple((channel, index) for index, channel in enumerate(order))


# Says what a file name means: (kind, convention). kind is base_color, normal, roughness, gloss, metallic,
# opacity, occlusion, packed, ignored or one of the extra channels, or None; convention is opengl, directx or
# None. The last word decides, because the channel comes last in most names (metal_plate_diff is a base color).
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


# Returns {channel: file} for the files. When several fit a channel the channel word decides first (a
# displacement map before a bump map), then the largest by rank(file).
def match(files, rank=lambda path: 0):
    groups = group(files)
    return {channel: max(found, key=lambda path: (word_rank(path), rank(path), path))
            for channel, found in groups["channels"].items()}


# Returns the UDIM tile number a file name ends with (Wood_BaseColor.1002.png gives 1002), or None.
def udim_of(filename):
    return map_math.udim_of(tokens(filename))


# Returns 1 for a file that is no UDIM tile or the first tile 1001, 0 for any other tile, so a set of tiles that
# cannot be laid out on a material uses its first tile.
def udim_rank(filename):
    return 1 if udim_of(filename) in (None, map_math.UDIM_FIRST) else 0
