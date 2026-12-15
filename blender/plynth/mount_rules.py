# The mount rules of issue 293: which face of a model it is fixed by, from plain geometry measured as triangles, and
# the quarter turns that put that face where its kind needs it. Plain Python with numpy, so it can be tested without
# Blender.
import numpy as np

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
# A slice of several separate pieces, each spanning at most CABLE_SPAN of the box, holds parallel cables or rods, as on a
# light hung by more than one cable. Cells at most CABLE_GAP apart count as one piece, so a thin ring that was sampled
# with gaps is still one.
CABLE_SPAN = 0.2
CABLE_GAP = 2
# The stem score of a face is kept down to this share when the glow sits right at that face.
STEM_GLOW_AT_FACE = 0.2
# Glow at least this far from a face, as a share of the box, lies at the far end.
FAR_GLOW = 0.9
# The canopy or plate before a stem may take up at most this many slices from the end.
CAP_SLICES = 5
# A flat face counts as an end cap when it lies within this share of the box (at least END_MIN metres) of the end.
END_SHARE = 0.03
END_MIN = 0.005
# A face counts as flat end only when it faces within about 11 degrees of the end, so the outer strips of a round side
# are not taken for one.
CAP_FACING = 0.98
# Flat end that covers less than this share of its side of the box, such as one strip of a round side, does not count.
CAP_MIN_SHARE = 0.05
# A wall or standing item fixed by a plate on a short arm or a pole, such as a wall spot's round base, shows a slice
# filled to at least PLATE_SHARE within CAP_SLICES of the end, then a neck that fills at most NECK_SHARE, then the
# body. Such a face counts PLATE_WEIGHT more than a flat end alone, and a flat end must be larger than the face across
# by at least EXTRA_MIN of the largest so rounding never decides.
PLATE_SHARE = 0.6
NECK_SHARE = 0.15
PLATE_WEIGHT = 2.0
EXTRA_MIN = 0.02
# The current orientation is kept when its face scores at least this share of the best one.
KEEP_SHARE = 0.85
APPLY_CONFIDENCE = 0.6

# The pieces of a grid of cells: groups of filled cells at most CABLE_GAP apart. Returns the span of the widest piece,
# as a share of the grid across its wider side, and the number of pieces.
def pieces_of(filled):
    left = set(zip(*np.nonzero(filled)))
    widest, count = 0.0, 0
    while left:
        start = left.pop()
        group, todo = [start], [start]
        while todo:
            row, col = todo.pop()
            for near in [(row + dr, col + dc) for dr in range(-CABLE_GAP, CABLE_GAP + 1)
                         for dc in range(-CABLE_GAP, CABLE_GAP + 1)]:
                if near in left:
                    left.remove(near)
                    group.append(near)
                    todo.append(near)
        rows, cols = [cell[0] for cell in group], [cell[1] for cell in group]
        widest = max(widest, (max(rows) - min(rows) + 1) / filled.shape[0], (max(cols) - min(cols) + 1) / filled.shape[1])
        count += 1
    return widest, count


