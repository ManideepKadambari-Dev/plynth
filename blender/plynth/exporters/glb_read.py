import json
import struct

GLB_MAGIC = b"glTF"
JSON_CHUNK = 0x4E4F534A
TRIANGLES = 4


# Reads the JSON part of a GLB file. Returns the parsed document, or None when the file is not a GLB this reader
# knows (version 2 with the JSON chunk first).
def read_document(filepath):
    try:
        with open(filepath, "rb") as handle:
            header = handle.read(12)
            if len(header) < 12 or header[:4] != GLB_MAGIC or struct.unpack("<I", header[4:8])[0] != 2:
                return None
            chunk = handle.read(8)
            if len(chunk) < 8:
                return None
            length, kind = struct.unpack("<II", chunk)
            if kind != JSON_CHUNK:
                return None
            return json.loads(handle.read(length).decode("utf-8"))
    except (OSError, ValueError, UnicodeDecodeError):
        return None


# Multiplies two 4 by 4 matrices kept as lists of rows.
def multiply(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(4)) for c in range(4)] for r in range(4)]


# Returns the matrix of a glTF node as rows: its own matrix, or its translation, rotation and scale put together.
def node_matrix(node):
    if "matrix" in node:
        m = node["matrix"]
        return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
    tx, ty, tz = node.get("translation", (0.0, 0.0, 0.0))
    x, y, z, w = node.get("rotation", (0.0, 0.0, 0.0, 1.0))
    sx, sy, sz = node.get("scale", (1.0, 1.0, 1.0))
    rotation = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    scale = (sx, sy, sz)
    rows = [[rotation[r][c] * scale[c] for c in range(3)] for r in range(3)]
    return [rows[0] + [tx], rows[1] + [ty], rows[2] + [tz], [0.0, 0.0, 0.0, 1.0]]


# Turns a point of the file (Y up) into Blender's frame (Z up): (x, y, z) becomes (x, -z, y).
def to_blender(point):
    return [point[0], -point[2], point[1]]


# Returns the low and high corners of the box around the eight corners of a local box moved by a matrix, in
# Blender's frame.
def moved_box(matrix, low, high):
    corners = []
    for x in (low[0], high[0]):
        for y in (low[1], high[1]):
            for z in (low[2], high[2]):
                moved = [sum(matrix[r][c] * v for c, v in enumerate((x, y, z, 1.0))) for r in range(3)]
                corners.append(to_blender(moved))
    return [min(c[i] for c in corners) for i in range(3)], [max(c[i] for c in corners) for i in range(3)]


# Counts the triangles of one primitive: its index count, or its point count without indices, over three. A
# primitive that is not made of triangles counts none.
def primitive_triangles(document, primitive):
    if primitive.get("mode", TRIANGLES) != TRIANGLES:
        return 0
    accessors = document.get("accessors", [])
    index = primitive.get("indices")
    if index is None:
        index = primitive.get("attributes", {}).get("POSITION")
    if index is None or index >= len(accessors):
        return 0
    return int(accessors[index].get("count", 0)) // 3


# Returns the box of a mesh in its own frame from its POSITION accessors' min and max, or None when one is
# missing.
def mesh_box(document, mesh):
    accessors = document.get("accessors", [])
    low, high = None, None
    for primitive in mesh.get("primitives", []):
        index = primitive.get("attributes", {}).get("POSITION")
        if index is None or index >= len(accessors):
            return None
        accessor = accessors[index]
        if "min" not in accessor or "max" not in accessor:
            return None
        a, b = accessor["min"], accessor["max"]
        low = list(a) if low is None else [min(low[i], a[i]) for i in range(3)]
        high = list(b) if high is None else [max(high[i], b[i]) for i in range(3)]
    if low is None:
        return None
    return low, high


# Returns one dict per mesh node of a GLB file, {"name", "kind", "id", "min", "max", "triangles"} with kind and id
# from the node's extras plynth_kind and plynth_id and the box in Blender's frame and metres, or None when the file
# cannot be read this way, so the caller imports it the old way. Reads only the JSON part.
def inspect(filepath):
    document = read_document(filepath)
    if document is None:
        return None
    try:
        nodes = document.get("nodes", [])
        meshes = document.get("meshes", [])
        children = set()
        for node in nodes:
            children.update(node.get("children", []))
        roots = []
        for scene in document.get("scenes", []):
            roots.extend(scene.get("nodes", []))
        if not roots:
            roots = [i for i in range(len(nodes)) if i not in children]
        found = []
        stack = [(index, [[1.0 if r == c else 0.0 for c in range(4)] for r in range(4)]) for index in roots]
        while stack:
            index, parent = stack.pop()
            node = nodes[index]
            matrix = multiply(parent, node_matrix(node))
            for child in node.get("children", []):
                stack.append((child, matrix))
            if "mesh" not in node:
                continue
            mesh = meshes[node["mesh"]]
            box = mesh_box(document, mesh)
            if box is None:
                return None
            low, high = moved_box(matrix, box[0], box[1])
            extras = node.get("extras") or {}
            found.append({"name": node.get("name", ""), "kind": extras.get("plynth_kind"),
                          "id": extras.get("plynth_id"), "min": low, "max": high,
                          "triangles": sum(primitive_triangles(document, p) for p in mesh.get("primitives", []))})
        return sorted(found, key=lambda entry: entry["name"])
    except (KeyError, IndexError, TypeError, ValueError):
        return None
