import math

import opening_helpers as oh
from slot_fixtures import upgrade

FRAME_MARGIN = 0.05
MIN_TOP = 0.05
PARALLEL = 0.05
MOST_REACH = 4.0


# Returns the wall's batter, reduced so the top keeps MIN_TOP, as core's wallSlope does.
def effective_batter(thickness, batter):
    if batter > 0.0:
        return min(batter, max(0.0, (thickness - MIN_TOP) / 2.0))
    return batter


# Returns how far a face moves outward for each metre of height: an edge of a wall that leans (degrees, positive
# toward the right side) and has a batter (metres at the wall's height).
def face_move(side, lean, batter, height):
    if side is None:
        return 0.0
    tilt = math.tan(math.radians(lean)) * (1.0 if side == "right" else -1.0)
    return tilt - (batter / height if height > 1e-9 else 0.0)


# Returns the sideways move per metre of height of every point of a wall ring, as core's applyWallSlopes works it
# out. walls maps a wall id to (lean, batter, thickness, height).
def ring_slope(ring, walls):
    points = ring["points"]
    count = len(points)
    normals = []
    moves = []
    for i in range(count):
        a, b = points[i], points[(i + 1) % count]
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        normals.append(((b[1] - a[1]) / length, -(b[0] - a[0]) / length))
        info = walls.get(ring["edges"][i]["wall"])
        if info is None:
            moves.append(0.0)
        else:
            lean, batter, thickness, height = info
            moves.append(face_move(ring["edges"][i]["side"], lean, effective_batter(thickness, batter), height))
    result = []
    for i in range(count):
        n0, n1 = normals[i - 1], normals[i]
        m0, m1 = moves[i - 1], moves[i]
        det = n0[0] * n1[1] - n0[1] * n1[0]
        if abs(det) < PARALLEL:
            average = (m0 + m1) / 2.0
            move = [n1[0] * average, n1[1] * average]
        else:
            move = [(m0 * n1[1] - m1 * n0[1]) / det, (n0[0] * m1 - n1[0] * m0) / det]
            size = math.hypot(*move)
            limit = MOST_REACH * max(abs(m0), abs(m1))
            if size > limit > 0.0:
                move = [move[0] * limit / size, move[1] * limit / size]
        result.append(move)
    return result


# Puts the slope on every ring of a wall solid whose walls lean or have a batter.
def apply_slopes(solid, walls):
    for ring in [solid["outline"]] + list(solid["holes"]):
        found = ring_slope(ring, walls)
        if any(abs(v[0]) > 1e-12 or abs(v[1]) > 1e-12 for v in found):
            ring["slope"] = found


# Returns the thickness of a wall at a height above its foot.
def thickness_at(thickness, batter, wall_height, up):
    top = effective_batter(thickness, batter)
    return thickness - 2.0 * top * min(up, wall_height) / wall_height


# Works out one opening on a straight leaning or battered wall the way core's openingBuild does. wall is
# (lean, batter, thickness, height). centre, tangent and right are world X and Y of the wall's centre line.
def opening(oid, wall_id, kind, shape, outline, width, height, sill, centre, tangent, right, wall, hinge="start"):
    lean, batter, thickness, wall_height = wall
    shear = math.tan(math.radians(lean))
    flat_bottom = sill == 0 and kind in ("door", "plain")
    inner = oh.inset(outline, oh.FRAME, flat_bottom)
    if flat_bottom:
        inner = [(u, max(v, 0.0)) for u, v in inner]
    rings = {}
    for name, sign in (("right", 1.0), ("left", -1.0)):
        ring = []
        for u, v in outline:
            z = sill + v
            if sill == 0 and v <= 1e-9:
                z -= oh.MARGIN
            if sill + height >= wall_height - 1e-9 and v >= height - 1e-9:
                z += oh.MARGIN
            reach = max(thickness / 2.0 + oh.MARGIN, thickness_at(thickness, batter, wall_height, z) / 2.0 + oh.MARGIN)
            across = shear * z + sign * reach
            ring.append([centre[0] + tangent[0] * u + right[0] * across, centre[1] + tangent[1] * u + right[1] * across, z])
        rings[name] = ring
    threshold = []
    if sill == 0:
        hw, ht = width / 2, thickness / 2
        corners = [(-hw, -ht), (hw, -ht), (hw, ht), (-hw, ht)]
        threshold = [[centre[0] + tangent[0] * u + right[0] * w, centre[1] + tangent[1] * u + right[1] * w]
                     for u, w in corners]
        threshold.reverse()
    found = oh.opening_dict(oid, wall_id, kind, shape, width, height, sill, hinge, centre, tangent, right, False,
                            outline, inner, rings, threshold)
    found["thickness"] = thickness_at(thickness, batter, wall_height, sill + height / 2.0)
    if shear:
        found["shear"] = shear
    return found


# The edges of a ring of the given walls, one entry per edge: (wall, side).
def edges(items):
    return [{"wall": w, "side": s, "room": None, "material": None} for w, s in items]


# Returns a floor with one free standing wall: a box of the given length and thickness along world X from x0, centred
# on y = 0, with its right face toward -Y. Its solid has the slope of the wall.
def free_wall_floor(wall_id, x0, length, thickness, height, lean, batter, openings):
    half = thickness / 2.0
    points = [(x0, -half), (x0 + length, -half), (x0 + length, half), (x0, half)]
    ring = oh.ring(points, edges([(wall_id, "right"), (wall_id, None), (wall_id, "left"), (wall_id, None)]))
    solid = {"height": height, "top_material": None, "outline": ring, "holes": []}
    apply_slopes(solid, {wall_id: (lean, batter, thickness, height)})
    return {"id": "f1", "elevation": 0.0, "ceiling_height": height, "wall_solids": [solid], "openings": openings,
            "rooms": [], "items": [], "slab": oh.NO_SLAB, "stairs": [], "roofs": []}


# Returns a job that builds the floors, with its slots filled in.
def job(floors):
    return oh.job(floors)


# Returns the floor of the square room of the opening helpers with its faces named as core names them (the room side
# of a wall is its right side, the outside its left). walls maps a wall id (w1 north, w2 east, w3 south, w4 west) to
# (lean, batter). The ceiling of the room follows the tops of the walls.
def room_floor(walls, openings, height=3.0):
    outer = oh.ring(oh.OUTER, edges([("w4", "left"), ("w3", "left"), ("w2", "left"), ("w1", "left")]))
    hole = oh.ring(oh.HOLE, edges([("w1", "right"), ("w2", "right"), ("w3", "right"), ("w4", "right")]))
    solid = {"height": height, "top_material": None, "outline": outer, "holes": [hole]}
    apply_slopes(solid, {w: (lean, batter, oh.THICKNESS, height) for w, (lean, batter) in walls.items()})
    moved = {}
    for point, move in zip(hole["points"], hole.get("slope", [[0.0, 0.0]] * len(hole["points"]))):
        moved[tuple(point)] = (point[0] + move[0] * height, point[1] + move[1] * height)
    ceiling = [list(moved[p]) for p in oh.ROOM]
    room = {"id": "r1", "type": "living", "area": 14.44, "floor_z": 0.0, "ceiling_z": height,
            "floor_material": None, "ceiling_material": None,
            "polygons": [{"outline": [list(p) for p in oh.ROOM], "holes": []}],
            "ceiling_polygons": [{"outline": ceiling, "holes": []}]}
    return {"id": "f1", "elevation": 0.0, "ceiling_height": height, "wall_solids": [solid], "openings": openings,
            "rooms": [room], "items": [], "slab": oh.NO_SLAB, "stairs": [], "roofs": []}
