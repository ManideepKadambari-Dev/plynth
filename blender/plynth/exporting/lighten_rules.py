import json

# Issue 182. The rules of the lossless mesh cuts, without Blender: which material slots of a mesh show equal
# materials, which faces are exact copies of another face, which UV and colour layers nothing reads, and when two
# placed copies of an asset can share one mesh. lighten.py and share_repeats.py read the scene and apply them.

# Layers that engines read even though no Blender material names them: Plynth's own UV map, the lightmap UVs and
# the weathering colours the engines blend themselves.
KEPT_LAYER_PREFIXES = ("Plynth_",)
KEPT_LAYERS = ("UVMap", "LightmapUV")
# How far the points of two copies may be apart, in metres, after each is moved back to the asset's own frame, for
# them to share one mesh: well below anything an engine or a render shows.
SHARE_TOLERANCE = 1e-5
NORMAL_TOLERANCE = 1e-4


# Returns, for a list of material prints (any value that compares equal for equal materials, None for a slot that
# must stay as it is), the slot each slot is merged into: the first slot with an equal print, or itself.
def merge_targets(prints):
    first = {}
    targets = []
    for index, value in enumerate(prints):
        if value is None:
            targets.append(index)
            continue
        key = json.dumps(value, sort_keys=True, default=str)
        targets.append(first.setdefault(key, index))
    return targets


# Returns the face slot numbers after slots are merged into their targets, as a numpy array.
def remap_slots(indexes, targets):
    import numpy as np
    table = np.asarray(targets, dtype=np.int64)
    indexes = np.asarray(indexes, dtype=np.int64)
    if not len(table):
        return indexes
    return table[np.clip(indexes, 0, len(table) - 1)]


# Returns the names of the layers at the end of the list that nothing reads and that may go, last first. Only layers
# at the end go, so every layer that stays keeps its number in the file. kept names layers that stay whatever reads
# them: the colour layers an asset came with.
def trailing_unused(names, used, kept=()):
    found = []
    for name in reversed(list(names)):
        if name in used or name in kept or name in KEPT_LAYERS or name.startswith(KEPT_LAYER_PREFIXES):
            break
        found.append(name)
    return found


# Returns the faces that are exact copies of an earlier face: the same points in the same turning order (starting
# anywhere around the face), the same slot and the same values of every corner layer. loop_points holds each
# corner's point as an array of (corners, 3), starts and totals each face's first corner and corner count, slots
# each face's slot, and corner_layers a list of arrays of (corners, n) such as UVs. A face and its back face, turned
# the other way, are not copies. Returns the face numbers that go, in order.
def duplicate_faces(loop_points, starts, totals, slots, corner_layers=()):
    import numpy as np
    count = len(starts)
    if count < 2:
        return []
    points = np.asarray(loop_points, dtype=np.float64)
    starts = np.asarray(starts, dtype=np.int64)
    totals = np.asarray(totals, dtype=np.int64)
    slots = np.asarray(slots, dtype=np.int64)
    sums = np.add.reduceat(points, starts, axis=0) if len(points) else np.zeros((count, 3))
    squares = np.add.reduceat(points * points, starts, axis=0) if len(points) else np.zeros((count, 3))
    signature = np.column_stack([sums, squares, totals.astype(np.float64), slots.astype(np.float64)])
    _, inverse, counts = np.unique(signature, axis=0, return_inverse=True, return_counts=True)
    inverse = inverse.reshape(-1)
    suspects = np.nonzero(counts[inverse] > 1)[0]
    if not len(suspects):
        return []
    layers = [np.asarray(layer) for layer in corner_layers]
    seen = {}
    gone = []
    for face in suspects.tolist():
        start, total = int(starts[face]), int(totals[face])
        corners = []
        for corner in range(start, start + total):
            values = [tuple(points[corner].tolist())]
            values.extend(tuple(np.atleast_1d(layer[corner]).tolist()) for layer in layers)
            corners.append(tuple(values))
        turn = min(range(total), key=lambda k: corners[k])
        key = (int(slots[face]), tuple(corners[turn:] + corners[:turn]))
        if key in seen:
            gone.append(face)
        else:
            seen[key] = face
    return sorted(gone)


# Says whether two copies of a mesh, each already moved into the asset's own frame, are the same mesh: the same
# faces, corners and slots, the points within SHARE_TOLERANCE, the normals given within NORMAL_TOLERANCE, whole
# number and true or false values equal and decimal values (UVs projected in the frame) within SHARE_TOLERANCE.
# a and b are dicts of numpy arrays: "points", "corners" (point of each corner), "starts", "slots", "normals",
# "layers" (corner, point or face value arrays by name).
def same_mesh(a, b):
    import numpy as np
    for key in ("corners", "starts", "slots"):
        if a[key].shape != b[key].shape or not np.array_equal(a[key], b[key]):
            return False
    if a["points"].shape != b["points"].shape or a["normals"].shape != b["normals"].shape:
        return False
    if len(a["points"]) and float(np.abs(a["points"] - b["points"]).max()) > SHARE_TOLERANCE:
        return False
    if len(a["normals"]) and float(np.abs(a["normals"] - b["normals"]).max()) > NORMAL_TOLERANCE:
        return False
    if sorted(a["layers"]) != sorted(b["layers"]):
        return False
    for name, values in a["layers"].items():
        other = b["layers"][name]
        if values.shape != other.shape:
            return False
        if np.issubdtype(values.dtype, np.floating):
            if len(values) and not float(np.abs(values - other).max()) <= SHARE_TOLERANCE:
                return False
        elif not np.array_equal(values, other):
            return False
    return True


# Says whether a placement keeps its handedness, so a copy can share the mesh: a mirrored copy gets its own.
def keeps_handedness(matrix):
    m = [[float(matrix[r][c]) for c in range(3)] for r in range(3)]
    det = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
           + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))
    return det > 0
