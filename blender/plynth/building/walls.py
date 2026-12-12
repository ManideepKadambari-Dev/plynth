import math

import bmesh
import bpy
from mathutils import Vector

from . import Step, count, slot_name
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 10
SIDE_CODES = {"left": 0, "right": 1, None: 2}
TOP_SIDE = 3
JOIN_TOLERANCE = 1e-5


# Raises the walls of every floor: one mesh per floor from all its wall solids. Side faces carry the wall,
# the room they look into and the side as face attributes, a material through their slot and UVs in metres.
# The v of a side face is the height above the ground, not above its floor, so brick courses run on from one
# storey to the next and across the slab edges between them.
def run(ctx):
    for floor in ctx.params["floors"]:
        if floor["wall_solids"]:
            make_walls(ctx, floor)


# Returns the index of value in items, adding it first when it is new, or -1 for none.
def index_of(items, value):
    if value is None:
        return -1
    if value not in items:
        items.append(value)
    return items.index(value)


# Returns, for every ring edge counted over the outline and then each hole, the u at the start of the edge and the
# edge length. The u is the edge's own "u" from core, which faces on one line share across joins, corners and
# storeys; a job without it (kit pieces, jobs before 0.4.3) gets the distance along the ring from its first point.
def ring_distances(rings):
    result = []
    for ring in rings:
        points = ring["points"]
        along = 0.0
        for i, p in enumerate(points):
            q = points[(i + 1) % len(points)]
            length = math.hypot(q[0] - p[0], q[1] - p[1])
            given = ring["edges"][i].get("u") if i < len(ring["edges"]) else None
            result.append((along if given is None else float(given), length))
            along += length
    return result


# Builds the walls object of one floor. Solids of different heights that touch (a half wall against a full
# one) are joined into one closed mesh, so no face lies on a face of the same plane that looks the other way.
# When the join leaves the mesh open the walls are built again with the solids kept apart.
def make_walls(ctx, floor):
    collection = ctx.state["collections"][floor["id"]]
    for join in (True, False):
        bm, walls, rooms, slots, joined = build_mesh(ctx, floor, join)
        obj = meshes.make_object("%s_Walls" % floor["id"], bm, collection, floor["id"], "walls")
        if not joined or meshes.heal_t_junctions(obj):
            break
        mesh = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.meshes.remove(mesh)
    meshes.add_slots(obj, slots)
    obj["plynth_walls"] = walls
    obj["plynth_rooms"] = rooms
    for _ in floor["wall_solids"]:
        count(ctx, "wall_solids", floor=floor["id"])
    ctx.state.setdefault("walls_objects", {})[floor["id"]] = obj


# Builds the bmesh of a floor's wall solids, with the lists of wall names, room names and material slots that its
# face values point into. The last value tells whether touching solids were joined.
def build_mesh(ctx, floor, join):
    bm = bmesh.new()
    wall_layer = bm.faces.layers.int.new("plynth_wall")
    room_layer = bm.faces.layers.int.new("plynth_room")
    side_layer = bm.faces.layers.int.new("plynth_side")
    uv = meshes.uv_layer(bm)
    walls = []
    rooms = []
    slots = []
    sides = []
    elevation = floor["elevation"]
    for solid in floor["wall_solids"]:
        rings = oriented_rings(solid)
        points = [ring["points"] for ring in rings]
        edges = [edge for ring in rings for edge in ring["edges"]]
        distances = ring_distances(rings)
        top_name = slot_name(ctx, solid["top_slot"])
        own = []
        slopes = ring_slopes(rings)
        for face, kind, edge_index in meshes.add_prism(bm, points, elevation + solid.get("bottom", 0.0),
                                                       elevation + solid["height"], slopes):
            if kind == "side":
                if is_upright(face):
                    own.append(face)
                edge = edges[edge_index]
                face[wall_layer] = index_of(walls, edge["wall"])
                face[room_layer] = index_of(rooms, edge["room"])
                face[side_layer] = SIDE_CODES[edge["side"]]
                name = slot_name(ctx, edge["slot"])
                along, length = distances[edge_index]
                first, second = (along + length, along) if edge.get("down") else (along, along + length)
                for k, loop in enumerate(face.loops):
                    loop[uv].uv = (first if k in (0, 3) else second, loop.vert.co.z)
            else:
                face[wall_layer] = -1
                face[room_layer] = -1
                face[side_layer] = TOP_SIDE
                name = top_name
                for loop in face.loops:
                    loop[uv].uv = (loop.vert.co.x, loop.vert.co.y)
            face.material_index = index_of(slots, name)
        sides.append(own)
    joined = join and join_touching(bm, sides, uv)
    return bm, walls, rooms, slots, joined


# Returns the rings of a solid (outline, then holes) with the outline running anticlockwise and the holes clockwise
# seen from above, as the faces of add_prism need to look outward, whatever order the job gave the points in. A ring
# turned round gets its edges in the order of its points (as slabs.sides_for does; a wall's left and right are its own,
# so they stay), the slope turned with it and its edges marked "down": the faces run against the u the job gave
# them, so u counts down.
def oriented_rings(solid):
    result = []
    for k, ring in enumerate([solid["outline"]] + list(solid["holes"])):
        points = ring["points"]
        edges = ring["edges"]
        area = meshes.polygon_area([(float(p[0]), float(p[1])) for p in points]) if len(points) >= 3 else 0.0
        if area == 0.0 or (area > 0.0) == (k == 0) or len(edges) != len(points):
            result.append(ring)
            continue
        count = len(points)
        turned = []
        for i in range(count):
            edge = dict(edges[(count - 2 - i) % count])
            edge["down"] = True
            turned.append(edge)
        slope = ring.get("slope")
        result.append({"points": points[::-1], "edges": turned, "slope": slope[::-1] if slope else None})
    return result


