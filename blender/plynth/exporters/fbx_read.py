"""Reads what the file checks need from a written binary FBX file without importing it into Blender (issue 173): the
mesh and light objects with their names, plynth_kind and plynth_id, their places and sizes, and the triangles of
each mesh. Only the point and corner lists of the meshes are unpacked, one mesh at a time, and every other list is
skipped, so a large file needs little time and memory. Plain Python with numpy, so it also runs without Blender.
"""
import math
import struct
import zlib

import numpy as np

MAGIC = b"Kaydara FBX Binary  \x00\x1a\x00"
# The parts of the file that are read; every other part is skipped unread.
TOP_LEVEL = ("GlobalSettings", "Objects", "Connections")
GEOMETRY_LISTS = ("Vertices", "PolygonVertexIndex")
ARRAY_TYPES = {b"f": "<f4", b"d": "<f8", b"l": "<i8", b"i": "<i4", b"b": "<i1"}
SCALAR_TYPES = {b"Y": "<h", b"C": "<?", b"I": "<i", b"F": "<f", b"D": "<d", b"L": "<q"}
# The axes of the files Plynth writes (Y up, -Z forward, X right) as UpAxis, UpAxisSign, FrontAxis, FrontAxisSign,
# CoordAxis, CoordAxisSign, and the turn Blender's importer gives them: FBX (x, y, z) is Blender (x, -z, y).
PLYNTH_AXES = (1, 1, 2, 1, 0, 1)
TO_BLENDER = ((1.0, 0.0, 0.0), (0.0, 0.0, -1.0), (0.0, 1.0, 0.0))
# Transform properties Blender's exporter never sets on its objects. A file with any of them set is read the old way.
ZERO_PROPERTIES = (b"PreRotation", b"PostRotation", b"RotationOffset", b"RotationPivot", b"ScalingOffset",
                   b"ScalingPivot", b"GeometricTranslation", b"GeometricRotation")
ONE_PROPERTIES = (b"GeometricScaling",)


class Unreadable(Exception):
    """A file this reader does not follow, so the caller reads it the old way."""


class Node:
    """One part of the file: its name, its values (lists as ArrayRef, unpacked later) and the parts inside it."""
    __slots__ = ("name", "props", "children")

    # Keeps the name, values and inner parts.
    def __init__(self, name, props, children):
        self.name = name
        self.props = props
        self.children = children

    # Returns the first part inside this one with the name, or None.
    def child(self, name):
        return next((c for c in self.children if c.name == name), None)


class ArrayRef:
    """Where a list value sits in the file, so it is unpacked only when needed."""
    __slots__ = ("kind", "length", "encoding", "offset", "size")

    # Keeps the list's type, length, packing and place.
    def __init__(self, kind, length, encoding, offset, size):
        self.kind = kind
        self.length = length
        self.encoding = encoding
        self.offset = offset
        self.size = size


# Reads the parts of the file the checks need and returns (version, top level parts by name).
def read_file(handle):
    if handle.read(len(MAGIC)) != MAGIC:
        raise Unreadable("not a binary FBX file")
    version = struct.unpack("<I", handle.read(4))[0]
    wide = version >= 7500
    top = {}
    while True:
        node = read_node(handle, wide, ())
        if node is None:
            break
        if node is not False:
            top[node.name] = node
    return version, top


# Says whether a part at this place in the file is read. path holds the names of the parts around it.
def wanted(path, name):
    if not path:
        return name in TOP_LEVEL
    if path[0] == "Objects":
        if len(path) == 1:
            return name in ("Model", "Geometry")
        if path[-1] == "Geometry":
            return name in GEOMETRY_LISTS
        if path[-1] == "Model":
            return name == "Properties70"
        return path[-1] == "Properties70" and name == "P"
    return True


# Reads one part and the parts inside it. Returns None at the end of a list of parts and False for a part that
# is skipped.
def read_node(handle, wide, path):
    if wide:
        end, count, _ = struct.unpack("<QQQ", handle.read(24))
    else:
        end, count, _ = struct.unpack("<III", handle.read(12))
    name_length = handle.read(1)[0]
    if end == 0:
        return None
    name = handle.read(name_length).decode("ascii", "replace")
    if not wanted(path, name):
        handle.seek(end)
        return False
    props = [read_value(handle) for _ in range(count)]
    children = []
    sentinel = 25 if wide else 13
    inner = path + (name,)
    while handle.tell() < end - sentinel:
        child = read_node(handle, wide, inner)
        if child is None:
            break
        if child is not False:
            children.append(child)
    handle.seek(end)
    return Node(name, props, children)


