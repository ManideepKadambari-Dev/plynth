import math

import bmesh
import bpy

from . import Step, clean_faces, count, report, slot_name
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 35
MIN_AREA = 1e-9
WELD = 1e-8
# The face attribute that marks a side face a wall face meets in one plane: 1 at its bottom edge, 2 at its top edge.
FLUSH_LAYER = "plynth_flush"
FLUSH_BOTTOM = 1
FLUSH_TOP = 2
# The face attribute that marks a cover face: a bottom face on the walls below or a top face under the walls above.
COVER_LAYER = "plynth_cover"
TOP_SIDE = 3
LEVEL = 1e-5
FLAT = 0.999


# Lays the slab above every floor that has one: one object per floor with side faces on every ring, the
# undersides that show, the ledge tops too narrow for a roof, and cover faces under the walls of the floor and over
# the walls of the floor above, so the band round the slab is a solid with no hollow behind it. The rest of the top
# and bottom is never built because the rooms' floors and ceilings or a roof lie there.
def run(ctx):
    floors = ctx.params["floors"]
    # A partial build lists only the floors it rebuilds; the floor above may be a kept one.
    every = ctx.state.get("all_floors") or floors
    order = [entry["id"] for entry in every]
    for floor in floors:
        slab = floor["slab"]
        if not slab["polygons"] and not slab["undersides"] and not slab["tops"]:
            continue
        number = order.index(floor["id"])
        above = every[number + 1] if number + 1 < len(every) else None
        try:
            make_slab(ctx, floor, slab, above)
        except Exception as error:
            report(ctx, "slab_failed", "error", "The slab of floor %s could not be built: %s" % (floor["id"], error),
                   floor["id"], floor["id"])


# Returns a ring oriented anticlockwise (outer) or clockwise (hole) seen from above. A ring with fewer than
# three points, a bad number or no area is refused.
def oriented(ring, outer):
    points = [(float(p[0]), float(p[1])) for p in ring]
    if len(points) < 3 or not all(math.isfinite(c) for p in points for c in p):
        raise ValueError("a ring has fewer than three points or a bad number")
    area = meshes.polygon_area(points)
    if abs(area) < MIN_AREA:
        raise ValueError("a ring has no area")
    return points if (area > 0) == outer else points[::-1]


# Says whether oriented turns a ring round, so its edges run the other way from the ones the job describes.
def is_turned(ring, outer):
    points = [(float(p[0]), float(p[1])) for p in ring]
    return (meshes.polygon_area(points) > 0) != outer


# Returns the side names of a ring in the order of the ring after oriented turned it, so that names[i] stays
# the name of the edge from point i to the next. A turned ring has its edges in the opposite order.
def sides_for(ring, names, outer):
    if len(names) != len(ring):
        raise ValueError("a ring has %d points but %d side names" % (len(ring), len(names)))
    turned = is_turned(ring, outer)
    if not turned:
        return list(names)
    return [names[(len(names) - 2 - i) % len(names)] for i in range(len(names))]


# Returns how the side faces of every ring meet the walls, as a pair (outline joins, hole joins) per polygon, from
# the job's side_faces. Jobs before 0.4.3 have none: then every pair is (None, a None per hole).
def side_joins(slab):
    found = slab.get("side_faces")
    polygons = slab["polygons"]
    if found is None:
        return [(None, [None] * len(polygon["holes"])) for polygon in polygons]
    if len(found) != len(polygons):
        raise ValueError("%d polygons but %d side face lists" % (len(polygons), len(found)))
    return [(entry["outline"], entry["holes"]) for entry in found]