# Returns the sideways move per metre of height of every ring of a solid, or None when none of its walls is sloped.
def ring_slopes(rings):
    if not any(ring.get("slope") for ring in rings):
        return None
    return [ring.get("slope") or [(0.0, 0.0)] * len(ring["points"]) for ring in rings]


# Returns true when a side face made by add_prism stands straight up. Only these faces can be joined to the faces of
# touching solids; a leaning face is left as it is.
def is_upright(face):
    a, b, c, d = (loop.vert.co for loop in face.loops)
    return abs(d.x - a.x) < JOIN_TOLERANCE and abs(d.y - a.y) < JOIN_TOLERANCE \
        and abs(c.x - b.x) < JOIN_TOLERANCE and abs(c.y - b.y) < JOIN_TOLERANCE


# Returns the frame of a side face made by add_prism: its start, the unit direction along it, its length and its
# lowest and highest z.
def side_frame(face):
    start = face.loops[0].vert.co
    end = face.loops[1].vert.co
    direction = Vector((end.x - start.x, end.y - start.y, 0.0))
    length = direction.length
    if length > 1e-9:
        direction = direction / length
    return Vector((start.x, start.y, 0.0)), direction, length, start.z, face.loops[3].vert.co.z


# Returns the part of the rectangle (s0, s1, z0, z1) that lies outside the cut, as up to four rectangles. A cut that
# does not reach the rectangle leaves it whole.
def subtract_rect(rect, cut):
    s0, s1, z0, z1 = rect
    c0 = max(cut[0], s0)
    c1 = min(cut[1], s1)
    d0 = max(cut[2], z0)
    d1 = min(cut[3], z1)
    if c1 - c0 <= JOIN_TOLERANCE or d1 - d0 <= JOIN_TOLERANCE:
        return [rect]
    result = []
    if c0 > s0 + JOIN_TOLERANCE:
        result.append((s0, c0, z0, z1))
    if c1 < s1 - JOIN_TOLERANCE:
        result.append((c1, s1, z0, z1))
    if d0 > z0 + JOIN_TOLERANCE:
        result.append((c0, c1, z0, d0))
    if d1 < z1 - JOIN_TOLERANCE:
        result.append((c0, c1, d1, z1))
    return result


# Returns the area two side faces share, as a rectangle in the frame of each, or None. The faces share area when
# they lie in one plane, look in opposite directions and overlap.
def shared_area(a, b):
    origin_a, dir_a, length_a, low_a, high_a = a
    origin_b, dir_b, length_b, low_b, high_b = b
    if dir_a.dot(dir_b) > -1.0 + JOIN_TOLERANCE:
        return None
    if abs((origin_b - origin_a).cross(dir_a).z) > JOIN_TOLERANCE:
        return None
    start_b = (origin_b - origin_a).dot(dir_a)
    lo = max(0.0, start_b - length_b)
    hi = min(length_a, start_b)
    low = max(low_a, low_b)
    high = min(high_a, high_b)
    if hi - lo <= JOIN_TOLERANCE or high - low <= JOIN_TOLERANCE:
        return None
    in_b = sorted(((origin_a + dir_a * lo - origin_b).dot(dir_b), (origin_a + dir_a * hi - origin_b).dot(dir_b)))
    return (lo, hi, low, high), (in_b[0], in_b[1], low, high)


# Cuts, from the side faces of every solid, the area that lies against a side face of another solid, and welds
# what is left, so the solids become one mesh without the faces between them. sides holds the side faces of each
# solid. Returns true when anything was joined.
def join_touching(bm, sides, uv):
    if len(sides) < 2:
        return False
    frames = {face: side_frame(face) for faces in sides for face in faces}
    cuts = {}
    for i, faces in enumerate(sides):
        for j in range(i + 1, len(sides)):
            for a in faces:
                for b in sides[j]:
                    found = shared_area(frames[a], frames[b])
                    if found:
                        cuts.setdefault(a, []).append(found[0])
                        cuts.setdefault(b, []).append(found[1])
    if not cuts:
        return False
    layers = [bm.faces.layers.int[name] for name in ("plynth_wall", "plynth_room", "plynth_side")]
    for face, found in cuts.items():
        origin, direction, length, low, high = frames[face]
        u0 = face.loops[0][uv].uv[0]
        u1 = face.loops[1][uv].uv[0]
        pieces = [(0.0, length, low, high)]
        for cut in found:
            pieces = [part for piece in pieces for part in subtract_rect(piece, cut)]
        for s0, s1, z0, z1 in pieces:
            corners = []
            for s, z in ((s0, z0), (s1, z0), (s1, z1), (s0, z1)):
                point = origin + direction * s
                corners.append(bm.verts.new((point.x, point.y, z)))
            piece = bm.faces.new(corners)
            piece.material_index = face.material_index
            for layer in layers:
                piece[layer] = face[layer]
            for loop in piece.loops:
                along = (loop.vert.co - origin).dot(direction)
                loop[uv].uv = (u0 + (u1 - u0) * along / length, loop.vert.co.z)
    bmesh.ops.delete(bm, geom=list(cuts), context="FACES")
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=JOIN_TOLERANCE)
    return True


BUILD_STEPS.register("walls", Step(ORDER, "Raising walls", run))
