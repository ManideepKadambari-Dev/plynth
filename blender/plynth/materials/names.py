import os
import re

from . import map_math

BASE_COLOR = {"basecolor", "albedo", "diffuse", "diff", "color", "colour", "col", "base"}
NORMAL = {"normal", "nor", "nrm", "norm"}
ROUGHNESS = {"roughness", "rough", "rgh"}
GLOSSINESS = {"gloss", "glossiness", "smoothness", "smooth"}
METALLIC = {"metallic", "metalness", "metal", "mtl"}
OPACITY = {"opacity", "alpha", "mask"}
# A word that names the opacity only right after a colour word, in the alpha of that picture (AlbedoTransparency).
ALPHA_ONLY = {"transparency"}
OCCLUSION = {"ao", "ambientocclusion", "occlusion", "ambient"}
PACKED = {"arm", "orm", "mra", "rma", "ordp", "mrao", "aorm", "rmo", "mro", "ord", "orh", "ormh", "maskmap"}
IGNORED = {"preview", "thumb", "thumbnail", "cavity", "curvature", "curv"}
EMISSION = {"emission", "emissive", "emit", "glow"}
HEIGHT = {"height", "displacement", "disp", "bump"}
SPECULAR = {"specular", "spec", "refl", "reflection"}
TRANSMISSION = {"transmission"}
TRANSLUCENCY = {"translucency"}
SUBSURFACE = {"subsurface", "sss", "scattering"}
SHEEN = {"sheen", "fuzz"}
COAT = {"coat", "clearcoat"}
DIRECTX = {"dx", "directx"}
OPENGL = {"gl", "ogl", "opengl"}
# Words that stand in for a better one of the same channel: a diffuse beside a base color, a bump beside a
# displacement map.
LOW_RANK = {"diffuse", "diff", "bump"}
# Short channel words of Unreal style names (T_Rock_BC, T_Rock_N). They count only as the last word of a name
# with words before it, so a leading T or M is never read as one.
SHORT = {"bc": "base_color", "d": "base_color", "n": "normal", "r": "roughness", "m": "metallic", "h": "height",
         "e": "emission"}
# Which channel each colour of a packed map holds: red, green, blue and, for four, alpha. None is a colour that
# holds nothing Plynth reads; gloss is a smoothness, which becomes the roughness as one minus its value. MaskMap is
# Unity's: metallic, occlusion, a detail mask and smoothness.
PACKED_LAYOUTS = {"arm": ("occlusion", "roughness", "metallic"), "orm": ("occlusion", "roughness", "metallic"),
                  "mra": ("metallic", "roughness", "occlusion"), "rma": ("roughness", "metallic", "occlusion"),
                  "ordp": ("occlusion", "roughness", "height"), "mrao": ("metallic", "roughness", "occlusion"),
                  "aorm": ("occlusion", "roughness", "metallic"), "rmo": ("roughness", "metallic", "occlusion"),
                  "mro": ("metallic", "roughness", "occlusion"), "ord": ("occlusion", "roughness", "height"),
                  "orh": ("occlusion", "roughness", "height"), "ormh": ("occlusion", "roughness", "metallic", "height"),
                  "maskmap": ("metallic", "occlusion", None, "gloss")}
# The channel each word of a packed name written as one word stands for (OcclusionRoughnessMetallic,
# metallicRoughness, MetallicSmoothness), and the words that count when only two are joined: the short ones are
# too often a material's own name (RoughMetal).
SEQUENCE_WORDS = {"occlusion": "occlusion", "ao": "occlusion", "roughness": "roughness", "rough": "roughness",
                  "metallic": "metallic", "metalness": "metallic", "metal": "metallic", "smoothness": "gloss",
                  "glossiness": "gloss", "height": "height", "displacement": "height"}
SEQUENCE_FULL = {"roughness", "metallic", "metalness", "smoothness", "glossiness"}
SEQUENCE_PAIRS = {("metallic", "roughness"), ("roughness", "metallic"), ("metallic", "gloss")}
SEQUENCE_PATTERN = re.compile(r"occlusion|roughness|metallic|gloss|height")
# The orders in which three channel words standing apart (rock_ao_rough_metal) may name one packed map, with height
# as an optional fourth. Such a name is only read as packed when the picture shows it (split_separated).
SEPARATED_ORDERS = {("occlusion", "roughness", "metallic"), ("metallic", "roughness", "occlusion"),
                    ("roughness", "metallic", "occlusion"), ("occlusion", "roughness", "height")}
# A channel word with the bits of its file after it (DISP16, NRM16).
BITS_PATTERN = re.compile(r"([a-z]+)(?:8|16|32)")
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
         ("subsurface", "radius"): "subsurface_radius", ("sss", "radius"): "subsurface_radius",
         ("specular", "color"): "specular", ("specular", "colour"): "specular", ("spec", "color"): "specular",
         ("spec", "colour"): "specular"}


JOINED = {("clear", "coat"): "clearcoat", ("direct", "x"): "directx", ("open", "gl"): "opengl", ("or", "dp"): "ordp"}
# Word pairs that name one channel word, so the first word stays part of it in a set key.
COMPOUNDS = {("base", "color"), ("base", "colour"), ("ambient", "occlusion")}


# Returns the channels a packed name written as one word holds, in the order of its colours, or None when the
# word is no such name. A metallic and roughness pair is glTF's: roughness in green, metallic in blue. A metallic
# and smoothness pair is Unity's: metallic in red, smoothness in alpha.
def sequence_layout(word):
    kinds = SEQUENCE_PATTERN.findall(word or "")
    if len(kinds) < 2 or "".join(kinds) != word:
        return None
    if set(kinds) == {"metallic", "roughness"}:
        return (None, "roughness", "metallic")
    if kinds == ["metallic", "gloss"]:
        return ("metallic", None, None, "gloss")
    return tuple(kinds)


