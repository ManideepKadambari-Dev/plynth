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