# Measures what the mount rules need from a set of triangles: the box, the occupancy of each slice along each axis and
# how far what each slice holds spans (for a slice of several thin separate pieces, the span of the widest), the flat
# end cap area of each face (glowing and not), and where the glow sits.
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
        filled = np.zeros((SLICES, CELLS, CELLS), dtype=bool)
        filled[keys // (CELLS * CELLS), (keys // CELLS) % CELLS, keys % CELLS] = True
        for index in range(SLICES):
            widest, count = pieces_of(filled[index]) if filled[index].any() else (1.0, 0)
            if count >= 2 and widest <= CABLE_SPAN:
                span[index] = widest
        spans.append(span)

    caps, glow_at = {}, {}
    glow_area = float(area[glow].sum())
    centre = tris.mean(axis=1)
    glow_centre = (centre[glow] * area[glow][:, None]).sum(axis=0) / glow_area if glow_area > 0 else None
    for face, (axis, side) in FACES.items():
        end = high[axis] if side > 0 else low[axis]
        tolerance = max(END_MIN, END_SHARE * extent[axis])
        in_layer = np.all(np.abs(tris[:, :, axis] - end) <= tolerance, axis=1)
        facing = normal[:, axis] * side > CAP_FACING
        cap = float(area[in_layer & facing & ~glow].sum())
        side_area = float(np.prod([extent[k] for k in range(3) if k != axis]))
        caps[face] = cap if cap >= CAP_MIN_SHARE * side_area else 0.0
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
    # An end as full as the body may be the body itself, unless the light is at the far end: then it is the canopy,
    # such as several cups for several cables.
    canopy = share[:start].max() if start > 0 else 0.0
    if canopy >= 0.8 * body.max() and data["glow_away"].get(face, 0.0) < FAR_GLOW:
        score *= 0.5
    return score


# Whether a face looks like the plate end of a wall or standing item: a full slice near the end, then a narrow neck,
# then a fuller body. 1 when it does, else 0.
def plate_score(data, face):
    counts, spans = from_end(data, face)
    fullest = counts.max()
    if fullest <= 0:
        return 0.0
    share = counts / fullest
    for plate in range(min(CAP_SLICES + 1, len(share) - 2)):
        if share[plate] < PLATE_SHARE:
            continue
        neck = plate + 1
        if share[neck] <= NECK_SHARE and spans[neck] <= STEM_SPAN and share[neck + 1:].max() >= 2.0 * share[neck]:
            return 1.0
    return 0.0


# How much the glow lies away from a face: 1 when it is at the far end, least (at_face) at the face itself, 1 when
# nothing glows.
def glow_factor(data, face, at_face=0.5):
    away = data["glow_away"].get(face)
    return 1.0 if away is None else at_face + (1.0 - at_face) * away


# The score of each face for a kind. For a wall or a standing item a face counts by how much more flat end it has
# than the face across from it, so the two equal sides of a shade or a box are never taken for the mounting face, and
# more when it is a plate on a neck.
def face_scores(data, kind):
    caps = data["caps"]
    biggest = max(caps.values()) if caps else 0.0
    scores = {}
    for face in FACES:
        cap = caps[face] / biggest if biggest > 0 else 0.0
        if kind == "ceiling":
            # A pendant hangs from the end of its cable, never from the end where its light is.
            scores[face] = stem_score(data, face) * glow_factor(data, face, STEM_GLOW_AT_FACE) * (0.7 + 0.3 * cap)
        else:
            extra = (caps[face] - caps[OPPOSITE[face]]) / biggest if biggest > 0 else 0.0
            extra = extra if extra >= EXTRA_MIN else 0.0
            scores[face] = (extra + PLATE_WEIGHT * plate_score(data, face)) * glow_factor(data, face)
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


# The unit direction of a face as whole numbers.
def face_vector(face):
    axis, side = FACES[face]
    values = [0, 0, 0]
    values[axis] = side
    return tuple(values)


# The rotation matrix of quarter turns about X, then Y, then Z, in whole numbers, as the cleanup job's user_transform
# turns.
def turn_rows(turn_x, turn_y, turn_z):
    def cos_sin(degrees):
        return {0: (1, 0), 90: (0, 1), 180: (-1, 0), 270: (0, -1)}[degrees % 360]

    cx, sx = cos_sin(turn_x)
    cy, sy = cos_sin(turn_y)
    cz, sz = cos_sin(turn_z)
    about_x = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    about_y = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    about_z = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return about_z @ about_y @ about_x


# A direction turned by quarter turns, as whole numbers.
def turned(vector, turns):
    return tuple(int(value) for value in turn_rows(*turns) @ np.array(vector))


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
            plate = plate_score(data, face) > 0
            found.update(face=face, confidence=confidence,
                         reason=("The %s is a plate on a short arm or pole." if plate else
                                 "The largest flat face that does not glow is the %s.") % face)
        elif kind == "stand":
            # A bollard or a closed column has the same flat end at both ends; its light sits away from its base.
            face, confidence = flush_face(data)
            if face is not None:
                found.update(face=face, confidence=confidence,
                             reason="The model has no clear base; its light sits away from the %s." % face)
    if found["face"] is None:
        found["reason"] = "Nothing marks a mounting face."
    found["confidence"] = round(float(found["confidence"]), 3)
    found["turns"] = mount_turns(found["face"], found["kind"])
    return found
