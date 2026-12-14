import math
import os

import numpy as np
from mathutils import Matrix, Vector

from . import scene
from .jobs import WorkerError

KINDS = ("unknown", "ceiling", "wall", "stand")
# Each face of the model's box: the axis it lies on and the side of that axis, in the asset frame (x right, y back,
# z up).
FACES = {"top": (2, 1), "bottom": (2, -1), "back": (1, 1), "front": (1, -1), "right": (0, 1), "left": (0, -1)}
EXPECTED = {"ceiling": "top", "wall": "back", "stand": "bottom"}
OPPOSITE = {"top": "bottom", "bottom": "top", "back": "front", "front": "back", "right": "left", "left": "right"}
# Slices along each axis and cells across each slice for the occupancy profile.
SLICES = 24
CELLS = 24
SAMPLES = 60000
# A slice counts as stem or cable when it fills at most this share of the fullest slice and what it holds spans at
# most STEM_SPAN of the box across both other axes, so the thin sides of a hollow box or a shade are not taken for one.
STEM_SHARE = 0.12
STEM_SPAN = 0.5
# The canopy or plate before a stem may take up at most this many slices from the end.
CAP_SLICES = 5
# A flat face counts as an end cap when it lies within this share of the box (at least END_MIN metres) of the end.
END_SHARE = 0.03
END_MIN = 0.005
# The current orientation is kept when its face scores at least this share of the best one.
KEEP_SHARE = 0.85
APPLY_CONFIDENCE = 0.6
MATERIAL_GLOW_WORDS = ("emit", "emission", "emissive", "bulb", "glow", "lightning")


# Says whether a material glows: an Emission node or a Principled BSDF with emission strength above 0 and a colour
# that is not black or comes from a map, or a name that says so.
def glowing(material):
    if material is None:
        return False
    name = material.name.lower()
    if any(word in name for word in MATERIAL_GLOW_WORDS):
        return True
    if not material.use_nodes or material.node_tree is None:
        return False
    for node in material.node_tree.nodes:
        if node.type == "EMISSION":
            colour, strength = node.inputs.get("Color"), node.inputs.get("Strength")
        elif node.type == "BSDF_PRINCIPLED":
            colour, strength = node.inputs.get("Emission Color"), node.inputs.get("Emission Strength")
        else:
            continue
        if colour is None or strength is None:
            continue
        if not strength.is_linked and float(strength.default_value) <= 0.0:
            continue
        if colour.is_linked or max(tuple(colour.default_value)[:3]) > 0.01:
            return True
    return False


# Returns the triangles of the mesh objects in world space as an array (count, 3, 3) and whether each one glows.
def triangles_of(objects):
    corners, glows = [], []
    for obj in scene.mesh_objects(objects):
        mesh = obj.data
        mesh.calc_loop_triangles()
        count = len(mesh.loop_triangles)
        if count == 0:
            continue
        points = np.empty(len(mesh.vertices) * 3, dtype=np.float64)
        mesh.vertices.foreach_get("co", points)
        points = points.reshape(-1, 3)
        matrix = np.array(obj.matrix_world, dtype=np.float64)
        points = points @ matrix[:3, :3].T + matrix[:3, 3]
        index = np.empty(count * 3, dtype=np.int64)
        mesh.loop_triangles.foreach_get("vertices", index)
        slots = np.empty(count, dtype=np.int64)
        mesh.loop_triangles.foreach_get("material_index", slots)
        slot_glow = np.array([glowing(slot.material) for slot in obj.material_slots] or [False], dtype=bool)
        corners.append(points[index.reshape(-1, 3)])
        glows.append(slot_glow[np.clip(slots, 0, len(slot_glow) - 1)])
    if not corners:
        return None, None
    return np.concatenate(corners), np.concatenate(glows)


