# The rules behind the far version of a building (issue 124). Plain Python with no Blender, so they are tested on
# their own (tests/plain/test_far_rules.py). exporting/far_proxy.py reads and changes the scene and applies them.

# The kinds that make the far mesh: the shell and the doors and windows that fill its openings. Furniture, parts,
# collision and lights are left out.
SOURCE_KINDS = ("walls", "floor", "ceiling", "slab", "roof", "door", "window")
# The most tries to bring a decimated mesh under its triangle limit.
MAX_TRIES = 4
# Faces pointing down and this close to the lowest point are the underside, which nobody sees from far away.
UNDERSIDE_HEIGHT = 0.05
UNDERSIDE_NORMAL = -0.9


# The zone word interior_split.py gives an object cut off as the inside, and the face attribute it tags faces with
# (1 inside). Both match exporting/zone_rules.py.
INSIDE_ZONE = "inside"
INSIDE_ATTRIBUTE = "plynth_inside"


# Says whether an object of this kind is part of the far mesh.
def is_source_kind(kind):
    return kind in SOURCE_KINDS


# Says whether a whole object stays out of the far mesh: the inside piece of a split, by its zone word.
def is_inside_object(zone):
    return zone == INSIDE_ZONE


# Returns the numbers of the faces the far mesh drops, from the face tags (1 inside): every tagged face, none when
# the mesh has no tags.
def inside_faces(flags):
    if flags is None:
        return []
    return [i for i, flag in enumerate(flags) if flag == 1]


# Returns the registry order of the far step: just after the step that tells inside from outside, so the tags exist.
def step_order(zone_order):
    return zone_order + 0.5


# Returns the decimate ratio that brings a mesh of source triangles down to wanted triangles: 1 when it is already
# small enough, never below a thousandth.
def target_ratio(source, wanted):
    if source <= 0 or wanted >= source:
        return 1.0
    return max(wanted / float(source), 0.001)


# Returns the ratio for the next try after one that left produced triangles with the ratio used, aiming a little
# under the limit so a second try is rarely needed.
def next_ratio(used, produced, wanted):
    if produced <= wanted or produced <= 0:
        return used
    return max(used * (wanted / float(produced)) * 0.95, 0.001)


# Returns the name of the far mesh object: the profile's mesh prefix and <Stem>_Far, where the stem is the job's file
# name without its _Far.fbx end.
def mesh_name(file_name, prefix=""):
    return prefix + stem_of(file_name) + "_Far"


# Returns the material name of the far mesh.
def material_name(file_name):
    return stem_of(file_name) + "_Far"


# Returns the building stem of the far file name.
def stem_of(file_name):
    name = file_name
    if name.lower().endswith(".fbx"):
        name = name[:-4]
    if name.endswith("_Far"):
        name = name[:-4]
    return name


# Returns the island margin for the unwrap, as a share of the picture: four pixels on each side.
def island_margin(texture_size):
    return 4.0 / max(int(texture_size), 1)


# Returns the farthest a bake ray looks, in metres, from the size of the building: a decimated face may lie this far
# off the full surface. A tenth of a metre at least, three metres at most.
def ray_distance(largest_side):
    return min(max(largest_side * 0.02, 0.1), 3.0)
