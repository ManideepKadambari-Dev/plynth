import hashlib

# Bump this when the export changes what a mesh holds in a way its data does not show, so every hash changes once.
MAKER_VERSION = 1
# Points are rounded to this many digits (metres) before they are hashed, so float noise does not change a hash.
POSITION_DIGITS = 5
SKIPPED = ("position",)
# The attributes the export puts on a mesh for its own steps (the inside flags, the opening sides and the like) start with
# this. They are not part of the mesh a game engine gets, so they do not change its hash or tell two parts apart.
HELPER_PREFIX = "plynth_"


# Says whether a mesh attribute is data of the mesh itself: not the position, a hidden one or one of the export's helpers.
def is_mesh_data(name):
    return name not in SKIPPED and not name.startswith(".") and not name.startswith(HELPER_PREFIX)


# Returns the SHA-1 of named arrays and slot names with the maker version mixed in, as 40 lower case hex digits.
# parts is a list of (name, numpy array) in a fixed order; slot_names is the material slot names in slot order.
def digest(parts, slot_names, version=MAKER_VERSION):
    import numpy as np
    found = hashlib.sha1()
    found.update(("plynth-mesh|%d|" % version).encode("utf-8"))
    for name in slot_names:
        found.update(("slot|%s|" % name).encode("utf-8"))
    for name, array in parts:
        array = np.ascontiguousarray(array)
        found.update(("array|%s|%s|%s|" % (name, array.dtype.str, array.shape)).encode("utf-8"))
        found.update(array.tobytes())
    return found.hexdigest()


# Returns the corner normals of a mesh as an (corners, 3) array, or the face normals when the mesh has none.
def corner_normals(mesh):
    import numpy as np
    try:
        values = np.zeros(len(mesh.loops) * 3, dtype=np.float32)
        mesh.corner_normals.foreach_get("vector", values)
        return values.reshape(-1, 3)
    except (AttributeError, RuntimeError, TypeError):
        values = np.zeros(len(mesh.polygons) * 3, dtype=np.float32)
        if len(mesh.polygons):
            mesh.polygons.foreach_get("normal", values)
        return values.reshape(-1, 3)


# Returns the hash of a mesh object: its points, corners, faces, normals, every UV map and attribute by name, and its
# slot names. Selection and other editing state is not in it, so the same building gives the same hash in any session.
def object_hash(obj):
    import numpy as np
    from .share_repeats import read_attribute
    mesh = obj.data
    points = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    parts = [("points", np.round(points.reshape(-1, 3), POSITION_DIGITS))]
    corners = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", corners)
    starts = np.zeros(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    parts += [("corners", corners), ("starts", starts), ("normals", np.round(corner_normals(mesh), 4))]
    for attribute in sorted(mesh.attributes, key=lambda a: a.name):
        if not is_mesh_data(attribute.name):
            continue
        values = read_attribute(attribute)
        if values is None:
            continue
        if np.issubdtype(values.dtype, np.floating):
            values = np.round(values, POSITION_DIGITS)
        parts.append(("attribute:%s:%s" % (attribute.name, attribute.domain), values))
    return digest(parts, [m.name if m is not None else "" for m in mesh.materials])