# Reads one value of a part. Lists are not read, only where they are; raw data is skipped.
def read_value(handle):
    kind = handle.read(1)
    if kind in SCALAR_TYPES:
        form = SCALAR_TYPES[kind]
        return struct.unpack(form, handle.read(struct.calcsize(form)))[0]
    if kind == b"S":
        size = struct.unpack("<I", handle.read(4))[0]
        return handle.read(size)
    if kind == b"R":
        size = struct.unpack("<I", handle.read(4))[0]
        handle.seek(size, 1)
        return None
    if kind in ARRAY_TYPES:
        length, encoding, size = struct.unpack("<III", handle.read(12))
        offset = handle.tell()
        handle.seek(size, 1)
        return ArrayRef(kind, length, encoding, offset, size)
    raise Unreadable("unknown value type %r" % kind)


# Unpacks one list value into a numpy array.
def read_array(handle, ref):
    handle.seek(ref.offset)
    data = handle.read(ref.size)
    if ref.encoding == 1:
        data = zlib.decompress(data)
    elif ref.encoding != 0:
        raise Unreadable("unknown list packing")
    values = np.frombuffer(data, dtype=ARRAY_TYPES[ref.kind])
    if len(values) != ref.length:
        raise Unreadable("a list has the wrong length")
    return values


# The name of an object as Blender gives it: the part of the FBX name before its class.
def object_name(value):
    return value.split(b"\x00\x01")[0].decode("utf-8", "replace")


# The properties of a part's Properties70 by name, each as its list of values after the four headings.
def properties(node):
    table = node.child("Properties70")
    found = {}
    if table is None:
        return found
    for entry in table.children:
        if entry.name == "P" and entry.props and isinstance(entry.props[0], bytes):
            found[entry.props[0]] = entry.props[4:]
    return found


# Three numbers of a property, or the default when it is not there.
def vector(props, name, default):
    values = props.get(name)
    if values is None:
        return default
    if len(values) < 3:
        raise Unreadable("a property has too few numbers")
    return tuple(float(v) for v in values[:3])


# One text property, or None.
def text(props, name):
    values = props.get(name)
    if not values:
        return None
    value = values[0]
    if isinstance(value, bytes):
        return value.decode("utf-8", "replace")
    return str(value)


# The product of two 4 by 4 matrices.
def multiply(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


# The matrix of a place, a turn in degrees (about X, then Y, then Z) and a size.
def local_matrix(place, turn, size):
    x, y, z = (math.radians(v) for v in turn)
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    rotation = [[cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz],
                [cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz],
                [-sy, sx * cy, cx * cy]]
    out = [[rotation[i][j] * size[j] for j in range(3)] + [place[i]] for i in range(3)]
    out.append([0.0, 0.0, 0.0, 1.0])
    return out


# The matrix of one object in its parent, from its Properties70. Raises Unreadable for a transform part Blender's
# exporter does not write, since the importer treats those in ways this reader does not follow.
def object_matrix(props):
    for name in ZERO_PROPERTIES:
        if any(abs(v) > 1e-12 for v in vector(props, name, (0.0, 0.0, 0.0))):
            raise Unreadable("an object has a pivot, offset or extra turn")
    for name in ONE_PROPERTIES:
        if any(abs(v - 1.0) > 1e-12 for v in vector(props, name, (1.0, 1.0, 1.0))):
            raise Unreadable("an object has a geometric size")
    order = props.get(b"RotationOrder")
    if order and int(order[0]) != 0:
        raise Unreadable("an object turns in another order")
    return local_matrix(vector(props, b"Lcl Translation", (0.0, 0.0, 0.0)),
                        vector(props, b"Lcl Rotation", (0.0, 0.0, 0.0)),
                        vector(props, b"Lcl Scaling", (1.0, 1.0, 1.0)))


# The factor between Blender units and FBX units of the open scene, as Blender's FBX add-on works it out: 100 times
# the unit scale, or 1 without units. 100 outside Blender.
def blender_unit_factor():
    try:
        import bpy
        units = bpy.context.scene.unit_settings
        return 1.0 if units.system == "NONE" else 100.0 * units.scale_length
    except Exception:
        return 100.0


# The matrix Blender's importer puts in front of every object without a parent: the turn from the file's axes and
# the size from its unit. Only the axes Plynth writes are known; any other gives Unreadable.
def import_matrix(settings):
    props = properties(settings) if settings is not None else {}
    axes = tuple(int(props.get(name, [default])[0]) for name, default in (
        (b"UpAxis", 1), (b"UpAxisSign", 1), (b"FrontAxis", 2), (b"FrontAxisSign", 1), (b"CoordAxis", 0),
        (b"CoordAxisSign", 1)))
    if axes != PLYNTH_AXES:
        raise Unreadable("the file has other axes")
    scale = float(props.get(b"UnitScaleFactor", [1.0])[0]) / blender_unit_factor()
    out = [[TO_BLENDER[i][j] * scale for j in range(3)] + [0.0] for i in range(3)]
    out.append([0.0, 0.0, 0.0, 1.0])
    return out


# The world bounds of a local box under a matrix, as Blender's scene.world_bounds gives them from its eight corners.
def box_bounds(matrix, low, high):
    corners = [(x, y, z) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])]
    points = [[sum(matrix[i][k] * c[k] for k in range(3)) + matrix[i][3] for i in range(3)] for c in corners]
    return [min(p[i] for p in points) for i in range(3)], [max(p[i] for p in points) for i in range(3)]


