import bpy
import numpy as np
from mathutils import Matrix

from . import Step, will_write
from . import lighten_rules as rules
from ..registry import EXPORT_STEPS

# After the scene checks and every step that changes a mesh, before the lightmap UVs, so the lightmap of a shared
# mesh is made once in the asset's own frame.
ORDER = 56.5
SOURCE_PROPERTY = "plynth_share_source"
MATRIX_PROPERTY = "plynth_share_matrix"
# Blender's custom normals: kept relative to each corner's own normal (compared as they are), or as free normals in
# the object's frame (turned back with the points).
CUSTOM_NORMAL = "custom_normal"


# Returns the placement matrix kept on an object by the prepare step, or None.
def placement_of(obj):
    values = obj.get(MATRIX_PROPERTY)
    if values is None or len(values) != 16:
        return None
    return Matrix([[float(values[r * 4 + c]) for c in range(4)] for r in range(4)])


# How each attribute type is read: the field, the numbers per item and the numpy type.
ATTRIBUTE_FIELDS = {
    "FLOAT": ("value", 1, np.float64), "INT": ("value", 1, np.int64), "INT8": ("value", 1, np.int64),
    "BOOLEAN": ("value", 1, bool), "FLOAT2": ("vector", 2, np.float64), "FLOAT_VECTOR": ("vector", 3, np.float64),
    "INT32_2D": ("value", 2, np.int64), "INT16_2D": ("value", 2, np.int64),
    "FLOAT_COLOR": ("color", 4, np.float64), "BYTE_COLOR": ("color", 4, np.float64),
    "QUATERNION": ("value", 4, np.float64), "FLOAT4X4": ("value", 16, np.float64),
}


# Reads one attribute of a mesh as a numpy array of (items, numbers), or None for a type it does not compare.
def read_attribute(attribute):
    found = ATTRIBUTE_FIELDS.get(attribute.data_type)
    if found is None:
        return None
    field, width, dtype = found
    count = len(attribute.data)
    values = np.zeros(count * width, dtype=dtype)
    if count:
        attribute.data.foreach_get(field, values)
    return values.reshape(count, width)


# Returns the arrays of an object's mesh moved back into the asset's own frame by the inverse of its placement, for
# rules.same_mesh: points, the point of each corner, each face's first corner and slot, the free custom normals
# turned back as "normals", and every other attribute and UV map by name. The shading normals are not compared
# themselves: they follow from the points, the sharp marks and the custom normals, and on tiny faces of detailed
# models the rounding of the placed points alone turns them by more than any tolerance. None when one cannot be
# read.
def local_arrays(obj, inverse):
    mesh = obj.data
    points = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    m = np.array(inverse, dtype=np.float64)
    points = points @ m[:3, :3].T + m[:3, 3]
    corners = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", corners)
    starts = np.zeros(len(mesh.polygons), dtype=np.int64)
    slots = np.zeros(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    mesh.polygons.foreach_get("material_index", slots)
    normals = np.zeros((0, 3), dtype=np.float64)
    layers = {}
    for attribute in mesh.attributes:
        if attribute.name == "position" or attribute.name.startswith("."):
            continue
        values = read_attribute(attribute)
        if values is None:
            return None
        if attribute.name == CUSTOM_NORMAL and attribute.data_type == "FLOAT_VECTOR":
            normals = values @ np.linalg.inv(m[:3, :3])
            lengths = np.linalg.norm(normals, axis=1, keepdims=True)
            normals = normals / np.where(lengths > 0, lengths, 1.0)
            continue
        layers[attribute.name] = values
    return {"points": points, "corners": corners, "starts": starts, "slots": slots, "normals": normals,
            "layers": layers, "materials": [m.name if m else None for m in mesh.materials]}


# Lets every copy of one placed asset whose mesh is the same as the first copy's, moved back by its placement, share
# one mesh in the asset's own frame, placed by its transform (issue 182, decision 5). A mirrored copy keeps its own.
# Returns the number of meshes saved.
def share_group(objects):
    first = objects[0]
    first_matrix = placement_of(first)
    reference = local_arrays(first, first_matrix.inverted())
    if reference is None:
        return 0
    members = [first]
    for obj in objects[1:]:
        matrix = placement_of(obj)
        arrays = local_arrays(obj, matrix.inverted())
        if arrays is not None and arrays["materials"] == reference["materials"] and rules.same_mesh(reference, arrays):
            members.append(obj)
    if len(members) < 2:
        return 0
    shared = first.data.copy()
    shared.transform(first_matrix.inverted())
    shared.name = first.data.name
    for obj in members:
        old = obj.data
        matrix = placement_of(obj)
        obj.data = shared
        obj.matrix_world = matrix
        if old.users == 0:
            bpy.data.meshes.remove(old)
    return len(members) - 1


# Gives repeated placements of one asset one shared mesh, each object placed by its transform, when the job writes
# and its shaping does not turn share_repeats off. The marks the prepare step left are taken off every object either
# way, so they never reach a file. The number of meshes saved is kept in ctx.state["shared_meshes"].
def run(ctx):
    ctx.state["shared_meshes"] = 0
    groups = {}
    share = (ctx.params.get("shaping") or {}).get("share_repeats", True) is not False and will_write(ctx)
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        source = obj.get(SOURCE_PROPERTY)
        matrix = placement_of(obj)
        for key in (SOURCE_PROPERTY, MATRIX_PROPERTY):
            if key in obj:
                del obj[key]
        if not share or obj.type != "MESH" or source is None or matrix is None or obj.data.users != 1:
            continue
        if not rules.keeps_handedness(matrix) or abs(matrix.determinant()) < 1e-12:
            continue
        obj[MATRIX_PROPERTY] = [v for row in matrix for v in row]
        groups.setdefault(source, []).append(obj)
    for objects in groups.values():
        if len(objects) > 1:
            ctx.state["shared_meshes"] += share_group(objects)
    for objects in groups.values():
        for obj in objects:
            if MATRIX_PROPERTY in obj:
                del obj[MATRIX_PROPERTY]


EXPORT_STEPS.register("share_repeats", Step(ORDER, "Letting repeated items share one mesh", run))
