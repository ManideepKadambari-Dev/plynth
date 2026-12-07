# Says which plynth_kind is part of the shell. Everything else that is built is a part, so a new kind of part
# needs no edit here. Plain Python with no Blender.

SHELL_KINDS = ("walls", "floor", "ceiling", "slab", "roof")
# Objects that are neither shell nor part: they keep their own files or never reach one.
OTHER_KINDS = ("kit", "instance", "collision", "light", "sun", "group", "lod")
# The kinds the parts file names as they are; any other part kind is written as "part".
NAMED_PART_KINDS = ("item", "dressing", "door", "window", "stair", "railing")


# Says whether the kind belongs to the shell.
def is_shell(kind):
    return kind in SHELL_KINDS


# Says whether the kind is a part: built, not shell and not one of the objects that stand apart.
def is_part(kind):
    return bool(kind) and kind not in SHELL_KINDS and kind not in OTHER_KINDS


# Returns the kind the parts file writes for a part's kind.
def parts_file_kind(kind):
    return kind if kind in NAMED_PART_KINDS else "part"


FNV_START = 14695981039346656037
FNV_STEP = 1099511628211
VARIANT_DIGITS = 6


# Returns the name core gives a variant (EngineLibrary.h libraryVariantName): empty for the plain asset, else 6 hex
# digits of the FNV-1a hash of its hidden parts and its slot materials. hidden is a list of part names, materials a
# list of (slot material name, library material id) pairs.
def variant_name(hidden, materials):
    hidden = sorted(hidden)
    materials = sorted(materials)
    if not hidden and not materials:
        return ""
    text = "hidden" + "".join("|" + part for part in hidden) + "|materials"
    text += "".join("|%s=%s" % (slot, material) for slot, material in materials)
    value = FNV_START
    for byte in text.encode("utf-8"):
        value = ((value ^ byte) * FNV_STEP) & 0xFFFFFFFFFFFFFFFF
    return ("%016x" % value)[:VARIANT_DIGITS]
