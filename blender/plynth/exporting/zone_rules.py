# The rules that tell the inside of a building from its outside, and the back plane that closes an opening in the
# outside only version. Plain Python with no Blender, so they are tested on their own
# (tests/plain/test_zone_rules.py). interior_split.py and exterior_only.py read the faces out of the meshes and
# apply them.

INSIDE = "inside"
OUTSIDE = "outside"
INSIDE_SUFFIX = "_Inside"
ZONE_PROPERTY = "plynth_zone"
FACE_ATTRIBUTE = "plynth_inside"
LEFT = 0
RIGHT = 1
END = 2
CUT = 4
SIDE_FACES = (LEFT, RIGHT, END)
# Kinds that are inside whole, and kinds a face by face test of what a ray from the face reaches decides (the top of
# a ceiling under the open sky is outside, the top of a floor under another floor is inside).
INSIDE_KINDS = ("item", "dressing")
RAY_KINDS = ("floor", "ceiling", "slab", "roof", "stair")
# Flat single sided surfaces: both of their sides can be seen, so a ray from either side that gets out makes the face outside.
TWO_SIDED_KINDS = ("floor", "ceiling")
BACK_SLOT = "Window_Back"


# Returns the zone word of a face flag: 1 is inside, 0 is outside.
def zone_word(inside):
    return INSIDE if inside else OUTSIDE


# Returns the name an inside piece cut from an object gets.
def inside_name(name):
    return name + INSIDE_SUFFIX


# Returns the zone one object is in from its face flags (1 inside, 0 outside): "inside" when every face is,
# "outside" when none is, None for a mixed or empty object.
def object_zone(flags):
    flags = list(flags)
    if not flags:
        return None
    if all(flags):
        return INSIDE
    if not any(flags):
        return OUTSIDE
    return None


# Returns which faces of a wall mesh are inside, as a list of True and False, and the ids of the walls that are
# inside walls. walls, sides and rooms hold one value for each face: the wall id or None, the side code and the room
# the face looks into or None. neighbours holds for each face the wall ids of the faces that share an edge with it.
# A wall is an inside wall when every face on its left or right looks into a room. Every face of an inside wall is
# inside. On any other wall a face is inside when it looks into a room; the cut faces of an opening, the tops and the
# ends that look into no room are outside. A face with no wall (a top or a bottom) is inside only when every wall
# it touches is an inside wall.
def wall_faces(walls, sides, rooms, neighbours):
    outer = set()
    roomy = set()
    for wall, side, room in zip(walls, sides, rooms):
        if wall is None or side not in (LEFT, RIGHT):
            continue
        (outer if room is None else roomy).add(wall)
    interior = roomy - outer
    found = []
    for wall, side, room, touching in zip(walls, sides, rooms, neighbours):
        if wall is not None:
            found.append(wall in interior or (side in SIDE_FACES and room is not None))
        else:
            found.append(bool(touching) and all(other in interior for other in touching))
    return found, interior


# Returns the zone of a face that no room decides, from what its rays found: True when every ray was stopped by
# something of the building, so nothing outside can see the face.
def enclosed(escaped):
    return not any(escaped)


# Returns the zone of a whole object of a kind no face test decides: items and set dressing are inside, a door or
# window is inside when the wall it stands in is an inside wall, everything else (frames, columns, railings, trim)
# is outside.
def part_inside(kind, in_inside_wall):
    if kind in ("item", "dressing"):
        return True
    if kind in ("door", "window"):
        return bool(in_inside_wall)
    return False


# Returns the four corners of the back plane of one opening, in the order that makes its normal point out. The
# opening's boundary points on the inside (x, y, z) are given with the horizontal unit direction (ax, ay) that points
# out of the building through the opening. The plane lies at the mean depth of those points and spans their sideways
# and vertical range.
def back_plane(points, direction):
    ax, ay = direction
    length = (ax * ax + ay * ay) ** 0.5
    ax, ay = ax / length, ay / length
    tx, ty = -ay, ax
    depth = sum(x * ax + y * ay for x, y, _ in points) / len(points)
    across = [x * tx + y * ty for x, y, _ in points]
    heights = [z for _, _, z in points]
    low, high = min(across), max(across)
    bottom, top = min(heights), max(heights)

    # Returns the point at the sideways position u and the height z on the plane.
    def corner(u, z):
        return (depth * ax + u * tx, depth * ay + u * ty, z)
    return [corner(low, bottom), corner(high, bottom), corner(high, top), corner(low, top)]


# Returns the horizontal unit direction of the axis a tunnel runs along, from the normals of its faces (the axis is
# the direction every normal is flat to), as (x, y), or None when the normals do not fix one. The sign is not
# known. Uses the horizontal parts of the normals: the tunnel of a wall opening has side faces whose normals are
# sideways, so the axis is the horizontal direction the least of them point along.
def tunnel_axis(normals):
    sxx = sxy = syy = 0.0
    for x, y, _ in normals:
        sxx += x * x
        sxy += x * y
        syy += y * y
    if sxx + syy < 1e-9:
        return None
    # The smallest eigenvector of [[sxx, sxy], [sxy, syy]].
    trace = sxx + syy
    determinant = sxx * syy - sxy * sxy
    smallest = trace / 2.0 - ((trace * trace / 4.0 - determinant) ** 0.5 if trace * trace / 4.0 > determinant else 0.0)
    if abs(sxy) > 1e-12:
        vx, vy = smallest - syy, sxy
    elif sxx <= syy:
        vx, vy = 1.0, 0.0
    else:
        vx, vy = 0.0, 1.0
    length = (vx * vx + vy * vy) ** 0.5
    if length < 1e-12:
        return None
    return (vx / length, vy / length)
