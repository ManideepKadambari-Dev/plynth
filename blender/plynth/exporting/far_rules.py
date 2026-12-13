import math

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


# The window glow of the far version (issue 221). A second picture holds, for each pixel, the window's lit value in red
# and whether the pixel is window glass in green. The engine lights a window when its value is under the share of lit
# windows, the same rule the night windows of the master use near the building (master.py NIGHT_CODE), so a window is
# lit up close and far away alike. These match the master's InteriorRoomSize and the collection's LitShare defaults.
GLOW_SUFFIX = "_Glow.png"
ROOM_WIDTH = 4.0
ROOM_HEIGHT = 3.0
LIT_SHARE = 0.6
# A face pointing less sideways than this (the length of its normal without the height) is a roof or a floor, which
# has no lit windows.
MIN_SIDEWAYS = 0.3
# The side a window faces is one of this many directions, and its value an integer hash of its cell and side, as the
# master's night code works them out (NIGHT_CODE), so both give a window exactly the same value.
DIRECTIONS = 64
HASH_OFFSET = 65536
HASH_PRIMES = (73856093, 19349663, 83492791)
HASH_MIX = 1540483477
HASH_BITS = 24
# The engine shifts a window's value by the copy's seed with these, near (master NIGHT_CODE) and far (far_proxy
# GLOW_CODE) alike; the picture holds the value of a copy with no seed.
SEED_DOT = (7.31, 3.77)
# Panes that face the same way and come closer than this, in metres, belong to one window (a fixed pane and a sash on
# either side of a mullion), so the window is lit or dark as a whole.
WINDOW_GAP = 0.25


# Returns the name of the glow picture that goes with a far picture: Name_Far_BaseColor.png gives Name_Far_Glow.png.
def glow_texture_name(texture):
    stem = texture[:-4] if texture.lower().endswith(".png") else texture
    if stem.endswith("_BaseColor"):
        stem = stem[:-len("_BaseColor")]
    return stem + GLOW_SUFFIX


# Says whether a material is glass: marked as glass on import, or named so.
def is_glass_material(name, marked=False):
    return bool(marked) or "glass" in str(name or "").lower()


# Returns the lit value of a window, from 0 up to but not including 1, or None when its face is no wall (no lit window
# there). The position is the middle of the window in metres and the normal points out of the building, both in the
# building's own axes as Blender has them; the engine's Y runs the other way, so both are turned over first. The value
# is the one the master gives a room cell of the same place for a copy with no seed.
def window_value(position, normal, room_width=ROOM_WIDTH, room_height=ROOM_HEIGHT):
    side = side_of(normal)
    if side is None:
        return None
    angle = side * 2.0 * math.pi / DIRECTIONS
    px, py, pz = float(position[0]), -float(position[1]), float(position[2])
    cell_x = int(math.floor((px * math.sin(angle) - py * math.cos(angle)) / room_width))
    cell_y = int(math.floor(pz / room_height))
    return cell_hash(cell_x, cell_y, side)


# Returns which of the DIRECTIONS a normal in Blender's axes faces in the engine's axes, or None when it faces no wall.
def side_of(normal):
    nx, ny, nz = float(normal[0]), -float(normal[1]), float(normal[2])
    length = math.sqrt(nx * nx + ny * ny + nz * nz)
    if length == 0.0 or math.hypot(nx, ny) < MIN_SIDEWAYS * length:
        return None
    return (int(math.floor(math.atan2(ny, nx) * DIRECTIONS / (2.0 * math.pi) + 0.5)) + DIRECTIONS) % DIRECTIONS


# Returns the lit value of each pane group: panes is a list of (corner points, normal of its biggest face), in metres.
# Panes that face the same side out from the middle and come within WINDOW_GAP of each other are one window, which
# gets one value from the middle of its bounds, so the far version's bake and the building's glass agree.
def window_values(panes, middle):
    return [value for value, _ in window_marks(panes, middle)]


# Returns (lit value, room index) of each pane group, as window_values gives the value; room_of(centre, normal) gives
# the room index of a window from the middle of its bounds and its outward normal (room_rules.room_index), 0 when it
# is not given. Glass that faces no wall gets (None, 0).
def window_marks(panes, middle, room_of=None):
    count = len(panes)
    boxes, normals, sides = [], [], []
    for points, normal in panes:
        low = tuple(min(p[axis] for p in points) for axis in range(3))
        high = tuple(max(p[axis] for p in points) for axis in range(3))
        centre = tuple((a + b) / 2.0 for a, b in zip(low, high))
        turned = outward(normal, centre, middle)
        boxes.append((low, high))
        normals.append(turned)
        sides.append(side_of(turned))
    parent = list(range(count))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for i in range(count):
        if sides[i] is None:
            continue
        for j in range(i + 1, count):
            if sides[j] != sides[i]:
                continue
            if all(boxes[i][0][axis] - WINDOW_GAP <= boxes[j][1][axis] and
                   boxes[j][0][axis] - WINDOW_GAP <= boxes[i][1][axis] for axis in range(3)):
                a, b = find(i), find(j)
                if a != b:
                    parent[a] = b
    windows = {}
    for i in range(count):
        windows.setdefault(find(i), []).append(i)
    marks = [(None, 0)] * count
    for members in windows.values():
        if sides[members[0]] is None:
            continue
        low = tuple(min(boxes[i][0][axis] for i in members) for axis in range(3))
        high = tuple(max(boxes[i][1][axis] for i in members) for axis in range(3))
        centre = tuple((a + b) / 2.0 for a, b in zip(low, high))
        value = window_value(centre, normals[members[0]])
        room = int(room_of(centre, normals[members[0]])) if room_of is not None else 0
        for i in members:
            marks[i] = (value, room)
    return marks


# Returns the value of a room cell on a side, from 0 up to but not including 1: the master's integer hash in 32 bits.
def cell_hash(cell_x, cell_y, side):
    mask = 0xFFFFFFFF
    value = (((cell_x + HASH_OFFSET) & mask) * HASH_PRIMES[0]) & mask
    value ^= (((cell_y + HASH_OFFSET) & mask) * HASH_PRIMES[1]) & mask
    value ^= (side * HASH_PRIMES[2]) & mask
    value ^= value >> 13
    value = (value * HASH_MIX) & mask
    value ^= value >> 15
    return (value & ((1 << HASH_BITS) - 1)) / float(1 << HASH_BITS)


# Says whether a window of this value is lit when the share of lit windows is as given.
def is_lit(value, share=LIT_SHARE):
    return value is not None and value < share


# Returns the colour of a glow pixel: the lit value in red, 1 for window glass in green and the window's room index
# over 255 in blue (0 for none), 0 for the rest.
def glow_colour(value, room=0):
    if value is None:
        return (0.0, 0.0, 0.0)
    return (float(value), 1.0, min(max(int(room), 0), 255) / 255.0)


# Returns the groups of faces that touch each other, from the points of each face: one list of face numbers per window.
def face_groups(face_points):
    parent = list(range(len(face_points)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    owner = {}
    for index, points in enumerate(face_points):
        for point in points:
            if point in owner:
                a, b = find(index), find(owner[point])
                if a != b:
                    parent[a] = b
            else:
                owner[point] = index
    groups = {}
    for index in range(len(face_points)):
        groups.setdefault(find(index), []).append(index)
    return sorted(groups.values())


# Returns the normal turned to point away from the middle of the building, looking only at the sideways part.
def outward(normal, position, middle):
    away = (position[0] - middle[0]) * normal[0] + (position[1] - middle[1]) * normal[1]
    return tuple(normal) if away >= 0.0 else tuple(-c for c in normal)