# Joins the last words of one part of a name when they name a packed map together: MaskMap, or two to four
# channel words such as OcclusionRoughnessMetallic. Returns the words with those joined into one.
def join_packed(words):
    if len(words) >= 2 and words[-2:] == ["mask", "map"]:
        return words[:-2] + ["maskmap"]
    for count in (5, 4, 3, 2):
        tail = words[-count:]
        if len(tail) != count:
            continue
        plain = tail
        if plain[:2] == ["ambient", "occlusion"]:
            plain = plain[1:]
        kinds = [SEQUENCE_WORDS.get(word) for word in plain]
        if None in kinds or len(set(kinds)) != len(kinds) or not 2 <= len(kinds) <= 4:
            continue
        if len(kinds) == 2 and (tuple(kinds) not in SEQUENCE_PAIRS or not all(w in SEQUENCE_FULL for w in plain)):
            continue
        return words[:-count] + ["".join(kinds)]
    return words


# Returns the channels of a name whose last three or four words, standing apart, are channel words in a known packed
# order (rock_ao_rough_metal gives occlusion, roughness, metallic), or None. Two words never count. A name like this
# can also be one single channel (Rough_Metal_AO, three channels named in a row), so the caller looks at the picture.
def separated_layout(filename):
    parts = tokens(filename)
    end = len(parts)
    while end > 0 and is_trailing(parts[end - 1]):
        end -= 1
    kinds = []
    position = end
    while position > 0 and len(kinds) < 4:
        kind = SEQUENCE_WORDS.get(parts[position - 1])
        if kind is None:
            break
        kinds.append(kind)
        position -= 1
        if kind == "occlusion" and position > 0 and parts[position - 1] == "ambient":
            position -= 1
    kinds.reverse()
    for count in (4, 3):
        found = tuple(kinds[-count:])
        if len(found) != count or len(set(found)) != count:
            continue
        if found in SEPARATED_ORDERS or (count == 4 and found[:3] in SEPARATED_ORDERS and found[3] == "height"):
            return found
    return None


# Moves the files of groups (as group() returns it) whose names are separated packed names into the packed list when
# is_packed(path) says the picture holds several maps, and leaves the others as the single channel their last word
# names. Returns (groups, found): found lists (path, layout, packed) for every such file, for the warning.
def split_separated(groups, is_packed):
    found = []
    for kind in list(groups["channels"]):
        for path in list(groups["channels"][kind]):
            layout = separated_layout(path)
            if layout is None:
                continue
            packed = bool(is_packed(path))
            found.append((path, layout, packed))
            if packed:
                groups["channels"][kind].remove(path)
                groups["packed"].append(path)
        if not groups["channels"][kind]:
            del groups["channels"][kind]
    groups["packed"].sort(key=lambda item: item.lower())
    found.sort(key=lambda item: item[0].lower())
    return groups, found


# Says in words how a separated packed name was read, for an ambiguous_map warning.
def separated_message(path, layout, packed, single):
    name = os.path.basename(path)
    held = ", ".join(layout)
    if packed:
        return ("%s could be one map or a packed picture; its colours differ, so it was read as %s in red, green "
                "and blue." % (name, held))
    return ("%s could be a packed picture (%s) or one map; its colours are the same grey, so it was read as the %s "
            "map." % (name, held, single))


# Splits a file name into lower case tokens at _ - space and dot, and where a lower case letter or digit
# meets a capital (NormalDX gives normal and dx). Words split at a capital inside one word are joined again:
# clear coat, direct x, open gl and or dp (ORDp). Channel words written as one word that name a packed map
# become one token (OcclusionRoughnessMetallic gives occlusionroughnessmetallic).
def tokens(filename):
    stem = os.path.splitext(os.path.basename(filename))[0]
    parts = []
    for piece in re.split(r"[_\-\s.]+", stem):
        piece = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", piece)
        piece = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", piece)
        parts.extend(join_packed([word.lower() for word in piece.split("_") if word]))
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
    kind = "packed" if sequence_layout(word) else table.get(word)
    if kind is None and last > 0:
        kind = SHORT.get(word)
    if kind is None and BITS_PATTERN.fullmatch(word):
        kind = table.get(BITS_PATTERN.fullmatch(word).group(1))
    if kind is None and word in ALPHA_ONLY and last > 0 and table.get(parts[last - 1]) == "base_color":
        kind = "opacity"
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
    return kind == "base_color" and first != last and (
        (table or TABLE).get(parts[last]) == "opacity" or parts[last] in ALPHA_ONLY)


# Returns 0 when the channel word of a name stands in for a better one (diffuse, bump), else 1.
def word_rank(filename, table=None):
    parts = tokens(filename)
    _, first, last = find_channel(parts, table)
    return 0 if first is not None and any(part in LOW_RANK for part in parts[first:last + 1]) else 1


# Returns the channels a packed map holds as ((channel, colour index), ...): ARM and ORM hold occlusion,
# roughness and metallic in red, green and blue, the other packed words and the names written as one word their
# own orders, with index 3 for the alpha. The channel gloss is a smoothness. A packed name without a known order
# is read as ORM.
def packed_layout(filename):
    parts = tokens(filename)
    _, _, last = find_channel(parts)
    word = parts[last] if last is not None else None
    order = sequence_layout(word) or PACKED_LAYOUTS.get(word) or separated_layout(filename) or PACKED_LAYOUTS["orm"]
    return tuple((channel, index) for index, channel in enumerate(order) if channel is not None)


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
