# The rules behind instanced assets and per floor meshes. Plain Python with no Blender, so they are tested on
# their own (tests/plain/test_shape_rules.py). exporting/instances.py and exporting/split_meshes.py read and
# change the scene and apply them.

MIRRORED_WORD = "Mirrored"
GLASS_WORD = "Glass"
INSIDE_WORD = "Inside"
SURFACE_WORDS = {"walls": "Walls", "floor": "Floors", "slab": "Floors", "ceiling": "Ceilings", "roof": "Ceilings"}
SURFACE_ORDER = ("Walls", "Floors", "Ceilings", None)
INSTANCE_KINDS = ("item", "door", "window", "dressing", "railing")
HULL_KINDS = ("item", "dressing")


# Returns the determinant of the upper left 3 by 3 part of a 4 by 4 matrix given as four rows.
def determinant(rows):
    a, b, c = rows[0][0], rows[0][1], rows[0][2]
    d, e, f = rows[1][0], rows[1][1], rows[1][2]
    g, h, i = rows[2][0], rows[2][1], rows[2][2]
    return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)


# Says whether a placement turns the asset inside out, so it needs the mirrored mesh.
def is_mirrored(rows):
    return determinant(rows) < 0.0


# Returns the matrix times a mirror on the asset's own X axis: the first column changes sign.
def with_mirror_x(rows):
    return [[-row[0]] + list(row[1:]) for row in rows]


# Returns the 16 numbers of a 4 by 4 matrix, row by row, rounded so the file does not hold noise.
def flatten(rows):
    return [round(float(value), 9) + 0.0 for row in rows for value in row]


# Returns the name of the mesh of an asset: the base name, with _Mirrored for the mirrored one.
def mesh_name(base, mirrored):
    return "%s_%s" % (base, MIRRORED_WORD) if mirrored else base


# Says whether the largest side of an asset's size is at most the small item size.
def is_small(size, limit):
    return max(size) <= limit if size else False


# Returns the kind the instances file names for a placed object's kind, or None when the kind is not instanced.
def instance_kind(kind):
    return kind if kind in INSTANCE_KINDS else None


# Says whether an instance mesh of this kind gets a convex hull of its own.
def wants_hull(kind):
    return kind in HULL_KINDS


# Returns the ids of the assets to take out: those whose placements number at least two. counts maps a key to
# the number of placements that have a group and a kind that is instanced.
def repeated(counts):
    return sorted(key for key, number in counts.items() if number >= 2)


# Returns the id of the floor that holds a height: the first one whose bottom to top holds it, the first floor for
# a height below all of them, the last for one above, and for a gap between two floors the lower one. floors are
# dictionaries with "id", "bottom" and "top" in plan order; None when there are no floors.
def floor_of(height, floors):
    if not floors:
        return None
    ordered = sorted(floors, key=lambda floor: floor["bottom"])
    for floor in ordered:
        if floor["bottom"] <= height < floor["top"]:
            return floor["id"]
    if height < ordered[0]["bottom"]:
        return ordered[0]["id"]
    lower = [floor for floor in ordered if floor["bottom"] <= height]
    return lower[-1]["id"]


# Returns the slot names cut, in name order, into lists of at most limit names. A limit of zero or less keeps
# them in one list.
def chunk_slots(names, limit):
    ordered = sorted(names)
    if limit <= 0 or len(ordered) <= limit:
        return [ordered] if ordered else []
    return [ordered[start:start + limit] for start in range(0, len(ordered), limit)]


# Returns the name of the number-th mesh of a cut: the base for the first, then base_2, base_3 and so on.
def part_name(base, number):
    return base if number <= 1 else "%s_%d" % (base, number)


# Returns the surface word a shell part's kind is cut into: Walls, Floors (slabs go with floors) or Ceilings (roofs
# go with ceilings), or None for a kind that is not a surface of the shell.
def surface_of(kind):
    return SURFACE_WORDS.get(kind)


# Returns the name of a mesh of one floor: <group mesh>_<floor>, then the surface word (Walls, Floors or Ceilings) when
# the shell is cut by surface, then _Inside for the rooms' side of a split building, then _Glass for translucent
# faces, then the part number when the slot limit cut it.
def floor_mesh_name(group_mesh, floor_id, glass=False, number=1, inside=False, surface=None):
    name = "%s_%s" % (group_mesh, floor_id) if floor_id else group_mesh
    if surface:
        name = "%s_%s" % (name, surface)
    if inside:
        name = "%s_%s" % (name, INSIDE_WORD)
    if glass:
        name = "%s_%s" % (name, GLASS_WORD)
    return part_name(name, number)


# Returns the name of the one glass mesh of a whole building: the floor meshes' name with Glass in place of the floor
# id, and _Inside after it for the rooms' side of a split building.
def glass_mesh_name(group_mesh, inside=False):
    return floor_mesh_name(group_mesh, GLASS_WORD, inside=inside)
