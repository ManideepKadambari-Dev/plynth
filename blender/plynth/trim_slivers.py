"""Removes the sliver triangles a trim sweep's mesh would split into: side faces that two nearly equal rings leave
with no width are closed up, and an end face whose best split still holds a sliver gets a point on the long edge of
that sliver, shared with the side face beside it. Works on the mesh data of plynth.sweep_mesh and returns new mesh
data of the same form. Plain Python only, so it runs and is tested without Blender.
"""
import math

from . import fair_triangles

# A triangle whose longest edge is more than SLIVER_RATIO times its height and whose area is below SLIVER_AREA is a
# sliver, as in plynth.quality.topology.
SLIVER_RATIO = 50.0
SLIVER_AREA = 1e-4
# Points of one sweep closer than this, in metres, are made one point. Far below anything a person can see.
WELD_DISTANCE = 1e-4
# A new point on an edge stays at least this share of the edge away from its ends.
EDGE_MARGIN = 0.02
# How many times the end faces are looked at again after a point was added.
MAX_PASSES = 4


# The difference of two points.
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


# The dot product of two vectors.
def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


# The cross product of two vectors.
def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


# The length of a vector.
def _length(a):
    return math.sqrt(_dot(a, a))


# Says whether the triangle of three points is a sliver.
def is_sliver(a, b, c):
    longest = max(_length(_sub(b, a)), _length(_sub(c, b)), _length(_sub(a, c)))
    twice_area = _length(_cross(_sub(b, a), _sub(c, a)))
    if longest <= 0.0:
        return False
    return twice_area * 0.5 < SLIVER_AREA and longest * longest > SLIVER_RATIO * twice_area


# The triangles a face of points splits into, as index triples: the fair split for more than four corners (what the
# trim step does), the first diagonal for four (what Blender does with a flat quad) and the face itself for three.
def face_triangles(points):
    count = len(points)
    if count > 4:
        tris = fair_triangles.triangles(points)
        if tris is not None:
            return tris
        return [(0, i, i + 1) for i in range(1, count - 1)]
    if count == 4:
        return [(0, 1, 2), (0, 2, 3)]
    return [(0, 1, 2)] if count == 3 else []


# Counts the sliver triangles of one face of points.
def face_slivers(points):
    return sum(1 for a, b, c in face_triangles(points) if is_sliver(points[a], points[b], points[c]))


# Counts the sliver triangles of mesh data.
def slivers(mesh):
    vertices = mesh["vertices"]
    return sum(face_slivers([vertices[i] for i in face]) for face in mesh["faces"])


# Makes the points of the mesh data that lie closer than WELD_DISTANCE one point, keeping the first of them, and
# drops the corners a face then repeats and the faces left with fewer than three corners or made twice. Returns new
# mesh data, or the same one when no point was close to another.
def weld_close(mesh):
    vertices = mesh["vertices"]
    cell = WELD_DISTANCE
    grid = {}
    target = list(range(len(vertices)))
    welded = False
    for index, point in enumerate(vertices):
        key = tuple(int(math.floor(c / cell)) for c in point)
        found = None
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for other in grid.get((key[0] + dx, key[1] + dy, key[2] + dz), ()):
                        if _length(_sub(vertices[other], point)) < WELD_DISTANCE and (found is None or other < found):
                            found = other
        if found is not None:
            target[index] = found
            welded = True
        else:
            grid.setdefault(key, []).append(index)
    if not welded:
        return mesh
    used = sorted(set(target))
    renumber = {old: new for new, old in enumerate(used)}
    faces = []
    uvs = []
    seen = set()
    for face, corners in zip(mesh["faces"], mesh["uvs"]):
        kept = []
        kept_uvs = []
        for index, uv in zip(face, corners):
            point = renumber[target[index]]
            if kept and kept[-1] == point:
                continue
            kept.append(point)
            kept_uvs.append(uv)
        while len(kept) > 1 and kept[0] == kept[-1]:
            kept.pop()
            kept_uvs.pop()
        if len(kept) < 3 or len(set(kept)) != len(kept) or frozenset(kept) in seen:
            continue
        seen.add(frozenset(kept))
        faces.append(kept)
        uvs.append(kept_uvs)
    return {"vertices": [vertices[i] for i in used], "faces": faces, "uvs": uvs}


