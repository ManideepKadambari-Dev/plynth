import json
import math
import re

from .errors import LinkError

FORMAT = "plynth-export-instances"
VERSION = 1
MESH_NAME = re.compile(r"^[A-Za-z0-9_]+$")
KINDS = ("item", "door", "window", "dressing", "railing", "stair", "part")
# The kinds that carry their own collision in the instances file; the others are walked through.
COLLISION_KINDS = ("item", "dressing")
# Unreal's quaternion to rotator conversion switches formulas this close to straight up or down.
SINGULARITY = 0.4999995


# Raises the error a broken placements file gets.
def fail(where, what):
    raise LinkError("bad_job", "The placements file is not valid: %s %s." % (where, what))


# Checks an object has the fields given.
def need(value, where, names):
    if not isinstance(value, dict):
        fail(where, "is not an object")
    for name in names:
        if name not in value:
            fail(where, "has no field %s" % name)


# Checks a value is a number and not true or false.
def number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


# Reads the placements file (schema/export-instances.schema.json) and checks the parts this script uses.
def read(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("import_failed", "The placements file %s could not be read: %s" % (path, error))
    validate(doc)
    return doc


# Checks the whole placements document.
def validate(doc):
    need(doc, "the file", ("format", "version", "meshes"))
    if doc["format"] != FORMAT:
        fail("format", "is not %s" % FORMAT)
    if isinstance(doc["version"], bool) or doc["version"] != VERSION:
        fail("version", "is not %d" % VERSION)
    if not isinstance(doc["meshes"], list):
        fail("meshes", "is not a list")
    names = set()
    for index, mesh in enumerate(doc["meshes"]):
        where = "meshes[%d]" % index
        need(mesh, where, ("mesh", "kind", "mirrored", "placements"))
        if not isinstance(mesh["mesh"], str) or not MESH_NAME.match(mesh["mesh"]):
            fail(where + ".mesh", "has the wrong form")
        library = mesh.get("library")
        if library is not None:
            need(library, where + ".library", ("asset", "variant"))
        elif mesh["mesh"].lower() in names:
            fail(where + ".mesh", "is listed twice")
        names.add(mesh["mesh"].lower())
        if mesh["kind"] not in KINDS:
            fail(where + ".kind", "is not a known kind")
        if not isinstance(mesh["placements"], list) or not mesh["placements"]:
            fail(where + ".placements", "is not a list with at least one placement")
        for number_index, placement in enumerate(mesh["placements"]):
            inner = "%s.placements[%d]" % (where, number_index)
            need(placement, inner, ("group", "matrix"))
            if not isinstance(placement["group"], str) or not placement["group"]:
                fail(inner + ".group", "is not text")
            matrix = placement["matrix"]
            if not isinstance(matrix, list) or len(matrix) != 16 or not all(number(item) for item in matrix):
                fail(inner + ".matrix", "is not 16 numbers")


# Returns the number of placements of the whole document.
def placement_count(doc):
    return sum(len(mesh["placements"]) for mesh in doc["meshes"])


# Returns the name an instance mesh's actor carries: the mesh name without its SM_ start.
def short_name(mesh_name):
    return mesh_name[3:] if mesh_name.startswith("SM_") else mesh_name


# Returns the determinant of the top left 3 by 3 part of a list of three columns.
def determinant(columns):
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = columns
    return ax * (by * cz - bz * cy) - bx * (ay * cz - az * cy) + cx * (ay * bz - az * by)


# Returns the length of a vector.
def length(vector):
    return math.sqrt(sum(part * part for part in vector))


# Returns the unit quaternion (x, y, z, w) of a rotation matrix given as three columns.
def quaternion(columns):
    m00, m10, m20 = columns[0]
    m01, m11, m21 = columns[1]
    m02, m12, m22 = columns[2]
    trace = m00 + m11 + m22
    if trace > 0.0:
        root = math.sqrt(trace + 1.0) * 2.0
        w, x, y, z = 0.25 * root, (m21 - m12) / root, (m02 - m20) / root, (m10 - m01) / root
    elif m00 > m11 and m00 > m22:
        root = math.sqrt(1.0 + m00 - m11 - m22) * 2.0
        w, x, y, z = (m21 - m12) / root, 0.25 * root, (m01 + m10) / root, (m02 + m20) / root
    elif m11 > m22:
        root = math.sqrt(1.0 + m11 - m00 - m22) * 2.0
        w, x, y, z = (m02 - m20) / root, (m01 + m10) / root, 0.25 * root, (m12 + m21) / root
    else:
        root = math.sqrt(1.0 + m22 - m00 - m11) * 2.0
        w, x, y, z = (m10 - m01) / root, (m02 + m20) / root, (m12 + m21) / root, 0.25 * root
    size = math.sqrt(x * x + y * y + z * z + w * w)
    return x / size, y / size, z / size, w / size


# Returns an angle in degrees brought into the range -180 to 180.
def normalize_axis(angle):
    angle = math.fmod(angle, 360.0)
    if angle > 180.0:
        angle -= 360.0
    elif angle < -180.0:
        angle += 360.0
    return angle


# Returns Unreal's (pitch, yaw, roll) in degrees for a quaternion, the way the engine's own conversion does.
def rotator(quat):
    x, y, z, w = quat
    test = z * x - w * y
    yaw = math.degrees(math.atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z)))
    if test < -SINGULARITY:
        return -90.0, yaw, normalize_axis(-yaw - 2.0 * math.degrees(math.atan2(x, w)))
    if test > SINGULARITY:
        return 90.0, yaw, normalize_axis(yaw - 2.0 * math.degrees(math.atan2(x, w)))
    pitch = math.degrees(math.asin(max(-1.0, min(1.0, 2.0 * test))))
    roll = math.degrees(math.atan2(-2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y)))
    return pitch, yaw, roll


# Converts a placement matrix from the building's frame (metres, Z up, 16 numbers row by row, the position in
# the last column) to Unreal's, as the FBX import converts the meshes: metres become centimetres and the Y
# axis is mirrored. Returns (location, (pitch, yaw, roll), scale), all in Unreal's units. A matrix that
# would mirror the mesh gets a negative scale on its first axis, so the result is always a proper rotation.
def to_unreal(matrix):
    sign = (1.0, -1.0, 1.0)
    columns = []
    for column in range(3):
        columns.append([sign[row] * sign[column] * float(matrix[row * 4 + column]) for row in range(3)])
    location = [100.0 * sign[row] * float(matrix[row * 4 + 3]) for row in range(3)]
    scale = [length(column) or 1.0 for column in columns]
    if determinant(columns) < 0.0:
        scale[0] = -scale[0]
    unit = [[part / scale[index] for part in column] for index, column in enumerate(columns)]
    return location, rotator(quaternion(unit)), scale