# Returns the local box, the number of points and the triangles of one Geometry part, unpacking its lists one at a
# time. An empty mesh has the box of Blender's empty bound_box, all zero.
def geometry_measure(handle, node):
    points_node = node.child("Vertices")
    corners_node = node.child("PolygonVertexIndex")
    low = high = (0.0, 0.0, 0.0)
    count = 0
    if points_node is not None and points_node.props and isinstance(points_node.props[0], ArrayRef):
        points = read_array(handle, points_node.props[0])
        if len(points) % 3:
            raise Unreadable("a point list is not in threes")
        count = len(points) // 3
        if count:
            grid = points.reshape(-1, 3)
            low = tuple(float(v) for v in grid.min(axis=0))
            high = tuple(float(v) for v in grid.max(axis=0))
        del points
    triangles = 0
    if corners_node is not None and corners_node.props and isinstance(corners_node.props[0], ArrayRef):
        corners = read_array(handle, corners_node.props[0])
        triangles = len(corners) - 2 * int(np.count_nonzero(corners < 0))
        del corners
    return low, high, count, triangles


# Reads a written binary FBX file and returns one dict per mesh and light object, in the order of the file:
# {"name", "kind", "id", "min", "max", "triangles", "points"}, kind and id from plynth_kind and plynth_id, min and
# max the world bounds Blender's importer would give it and points the number of its points. A light also has
# "light": True, with min and max None and no triangles. Raises Unreadable for anything this reader does not follow.
def read_objects(filepath):
    with open(filepath, "rb") as handle:
        _, top = read_file(handle)
        objects = top.get("Objects")
        if objects is None:
            raise Unreadable("the file has no objects")
        models = {}
        geometries = {}
        for node in objects.children:
            if len(node.props) < 3 or not isinstance(node.props[0], int) or not isinstance(node.props[1], bytes):
                raise Unreadable("an object has no id")
            (models if node.name == "Model" else geometries)[node.props[0]] = node
        parent_of = {}
        geometry_of = {}
        connections = top.get("Connections")
        for link in (connections.children if connections is not None else []):
            if link.name != "C" or len(link.props) < 3 or link.props[0] != b"OO":
                continue
            child, parent = link.props[1], link.props[2]
            if child in geometries and parent in models:
                geometry_of[parent] = child
            elif child in models:
                parent_of[child] = parent
        for node in models.values():
            if node.props[2] not in (b"Mesh", b"Light", b"Null"):
                raise Unreadable("the file has an object of another type")
        top_matrix = import_matrix(top.get("GlobalSettings"))
        own = {model_id: object_matrix(properties(node)) for model_id, node in models.items()}

        # The world matrix of an object: its parents' matrices in turn, then the importer's own.
        def world(model_id, seen=()):
            parent = parent_of.get(model_id, 0)
            if parent == 0:
                return multiply(top_matrix, own[model_id])
            if parent not in models or parent in seen or models[parent].props[2] == b"Light":
                raise Unreadable("an object has a parent this reader does not follow")
            return multiply(world(parent, seen + (model_id,)), own[model_id])

        found = []
        for model_id, node in models.items():
            kind = node.props[2]
            if kind == b"Null":
                continue
            props = properties(node)
            entry = {"name": object_name(node.props[1]), "kind": text(props, b"plynth_kind"),
                     "id": text(props, b"plynth_id")}
            if kind == b"Light":
                world(model_id)
                entry.update({"min": None, "max": None, "triangles": 0, "points": 0, "light": True})
                found.append(entry)
                continue
            geometry = geometries.get(geometry_of.get(model_id))
            if geometry is None:
                raise Unreadable("a mesh object has no mesh")
            low, high, count, triangles = geometry_measure(handle, geometry)
            bounds = box_bounds(world(model_id), low, high)
            entry.update({"min": bounds[0], "max": bounds[1], "triangles": triangles, "points": count})
            found.append(entry)
        return found


# Returns read_objects of the file, or None when it cannot read it for any reason, so the caller imports the file
# the old way.
def inspect(filepath):
    try:
        return read_objects(filepath)
    except Exception as error:
        print("fbx read: %s is read the old way (%s)" % (filepath, error))
        return None
