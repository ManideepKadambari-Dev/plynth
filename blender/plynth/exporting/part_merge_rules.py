# The rules behind the merged parts of an Unreal send (0.5.6), without Blender, so they are tested on their own
# (tests/plain/test_part_merge_rules.py). exporting/part_merge.py and exporting/kit_merge.py read and change the scene
# and apply them.
#
# Every mesh component costs the engine time each frame, however small its mesh. The small parts that never move
# (trims, frames, bands, rails, posts and the like) are joined into one mesh for each floor, with each material a slot of
# its own so the look stays the same, and the kit pieces a building places join the shell's walls, floors and ceilings.

MERGED_KIND = "merged"
# The most materials one merged mesh holds. Unreal's master material gives a component four copy lanes
# (engines/unreal parameters.COPY_LANES), so every material of a merged mesh keeps a colour and roughness lane.
MAX_SLOTS = 4
# Parts up to this largest side, in metres, are small enough to join.
MAX_SIDE = 4.0
# Kinds that join at any size: details that run along the building.
DETAIL_KINDS = ("trim", "band", "frame", "surround", "railing", "guard", "void_railing", "rafter", "beam",
                "half_timber", "thresholds", "corner_post", "column", "jali", "slat_screen", "door", "window")
# Kinds that always keep a component of their own: props with their own cull distance and shadow rules, stairs and
# gates games walk or open, decals, and lights and fittings that glow.
APART_KINDS = ("item", "dressing", "stair", "gate", "decal", "light", "ceiling_fixture")
# Kinds that are not parts at all (part_kinds.SHELL_KINDS and OTHER_KINDS).
NOT_PARTS = ("walls", "floor", "ceiling", "slab", "roof", "kit", "instance", "collision", "light", "sun", "group",
             "lod")
# The word between a group's parts file and the floor in the name of a floor's file of merged parts.
FILE_WORD = "_Parts_"
# The floor word of merged parts that stand on no floor of the plan.
NO_FLOOR = "Site"
# Marks a copy of a placed kit piece that joins the shell, so the kit's covers do not leave it out.
KIT_COPY_MARK = "plynth_kit_copy"
# The shell surface each kind of kit piece joins, by the plynth kind the shell's surfaces are cut by
# (shape_rules.SURFACE_WORDS). Stairs, roofs, railings and sloped pieces keep their placements.
KIT_SURFACES = {"wall": "walls", "corner": "walls", "opening": "walls", "curved": "walls", "floor": "floor",
                "ceiling": "ceiling"}


# Says whether a part joins its floor's merged mesh: a part kind that is not kept apart, that never moves and shows no
# glow, and that is a detail kind or has a largest side of at most MAX_SIDE metres. size is the part's size along the
# axes.
def merges(kind, size, glows=False, moves=False):
    if not kind or kind in NOT_PARTS or kind in APART_KINDS or glows or moves:
        return False
    if kind in DETAIL_KINDS:
        return True
    return bool(size) and max(size) <= MAX_SIDE


# Returns the floor word of a merged mesh: the floor id with odd characters made "_", or NO_FLOOR for none.
def floor_word(floor_id):
    text = "".join(c if c.isalnum() or c == "_" else "_" for c in str(floor_id or ""))
    return text or NO_FLOOR


# Returns the name of the number-th merged mesh of a floor: <prefix><stem>_Merged_<floor>, then _2, _3 for the next.
def mesh_name(prefix, stem, floor_id, number=1):
    base = "%s%s_Merged_%s" % (prefix, stem, floor_word(floor_id))
    return base if number <= 1 else "%s_%d" % (base, number)


# Returns the file of a floor's merged parts beside the group's parts file: <group stem>_Parts_<floor>.<extension>.
def file_name(group_file, floor_id):
    stem, dot, extension = group_file.rpartition(".")
    if not dot:
        stem, extension = group_file, "fbx"
    return "%s%s%s.%s" % (stem, FILE_WORD, floor_word(floor_id), extension)


# Returns the 16 numbers of the placement of a merged mesh: the building's own frame, as the mesh is in it.
def identity_matrix():
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


# Returns the collision word of a merged mesh for the parts file: "ucx" when it carries collision meshes, else "none".
def collision_word(hull_count):
    return "ucx" if hull_count else "none"


# Returns the shell kind a placed kit piece of this kind joins (walls, floor or ceiling), or None when it keeps its
# placement.
def kit_surface(piece_kind):
    return KIT_SURFACES.get(piece_kind)


# Returns the build slot each generic slot of a kit piece shows at one placement, by generic slot name (S0, S1 and so
# on, in the order of the placement's build slots, as core names them). A slot the placement leaves empty keeps the
# piece's neutral look and is not in the answer.
def kit_slot_map(slots):
    return {"S%d" % number: str(slot) for number, slot in enumerate(list(slots or [])) if slot}