# Measures what the mount rules need from a set of triangles: the box, the occupancy of each slice along each axis,
# the flat end cap area of each face (glowing and not), and where the glow sits.
def measure(tris, glow):
    first, second = tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0]
    cross = np.cross(first, second)
    length = np.linalg.norm(cross, axis=1)
    area = length / 2.0
    normal = cross / np.maximum(length, 1e-12)[:, None]
    flat = tris.reshape(-1, 3)
    low, high = flat.min(axis=0), flat.max(axis=0)
    extent = high - low

    rng = np.random.default_rng(1234)
    total = float(area.sum())
    chance = area / total if total > 0 else None
    picked = rng.choice(len(tris), SAMPLES, p=chance)
    r1, r2 = np.sqrt(rng.random(SAMPLES))[:, None], rng.random(SAMPLES)[:, None]
    a, b, c = tris[picked, 0], tris[picked, 1], tris[picked, 2]
    points = np.concatenate([(1 - r1) * a + r1 * (1 - r2) * b + r1 * r2 * c, flat[:: max(1, len(flat) // SAMPLES)]])

    occupancy, spans = [], []
    for axis in range(3):
        if extent[axis] < 1e-6:
            occupancy.append(np.zeros(SLICES, dtype=np.int64))
            spans.append(np.ones(SLICES))
            continue
        across = [k for k in range(3) if k != axis]
        slice_index = np.clip(((points[:, axis] - low[axis]) / extent[axis] * SLICES).astype(np.int64), 0, SLICES - 1)
        cells = [np.clip(((points[:, k] - low[k]) / max(extent[k], 1e-9) * CELLS).astype(np.int64), 0, CELLS - 1)
                 for k in across]
        keys = np.unique(slice_index * CELLS * CELLS + cells[0] * CELLS + cells[1])
        occupancy.append(np.bincount(keys // (CELLS * CELLS), minlength=SLICES))
        span = np.zeros(SLICES)
        for k, cell in enumerate(cells):
            low_cell = np.full(SLICES, CELLS, dtype=np.int64)
            high_cell = np.full(SLICES, -1, dtype=np.int64)
            np.minimum.at(low_cell, slice_index, cell)
            np.maximum.at(high_cell, slice_index, cell)
            span = np.maximum(span, np.clip(high_cell - low_cell + 1, 0, CELLS) / CELLS)
        spans.append(span)

    caps, glow_at = {}, {}
    glow_area = float(area[glow].sum())
    centre = tris.mean(axis=1)
    glow_centre = (centre[glow] * area[glow][:, None]).sum(axis=0) / glow_area if glow_area > 0 else None
    for face, (axis, side) in FACES.items():
        end = high[axis] if side > 0 else low[axis]
        tolerance = max(END_MIN, END_SHARE * extent[axis])
        in_layer = np.all(np.abs(tris[:, :, axis] - end) <= tolerance, axis=1)
        facing = normal[:, axis] * side > 0.9
        caps[face] = float(area[in_layer & facing & ~glow].sum())
        if glow_centre is not None and extent[axis] > 1e-6:
            share = (glow_centre[axis] - low[axis]) / extent[axis]
            glow_at[face] = float(1.0 - share if side > 0 else share)
    return {"extent": extent, "occupancy": occupancy, "spans": spans, "caps": caps, "glow_away": glow_at}


# The occupancy from a face's end inward, and the span of each slice in the same order.
def from_end(data, face):
    axis, side = FACES[face]
    counts = np.asarray(data["occupancy"][axis], dtype=np.float64)
    spans = np.asarray(data["spans"][axis], dtype=np.float64) if "spans" in data else np.zeros(len(counts))
    return (counts[::-1], spans[::-1]) if side > 0 else (counts, spans)


# How much a face looks like the canopy end of a pendant: a thin stem or cable that starts at most CAP_SLICES slices
# from the end and leads to a fuller body. 0 when there is none, up to 1.
def stem_score(data, face):
    counts, spans = from_end(data, face)
    fullest = counts.max()
    if fullest <= 0:
        return 0.0
    share = counts / fullest
    narrow = (share <= STEM_SHARE) & (spans <= STEM_SPAN)
    thin = np.nonzero(narrow)[0]
    if thin.size == 0 or thin[0] > CAP_SLICES:
        return 0.0
    start = int(thin[0])
    run = 0
    while start + run < len(share) and narrow[start + run]:
        run += 1
    body = share[start + run:]
    if run < 2 or body.size == 0 or body.max() < 0.3:
        return 0.0
    score = min(1.0, run / 6.0)
    canopy = share[:start].max() if start > 0 else 0.0
    if canopy >= 0.8 * body.max():
        score *= 0.5
    return score


# How much the glow lies away from a face: 1 when it is at the far end, 0.5 at the face itself, 1 when nothing glows.
def glow_factor(data, face):
    away = data["glow_away"].get(face)
    return 1.0 if away is None else 0.5 + 0.5 * away


# The score of each face for a kind. For a wall or a standing item a face counts by how much more flat end it has
# than the face across from it, so the two equal sides of a shade or a box are never taken for the mounting face.
def face_scores(data, kind):
    caps = data["caps"]
    biggest = max(caps.values()) if caps else 0.0
    scores = {}
    for face in FACES:
        cap = caps[face] / biggest if biggest > 0 else 0.0
        if kind == "ceiling":
            scores[face] = stem_score(data, face) * glow_factor(data, face) * (0.7 + 0.3 * cap)
        else:
            extra = max(0.0, caps[face] - caps[OPPOSITE[face]]) / biggest if biggest > 0 else 0.0
            scores[face] = extra * glow_factor(data, face)
    return scores


# Picks the best face of a set of scores: the expected face when it scores close to the best. Returns the face, the
# confidence from 0 to 1 and whether anything scored.
def pick(scores, expected):
    ordered = sorted(scores.items(), key=lambda pair: (-pair[1], list(FACES).index(pair[0])))
    best_face, best = ordered[0]
    if best <= 0.0:
        return None, 0.0
    second = ordered[1][1]
    confidence = (best - second) / best
    if expected is not None and scores.get(expected, 0.0) >= KEEP_SHARE * best:
        best_face = expected
        others = [value for face, value in scores.items() if face != expected]
        confidence = max(0.0, (scores[expected] - max(others)) / scores[expected]) if others else 1.0
        confidence = max(confidence, 1.0 - KEEP_SHARE)
    return best_face, min(1.0, confidence)


# The face of a flush ceiling light: the end the glow lies furthest from, along the axis where it is furthest off
# the middle.
def flush_face(data):
    glow = data["glow_away"]
    if not glow:
        return None, 0.0
    face = max(glow, key=lambda name: (glow[name], -list(FACES).index(name)))
    return face, min(1.0, 2.0 * abs(glow[face] - 0.5)) * 0.8


# The rotation matrix of quarter turns about X, then Y, then Z, as the cleanup job's user_transform turns.
def turn_matrix(turn_x, turn_y, turn_z):
    about_x = Matrix.Rotation(math.radians(turn_x), 4, "X")
    about_y = Matrix.Rotation(math.radians(turn_y), 4, "Y")
    about_z = Matrix.Rotation(math.radians(turn_z), 4, "Z")
    return about_z @ about_y @ about_x


# The unit direction of a face as whole numbers.
def face_vector(face):
    axis, side = FACES[face]
    values = [0, 0, 0]
    values[axis] = side
    return tuple(values)


# A direction turned by quarter turns, rounded to whole numbers.
def turned(vector, turns):
    result = turn_matrix(*turns).to_3x3() @ Vector(vector)
    return tuple(int(round(value)) for value in result)


# The fewest quarter turns that bring a face where a kind needs it, the same rule as mountTurns in core: the top kept
# up for a wall item, the front kept for the others when that is possible, then the fewest turns, then the smallest
# total.
def mount_turns(face, kind):
    target = EXPECTED.get(kind)
    if target is None or face is None or face == target:
        return [0, 0, 0]
    start, goal = face_vector(face), face_vector(target)
    kept = (0, 0, 1) if kind == "wall" else (0, -1, 0)
    best, best_cost = [0, 0, 0], None
    for x in (0, 90, 180, 270):
        for y in (0, 90, 180, 270):
            for z in (0, 90, 180, 270):
                if turned(start, (x, y, z)) != goal:
                    continue
                moved = 0 if turned(kept, (x, y, z)) == kept else 1
                cost = (moved, int(x != 0) + int(y != 0) + int(z != 0), x + y + z)
                if best_cost is None or cost < best_cost:
                    best, best_cost = [x, y, z], cost
    return best


# Finds the mounting face of the model in the scene for a kind from the words. Returns the mount entry of the result.
def find(objects, kind):
    tris, glow = triangles_of(objects)
    found = {"kind": kind, "face": None, "confidence": 0.0, "turns": [0, 0, 0], "applied": [0, 0, 0],
             "reason": "The model has no geometry to check.", "preview_file": None}
    if tris is None:
        return found
    data = measure(tris, glow)
    return decide(data, kind)


# Applies the mount rules to measured data.
def decide(data, kind):
    found = {"kind": kind, "face": None, "confidence": 0.0, "turns": [0, 0, 0], "applied": [0, 0, 0],
             "reason": "", "preview_file": None}
    # Without words to go by, only a model that glows is taken for a pendant, so a chair on thin legs is not.
    if kind == "ceiling" or (kind == "unknown" and data["glow_away"]):
        face, confidence = pick(face_scores(data, "ceiling"), EXPECTED["ceiling"] if kind == "ceiling" else None)
        if face is not None:
            found.update(kind="ceiling", face=face, confidence=confidence,
                         reason="A thin stem or cable runs from the %s to the body of the model." % face)
            if kind == "unknown":
                found["confidence"] = confidence * 0.7
        elif kind == "ceiling":
            face, confidence = flush_face(data)
            if face is not None:
                found.update(face=face, confidence=confidence,
                             reason="The model has no stem; its light glows away from the %s." % face)
    elif kind in EXPECTED:
        face, confidence = pick(face_scores(data, kind), EXPECTED[kind])
        if face is not None:
            found.update(face=face, confidence=confidence,
                         reason="The largest flat face that does not glow is the %s." % face)
    if found["face"] is None:
        found["reason"] = "Nothing marks a mounting face."
    found["confidence"] = round(float(found["confidence"]), 3)
    found["turns"] = mount_turns(found["face"], found["kind"])
    return found


# Turns the mesh data of the model by quarter turns, and the kept collision with it.
def apply_turns(ctx, turns):
    from .cleanup import keep_collision
    change = turn_matrix(*turns)
    for obj in scene.mesh_objects(scene.scene_objects()):
        obj.data.transform(change)
        obj.data.update()
    keep_collision.move(ctx, change)


# Says whether a found mount may be applied at import.
def may_apply(found, request):
    return (bool(request.get("apply")) and request.get("kind", "unknown") != "unknown"
            and found["face"] is not None and found["confidence"] >= APPLY_CONFIDENCE and any(found["turns"]))


# Renders a thumbnail of the model turned as the mount proposes, without changing it. Returns the file name, or None
# when the render failed.
def render_preview(found, file, spec):
    from . import thumbnail
    objects = scene.mesh_objects(scene.scene_objects())
    change = turn_matrix(*found["turns"])
    kept = [obj.matrix_world.copy() for obj in objects]
    try:
        for obj in objects:
            obj.matrix_world = change @ obj.matrix_world
        thumbnail.render_thumbnail(file, dict(spec, render=True))
        return os.path.basename(file)
    except WorkerError:
        return None
    finally:
        for obj, matrix in zip(objects, kept):
            obj.matrix_world = matrix


# Checks the mount param of a job. A wrong field is a bad_job.
def check_request(request, allow_apply):
    if request is None:
        return
    if not isinstance(request, dict) or request.get("kind") not in KINDS:
        raise WorkerError("bad_job", "mount must give a kind of unknown, ceiling, wall or stand.")
    if "apply" in request and (not allow_apply or not isinstance(request["apply"], bool)):
        raise WorkerError("bad_job", "mount apply must be true or false, and only for cleanup_asset.")
    if "preview_file" in request and (not isinstance(request["preview_file"], str) or not request["preview_file"]):
        raise WorkerError("bad_job", "mount preview_file must be a path.")