# The point on the edge from p to q nearest to tip, as its share of the way from p, or None when it lies too near
# an end or the edge has no length.
def _foot(p, q, tip):
    edge = _sub(q, p)
    length2 = _dot(edge, edge)
    if length2 <= 0.0:
        return None
    t = _dot(_sub(tip, p), edge) / length2
    if t <= EDGE_MARGIN or t >= 1.0 - EDGE_MARGIN:
        return None
    return t


# Puts the point new after the corner at position at of a face, with its uv on the straight line between the uvs of
# that corner and the next, at share t of the way.
def _insert(face, corners, at, new, t):
    following = (at + 1) % len(face)
    u0, v0 = corners[at]
    u1, v1 = corners[following]
    face.insert(at + 1, new)
    corners.insert(at + 1, (u0 + (u1 - u0) * t, v0 + (v1 - v0) * t))


# Adds a point on the long edge of each sliver an end face (more than four corners) still splits into, where the
# point nearest to the sliver's tip lies inside the edge, and puts it on every face that shares that edge, so no
# face gets a point on its edge that it does not have. A point is kept only when the faces it touches split into
# fewer slivers with it. Returns new mesh data, or the same one when nothing changed.
def split_end_slivers(mesh):
    vertices = list(mesh["vertices"])
    faces = [list(face) for face in mesh["faces"]]
    uvs = [list(corners) for corners in mesh["uvs"]]
    changed = False
    for _ in range(MAX_PASSES):
        added = False
        for index, face in enumerate(faces):
            if len(face) <= 4:
                continue
            points = [vertices[i] for i in face]
            for a, b, c in face_triangles(points):
                tri = (a, b, c)
                if not is_sliver(points[a], points[b], points[c]):
                    continue
                pairs = ((tri[0], tri[1], tri[2]), (tri[1], tri[2], tri[0]), (tri[2], tri[0], tri[1]))
                i, j, tip = max(pairs, key=lambda pair: _length(_sub(points[pair[1]], points[pair[0]])))
                if (i + 1) % len(face) != j and (j + 1) % len(face) != i:
                    continue
                at = i if (i + 1) % len(face) == j else j
                p, q = face[at], face[(at + 1) % len(face)]
                t = _foot(vertices[p], vertices[q], points[tip])
                if t is None:
                    continue
                if try_split(vertices, faces, uvs, p, q, t):
                    added = changed = True
                    break
            if added:
                break
        if not added:
            break
    if not changed:
        return mesh
    return {"vertices": vertices, "faces": faces, "uvs": uvs}


# Puts a new point at share t of the edge from p to q on every face that has that edge, when those faces then split
# into fewer slivers. Changes the lists in place and returns True when it did.
def try_split(vertices, faces, uvs, p, q, t):
    touched = []
    for index, face in enumerate(faces):
        count = len(face)
        for at in range(count):
            nxt = face[(at + 1) % count]
            if (face[at] == p and nxt == q) or (face[at] == q and nxt == p):
                touched.append((index, at, t if face[at] == p else 1.0 - t))
                break
    if not touched:
        return False
    new = len(vertices)
    point = tuple(vertices[p][k] + (vertices[q][k] - vertices[p][k]) * t for k in range(3))
    before = 0
    after = 0
    trial = []
    for index, at, share in touched:
        face = list(faces[index])
        corners = list(uvs[index])
        before += face_slivers([vertices[i] for i in face])
        _insert(face, corners, at, new, share)
        after += face_slivers([vertices[i] if i != new else point for i in face])
        trial.append((index, face, corners))
    if after >= before:
        return False
    vertices.append(point)
    for index, face, corners in trial:
        faces[index] = face
        uvs[index] = corners
    return True


# Returns the mesh data of a sweep without the slivers it can lose: close points welded, then points added on end
# faces. The data is returned unchanged when it had no sliver to start with, and also when the work leaves more.
def tidy(mesh):
    before = slivers(mesh)
    if before == 0:
        return mesh
    out = split_end_slivers(weld_close(mesh))
    return out if slivers(out) < before else mesh