# Returns the slot index, flush marks and u of every edge of a ring in the order of the ring after oriented turned
# it: a face a wall face meets in one plane takes that wall's slot, the others the slot of their kind. u is the
# face's "u" from core, or None when the job has none.
def ring_faces(ctx, used, kinds, ring, names, joins, outer):
    names = sides_for(ring, names, outer)
    joins = sides_for(ring, joins, outer) if joins is not None else [None] * len(names)
    slots = []
    flush = []
    starts = [join.get("u") if join else None for join in joins]
    for name, join in zip(names, joins):
        wall_slot = join.get("slot") if join else None
        slots.append(slot(used, slot_name(ctx, wall_slot) if wall_slot else kinds[name]))
        marks = 0
        if join and join.get("flush_bottom"):
            marks |= FLUSH_BOTTOM
        if join and join.get("flush_top"):
            marks |= FLUSH_TOP
        flush.append(marks)
    return slots, flush, starts


# Returns the side names of every ring of every polygon, as a pair (outline names, hole names) per polygon.
def side_names(slab):
    polygons = slab["polygons"]
    sides = slab["sides"]
    if len(sides) != len(polygons):
        raise ValueError("%d polygons but %d side lists" % (len(polygons), len(sides)))
    for polygon, entry in zip(polygons, sides):
        if len(entry["holes"]) != len(polygon["holes"]):
            raise ValueError("a polygon has %d holes but %d hole side lists" % (len(polygon["holes"]), len(entry["holes"])))
    return [(entry["outline"], entry["holes"]) for entry in sides]


# Adds the side faces of one ring from z0 to z1 facing away from the slab, with u along the ring and v the
# height above the ground, so brick courses run on from the walls below and above. slots holds the slot of each
# edge and flush its flush marks (FLUSH_BOTTOM, FLUSH_TOP), kept in the FLUSH_LAYER face attribute when any is set.
# starts holds the u of each face's start from core, the same as the wall faces on its line; where it is None the
# face takes the distance along the ring. On a turned ring the faces run against the wall line, so a face starts at
# u plus its length and u counts down along it.
def add_sides(bm, ring, z0, z1, slots, flush=None, starts=None, turned=False):
    uv = meshes.uv_layer(bm)
    marks = None
    if flush and any(flush):
        marks = bm.faces.layers.int.get(FLUSH_LAYER) or bm.faces.layers.int.new(FLUSH_LAYER)
    bottom = [bm.verts.new((x, y, z0)) for x, y in ring]
    top = [bm.verts.new((x, y, z1)) for x, y in ring]
    along = 0.0
    for i, p in enumerate(ring):
        j = (i + 1) % len(ring)
        q = ring[j]
        length = math.hypot(q[0] - p[0], q[1] - p[1])
        face = bm.faces.new([bottom[i], bottom[j], top[j], top[i]])
        face.material_index = slots[i]
        if marks is not None:
            face[marks] = flush[i]
        given = bool(starts) and starts[i] is not None
        start = float(starts[i]) if given else along
        first, second = (start + length, start) if (turned and given) else (start, start + length)
        for k, loop in enumerate(face.loops):
            loop[uv].uv = (first if k in (0, 3) else second, z0 if k < 2 else z1)
        along += length


# Returns triangles (index triples) that fill an anticlockwise ring without holes, by cutting off one ear at a time.
# It only uses the sign of cross products in double precision, so a ledge a micrometre wide still fills.
def ear_clip(ring):
    order = list(range(len(ring)))
    triangles = []

    def cross(a, b, c):
        return ((ring[b][0] - ring[a][0]) * (ring[c][1] - ring[a][1])
                - (ring[b][1] - ring[a][1]) * (ring[c][0] - ring[a][0]))

    def inside(p, a, b, c):
        return cross(a, b, p) >= 0 and cross(b, c, p) >= 0 and cross(c, a, p) >= 0

    while len(order) > 3:
        for k in range(len(order)):
            a, b, c = order[k - 1], order[k], order[(k + 1) % len(order)]
            if cross(a, b, c) <= 0:
                continue
            if any(inside(p, a, b, c) for p in order if p not in (a, b, c)):
                continue
            triangles.append((a, b, c))
            del order[k]
            break
        else:
            raise ValueError("a ledge ring could not be filled")
    triangles.append(tuple(order))
    return triangles


