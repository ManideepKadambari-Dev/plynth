import math

# The rules behind part models (issues 240 and 248), without Blender, so they are tested on their own
# (tests/plain/test_part_model_rules.py). exporting/part_models.py reads and changes the scene and applies them.
#
# A part model is one Plynth-made part (a column, a pergola, an awning and so on) written once in its own frame and
# placed by a transform for every copy. Two parts are the same model when one is the other turned about the vertical
# axis and moved, with the same faces, slots and attributes; a UV map may differ by whole tiles, because a tiling
# texture looks the same shifted by a whole tile.

SMALL_SIZE = 0.5
# How far apart two points may be, in metres, after the turn and the move, for two parts to be one model.
MATCH_TOLERANCE = 1e-4
# How far a UV value may be from a whole number of tiles of the model's own, in UV units.
UV_TOLERANCE = 1e-5
# The kinds that are walked through, so they get no collision.
WALKED_THROUGH = ("door", "window")
# The kinds whose simple collision is a box.
BOX_KINDS = ("column", "post", "beam", "deck", "pergola", "awning", "canopy", "band", "fence", "bench", "step")
# A part whose volume fills at least this share of the box round it gets a box too.
BOX_FILL = 0.7


# Returns the collision of a part model: "none" for a kind that is walked through and for a prop whose largest side is at
# most small_size metres, "ucx" when the build gave it collision meshes, "box" for the box kinds and for a part that fills
# its box, "convex" for any other. size is the model's size along its own axes; fill is the share of its box its volume
# fills, or None when not known.
def collision_for(kind, size, has_hulls, small_size=SMALL_SIZE, fill=None):
    if kind in WALKED_THROUGH:
        return "none"
    if size and max(size) <= small_size:
        return "none"
    if has_hulls:
        return "ucx"
    if kind in BOX_KINDS:
        return "box"
    if fill is not None and fill >= BOX_FILL:
        return "box"
    return "convex"


# Returns the frame origin of a set of points: the middle of their X and Y and their lowest Z, as a numpy array of 3.
def frame_origin(points):
    import numpy as np
    return np.array([points[:, 0].mean(), points[:, 1].mean(), points[:, 2].min()], dtype=np.float64)


# Returns the turn about Z, in radians, that takes the reference points into the other points when the other is the
# reference turned and moved, or None when it is not (more than tolerance metres off at any point). Both are arrays of
# (n, 3) with the point i of one standing for the point i of the other.
def match_turn(reference, points, tolerance=MATCH_TOLERANCE):
    import numpy as np
    if reference.shape != points.shape or not len(points):
        return None
    r = reference[:, :2] - frame_origin(reference)[:2]
    p = points[:, :2] - frame_origin(points)[:2]
    angle = math.atan2(float((r[:, 0] * p[:, 1] - r[:, 1] * p[:, 0]).sum()), float((r * p).sum()))
    c, s = math.cos(angle), math.sin(angle)
    turned = np.stack([c * r[:, 0] - s * r[:, 1], s * r[:, 0] + c * r[:, 1]], axis=1)
    if float(np.abs(turned - p).max()) > tolerance:
        return None
    heights = (reference[:, 2] - reference[:, 2].min()) - (points[:, 2] - points[:, 2].min())
    if float(np.abs(heights).max()) > tolerance:
        return None
    return angle


# Returns the 4 by 4 matrix, as four rows of four numbers, of a frame at origin turned by angle radians about Z.
def frame_rows(origin, angle):
    c, s = math.cos(angle), math.sin(angle)
    return [[c, -s, 0.0, float(origin[0])], [s, c, 0.0, float(origin[1])], [0.0, 0.0, 1.0, float(origin[2])],
            [0.0, 0.0, 0.0, 1.0]]


# Returns the layers of other with each UV map moved by the whole number of tiles that brings it nearest the reference
# map, so a copy whose UVs were projected from another place still matches. A map that is not within the tolerance after
# the move stays as it was, so the comparison then fails. layers are dicts of numpy arrays by name; uv_names the names
# that are UV maps.
def align_uv_layers(reference, other, uv_names, tolerance=UV_TOLERANCE):
    import numpy as np
    found = dict(other)
    for name in uv_names:
        if name not in reference or name not in other or reference[name].shape != other[name].shape or not len(other[name]):
            continue
        shift = np.round((other[name] - reference[name]).mean(axis=0))
        moved = other[name] - shift
        if float(np.abs(moved - reference[name]).max()) <= tolerance:
            found[name] = moved
    return found


# Returns, for each face of a mesh, the absolute parts of its normal as an (faces, 3) array, and the face of each corner.
# points are the mesh's points, corners the point of each corner and starts the first corner of each face.
def face_axes(points, corners, starts):
    import numpy as np
    count = len(corners)
    sizes = np.diff(np.append(starts, count))
    owner = np.repeat(np.arange(len(starts)), sizes)
    following = np.arange(count) + 1
    following[starts + sizes - 1] = starts
    cross = np.cross(points[corners], points[corners[following]])
    normal = np.stack([np.bincount(owner, weights=cross[:, k], minlength=len(starts)) for k in range(3)], axis=1)
    return np.abs(normal), owner


# Returns the UV of each corner in metres on the plane its face points at most: X and Y for faces that look up or down,
# Y and Z for faces that look along X, X and Z for the rest. The same rule the build and the fix_uvs step use.
def projected_uv(points, corners, starts):
    import numpy as np
    axes, owner = face_axes(points, corners, starts)
    axes = axes[owner]
    at = points[corners]
    on_z = (axes[:, 2] >= axes[:, 0]) & (axes[:, 2] >= axes[:, 1])
    on_x = ~on_z & (axes[:, 0] >= axes[:, 1])
    return np.stack([np.where(on_z, at[:, 0], np.where(on_x, at[:, 1], at[:, 0])),
                     np.where(on_z, at[:, 1], at[:, 2])], axis=1)


# Returns a UV map with the faces that were projected on the world planes projected on the model's own planes instead,
# so two copies of one part, standing in other places and turned, get the same UVs. Other faces stay as they are.
# layer is (corners, 2); world_points and local_points are the mesh's points in the building's frame and in the model's.
def own_frame_uv(layer, world_points, local_points, corners, starts, tolerance=UV_TOLERANCE * 10):
    import numpy as np
    if not len(corners) or layer.shape != (len(corners), 2):
        return layer
    _, owner = face_axes(world_points, corners, starts)
    off = np.abs(layer - projected_uv(world_points, corners, starts)).max(axis=1) > tolerance
    projected = np.bincount(owner, weights=off.astype(np.float64), minlength=len(starts)) == 0
    found = layer.copy()
    mask = projected[owner]
    found[mask] = projected_uv(local_points, corners, starts)[mask]
    return found


# Returns the name of a part model mesh: SM_<building>_<Kind>_<first six digits of its hash>.
def model_name(prefix, stem, kind, digest):
    return "%s%s_%s_%s" % (prefix, stem, kind[:1].upper() + kind[1:], digest[:6])


# Returns the name of a part model's asset field in the parts file: part_<kind>, which fits the file's asset pattern.
def asset_word(kind):
    word = "".join(c if c.isalnum() else "_" for c in kind.lower())
    return "part_" + word