# Adds a face at height z for a ledge top (up) or an overhang underside (down) and returns the faces. Both can be
# slivers that the usual triangulation drops or doubles up, so its answer is checked against the area and, for a
# polygon without holes, replaced by ear clipping.
def add_ledge(bm, outline, holes, z, up=True):
    # Measured from the outline's first point, so points far from the origin stay apart in float32. The
    # vertices keep their own places.
    ox, oy = outline[0][0], outline[0][1]
    near = [[[p[0] - ox, p[1] - oy] for p in ring] for ring in [outline] + list(holes)]
    triangles = meshes.triangulate(near[0], near[1:])
    points = outline + [p for hole in holes for p in hole]
    flat = [p for ring in near for p in ring]
    wanted = meshes.polygon_area(near[0]) + sum(meshes.polygon_area(h) for h in near[1:])
    got = sum(abs(meshes.polygon_area([flat[i] for i in t])) for t in triangles)
    if any(len(set(t)) < 3 for t in triangles) or abs(got - wanted) > 1e-3 * wanted:
        if holes:
            raise ValueError("a ledge with holes could not be filled")
        triangles = ear_clip(near[0])
    if not up:
        triangles = [(a, c, b) for a, b, c in triangles]
    verts = [bm.verts.new((p[0], p[1], z)) for p in points]
    return [bm.faces.new([verts[i] for i in t]) for t in triangles]


# Returns the slot index of a material name, adding the name to used when it is new, so an object only gets
# the materials its faces use and two parts with the same material share a slot.
def slot(used, name):
    if name not in used:
        used.append(name)
    return used.index(name)


# Returns the walls object of a floor: the one this build made, else the one a kept floor of a partial build left in
# the scene, else None.
def walls_of(ctx, floor_id):
    found = ctx.state.get("walls_objects", {}).get(floor_id)
    if found is not None:
        return found
    found = bpy.data.objects.get("%s_Walls" % floor_id)
    return found if found is not None and found.type == "MESH" else None


# Says whether a point lies inside a ring of (x, y) points, by counting crossings.
def inside_ring(point, ring):
    x, y = point
    inside = False
    for i, p in enumerate(ring):
        q = ring[i - 1]
        if (p[1] > y) != (q[1] > y) and x < (q[0] - p[0]) * (y - p[1]) / (q[1] - p[1]) + p[0]:
            inside = not inside
    return inside


# Says whether a point lies in one of the polygons: inside an outline and in none of its holes.
def inside_polygons(point, polygons):
    for polygon in polygons:
        if inside_ring(point, polygon["outline"]) and not any(inside_ring(point, h) for h in polygon["holes"]):
            return True
    return False


# Returns the flat cap faces of a walls object at height z, as lists of world points: the wall tops (looking up) or the
# wall bottoms (looking down). Only caps whose middle lies on the slab and off the parts that have faces of their own
# (keep_out) are returned, so a cover never lies on an underside, a ledge or a stair well.
def wall_caps(walls, z, up, polygons, keep_out):
    if walls is None or walls.type != "MESH":
        return []
    mesh = walls.data
    matrix = walls.matrix_world
    sides = mesh.attributes.get("plynth_side")
    caps = []
    for polygon in mesh.polygons:
        if sides is not None and sides.domain == "FACE" and sides.data[polygon.index].value != TOP_SIDE:
            continue
        points = [matrix @ mesh.vertices[i].co for i in polygon.vertices]
        normal = (matrix.to_3x3() @ polygon.normal).normalized()
        if (normal.z if up else -normal.z) < FLAT:
            continue
        if any(abs(p.z - z) > LEVEL for p in points):
            continue
        middle = (sum(p.x for p in points) / len(points), sum(p.y for p in points) / len(points))
        if not inside_polygons(middle, polygons) or inside_polygons(middle, keep_out):
            continue
        caps.append([(p.x, p.y) for p in points])
    return caps


# Adds the cover faces of a slab: under each wall top of the floor at the slab's bottom, looking down, and over each
# wall bottom of the floor above at the slab's top, looking up, each a copy of the wall's own cap turned round, with
# UVs in world X and Y (mirrored in Y under the slab, as on the undersides) and the slot of the slab's edge, added to
# used when the first cover is made. The faces carry COVER_LAYER, which keeps their edges sharp (bevel.py). Returns
# how many faces were added.
def add_covers(ctx, bm, floor, slab, above, used, edge_name):
    plans = [(walls_of(ctx, floor["id"]), slab["bottom"], True, slab["undersides"])]
    if above is not None:
        plans.append((walls_of(ctx, above["id"]), slab["top"], False, slab["tops"]))
    found = [(z, under, cap) for walls, z, under, keep_out in plans
             for cap in wall_caps(walls, z, under, slab["polygons"], keep_out)]
    if not found:
        return 0
    marks = bm.faces.layers.int.get(COVER_LAYER) or bm.faces.layers.int.new(COVER_LAYER)
    meshes.uv_layer(bm)
    index = slot(used, edge_name)
    added = 0
    for z, under, cap in found:
        verts = [bm.verts.new((x, y, z)) for x, y in cap[::-1]]
        try:
            face = bm.faces.new(verts)
        except ValueError:
            for vert in verts:
                bm.verts.remove(vert)
            continue
        face.material_index = index
        face[marks] = 1
        meshes.world_uvs(bm, [face], flip_y=under)
        added += 1
    return added


# Builds the slab object of one floor. above is the floor above it in the job, or None for the top floor.
def make_slab(ctx, floor, slab, above=None):
    slots = slab["slots"]
    names = [slot_name(ctx, slots["edge"]), slot_name(ctx, slots["well"]), slot_name(ctx, slots["underside"])]
    kinds = {"edge": names[0], "well": names[1]}
    used = []
    bm = bmesh.new()
    try:
        joins = side_joins(slab)
        for polygon, (outline_names, hole_names), (outline_joins, hole_joins) in zip(slab["polygons"],
                                                                                    side_names(slab), joins):
            if len(hole_joins) != len(polygon["holes"]):
                raise ValueError("a polygon has %d holes but %d hole side face lists" % (len(polygon["holes"]),
                                                                                         len(hole_joins)))
            ring = oriented(polygon["outline"], True)
            slots, flush, starts = ring_faces(ctx, used, kinds, polygon["outline"], outline_names, outline_joins, True)
            add_sides(bm, ring, slab["bottom"], slab["top"], slots, flush, starts,
                      is_turned(polygon["outline"], True))
            for hole, hole_sides, hole_join in zip(polygon["holes"], hole_names, hole_joins):
                ring = oriented(hole, False)
                slots, flush, starts = ring_faces(ctx, used, kinds, hole, hole_sides, hole_join, False)
                add_sides(bm, ring, slab["bottom"], slab["top"], slots, flush, starts, is_turned(hole, False))
        for polygon in slab["undersides"]:
            outline = oriented(polygon["outline"], True)
            holes = [oriented(hole, False) for hole in polygon["holes"]]
            faces = add_ledge(bm, outline, holes, slab["bottom"], False)
            meshes.world_uvs(bm, faces, flip_y=True)
            for face in faces:
                face.material_index = slot(used, names[2])
        for polygon in slab["tops"]:
            outline = oriented(polygon["outline"], True)
            holes = [oriented(hole, False) for hole in polygon["holes"]]
            faces = add_ledge(bm, outline, holes, slab["top"])
            meshes.world_uvs(bm, faces)
            for face in faces:
                face.material_index = slot(used, names[0])
        if bm.faces:
            add_covers(ctx, bm, floor, slab, above, used, names[0])
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=WELD)
        collection = ctx.state["collections"][floor["id"]]
        obj = meshes.make_object("%s_Slab" % floor["id"], bm, collection, floor["id"], "slab")
    except Exception:
        bm.free()
        raise
    meshes.add_slots(obj, used)
    clean_faces.clean_object(obj)
    count(ctx, "slabs", floor=floor["id"])


BUILD_STEPS.register("slabs", Step(ORDER, "Laying floor slabs", run))
