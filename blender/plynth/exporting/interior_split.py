import bmesh
import bpy
import numpy as np
from mathutils import Vector
from mathutils.kdtree import KDTree
from mathutils.bvhtree import BVHTree

from . import Step, split_meshes
from . import zone_rules as rules
from ..registry import EXPORT_STEPS

ORDER = 28
SHELL_KINDS = ("walls", "floor", "ceiling", "slab", "roof")
BLOCKING_KINDS = ("walls", "floor", "ceiling", "slab", "roof", "stair", "door", "window")
LIFT = 0.02
REACH = 500.0
TILT = 0.7071067811865476
MAX_SAMPLES = 5


# Says whether an object takes part: a mesh of the building that is not a kit piece or an instance.
def takes_part(obj):
    return obj.type == "MESH" and obj.get("plynth_kind") not in ("collision", "kit", "instance", "group", "lod")


# Reads one integer face attribute of a mesh as a list, or returns None when the mesh has none.
def face_ints(mesh, name):
    attribute = mesh.attributes.get(name)
    if attribute is None or attribute.domain != "FACE" or attribute.data_type != "INT":
        return None
    values = np.zeros(len(mesh.polygons), dtype=np.int32)
    if len(values):
        attribute.data.foreach_get("value", values)
    return values.tolist()


# Turns face numbers into names through the list an object keeps beside them; None where there is none.
def face_names(numbers, names, count):
    if numbers is None or names is None:
        return [None] * count
    names = list(names)
    return [names[i] if 0 <= i < len(names) else None for i in numbers]


# Returns, for every polygon of a mesh, the walls of the polygons that share an edge with it, for the polygons
# that have no wall of their own (the tops and bottoms), and an empty list for the others.
def touching_walls(mesh, walls):
    found = [[] for _ in walls]
    wanted = [i for i, wall in enumerate(walls) if wall is None]
    if not wanted:
        return found
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bm.faces.ensure_lookup_table()
        for index in wanted:
            names = set()
            for edge in bm.faces[index].edges:
                for other in edge.link_faces:
                    if other.index != index and walls[other.index] is not None:
                        names.add(walls[other.index])
            found[index] = sorted(names)
    finally:
        bm.free()
    return found


# Works out which faces of a walls mesh are inside, by the rooms the faces look into. Returns (a list of 1 and 0 for
# each polygon, the set of wall ids that are inside walls, the corner points of every cut face of an opening with
# the flag of the face). A mesh of an older build without the wall and room numbers on its faces is all outside.
def classify_walls(obj):
    mesh = obj.data
    total = len(mesh.polygons)
    walls = face_names(face_ints(mesh, "plynth_wall"), obj.get("plynth_walls"), total)
    rooms = face_names(face_ints(mesh, "plynth_room"), obj.get("plynth_rooms"), total)
    sides = face_ints(mesh, "plynth_side")
    if sides is None or face_ints(mesh, "plynth_wall") is None or face_ints(mesh, "plynth_room") is None:
        return [0] * total, set(), []
    flags, interior = rules.wall_faces(walls, sides, rooms, touching_walls(mesh, walls))
    cuts = []
    for polygon, side, flag in zip(mesh.polygons, sides, flags):
        if side == rules.CUT:
            cuts.extend((tuple(mesh.vertices[i].co), 1 if flag else 0) for i in polygon.vertices)
    return [1 if flag else 0 for flag in flags], interior, cuts


# Returns the middle of an object's box.
def centre_of(obj):
    points = np.zeros(len(obj.data.vertices) * 3, dtype=np.float64)
    obj.data.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    if not len(points):
        return Vector((0.0, 0.0, 0.0))
    return Vector(((points.min(axis=0) + points.max(axis=0)) / 2.0).tolist())


# Says for each door or window object whether it stands in an inside wall: its middle is nearest to a cut face of
# an opening that the walls told apart as inside. cuts are the points and flags classify_walls returned.
def doors_inside(objects, cuts):
    if not cuts:
        return {}
    tree = KDTree(len(cuts))
    for number, (point, _) in enumerate(cuts):
        tree.insert(point, number)
    tree.balance()
    found = {}
    for obj in objects:
        if obj.get("plynth_kind") in ("door", "window") and len(obj.data.vertices):
            _, number, _ = tree.find(centre_of(obj))
            found[obj.name] = bool(cuts[number][1])
    return found


# Builds the tree the rays are cast against: every polygon of the walls, floors, ceilings, slabs, roofs, stairs,
# doors and windows, glass included, since a window shuts a room off from the street as far as the looking goes.
# Returns None when there is nothing.
def blocking_tree(meshes):
    vertices = []
    triangles = []
    for obj in meshes:
        if obj.get("plynth_kind") not in BLOCKING_KINDS:
            continue
        mesh = obj.data
        mesh.calc_loop_triangles()
        count = len(mesh.vertices)
        if not count or not len(mesh.loop_triangles):
            continue
        points = np.zeros(count * 3, dtype=np.float64)
        mesh.vertices.foreach_get("co", points)
        corners = np.zeros(len(mesh.loop_triangles) * 3, dtype=np.int64)
        mesh.loop_triangles.foreach_get("vertices", corners)
        offset = len(vertices)
        vertices.extend(tuple(p) for p in points.reshape(-1, 3).tolist())
        triangles.extend(tuple(t) for t in (corners.reshape(-1, 3) + offset).tolist())
    if not triangles:
        return None
    return BVHTree.FromPolygons(vertices, triangles, epsilon=0.0)


# Returns the points of a polygon the rays start from: its middle and, for a large polygon, points a fifth of the
# way in from some corners, so a polygon that is half under a porch roof and half under the sky is seen from
# both halves.
def sample_points(mesh, polygon):
    centre = Vector(polygon.center)
    points = [centre]
    corners = [mesh.vertices[i].co for i in polygon.vertices]
    step = max(1, len(corners) // (MAX_SAMPLES - 1))
    for corner in corners[::step][:MAX_SAMPLES - 1]:
        points.append(centre.lerp(Vector(corner), 0.8))
    return points


# Returns the directions the rays of a polygon take: along its normal and four leaning away from it.
def ray_directions(normal):
    normal = Vector(normal).normalized()
    helper = Vector((0.0, 0.0, 1.0)) if abs(normal.z) < 0.9 else Vector((1.0, 0.0, 0.0))
    first = normal.cross(helper).normalized()
    second = normal.cross(first).normalized()
    found = [normal]
    for lean in (first, -first, second, -second):
        found.append((normal * TILT + lean * TILT).normalized())
    return found


# Works out which polygons of an object are inside by casting rays: a polygon is outside when a ray from any of its
# points, along the normal or leaning away from it, gets out of the building. Returns a list of 1 and 0.
def classify_by_rays(obj, tree, two_sided=False):
    mesh = obj.data
    if tree is None:
        return [0] * len(mesh.polygons)
    found = []
    for polygon in mesh.polygons:
        escaped = []
        for side in ((1.0, -1.0) if two_sided else (1.0,)):
            normal = Vector(polygon.normal) * side
            for point in sample_points(mesh, polygon):
                origin = point + normal * LIFT
                for direction in ray_directions(normal):
                    escaped.append(tree.ray_cast(origin, direction, REACH)[0] is None)
                    if escaped[-1]:
                        break
                if escaped[-1]:
                    break
            if escaped[-1]:
                break
        found.append(1 if rules.enclosed(escaped) else 0)
    return found


# Writes the face flags (1 inside, 0 outside) into the integer face attribute of the object's mesh.
def write_flags(obj, flags):
    mesh = obj.data
    if not len(mesh.polygons):
        return
    attribute = mesh.attributes.get(rules.FACE_ATTRIBUTE)
    if attribute is None or attribute.domain != "FACE" or attribute.data_type != "INT":
        if attribute is not None:
            mesh.attributes.remove(attribute)
        attribute = mesh.attributes.new(rules.FACE_ATTRIBUTE, "INT", "FACE")
    attribute.data.foreach_set("value", np.array(flags, dtype=np.int32))


# Counts the triangles the polygons with the flag make.
def triangles_with(obj, flags, wanted):
    return sum(len(p.vertices) - 2 for p, flag in zip(obj.data.polygons, flags) if flag == wanted)


# Cuts the faces of an object that the flags mark as inside (1) into a new object with the given name, in the same
# collections and with the same custom properties, and returns it. The faces leave the object. Both then hold
# only the slots their faces use. Returns None when no face or every face is inside.
def cut_inside(obj, flags, new_name):
    total = len(flags)
    chosen = {i for i, flag in enumerate(flags) if flag == 1}
    if not chosen or len(chosen) == total:
        return None
    mesh = obj.data
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.faces.ensure_lookup_table()
    other = bm.copy()
    other.faces.ensure_lookup_table()
    bmesh.ops.delete(other, geom=[f for i, f in enumerate(other.faces) if i not in chosen], context="FACES")
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index in chosen], context="FACES")
    new_mesh = mesh.copy()
    new_mesh.name = new_name
    other.to_mesh(new_mesh)
    other.free()
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    new_mesh.update()
    taken = bpy.data.objects.new(new_name, new_mesh)
    for collection in obj.users_collection:
        collection.objects.link(taken)
    for key in obj.keys():
        if key.startswith("plynth_"):
            taken[key] = obj[key]
    split_meshes.tidy_slots(obj)
    split_meshes.tidy_slots(taken)
    return taken


# Gives the inside piece cut from an object a copy of each collision mesh the object has, so a mesh the player walks in
# has its own collision. Returns the new collision objects.
def copy_collision(ctx, obj, twin):
    made = []
    for hull in [h for h in ctx.state["collision"] if h.get("plynth_collision_for") == obj.name]:
        copy = hull.copy()
        copy.data = hull.data.copy()
        for collection in hull.users_collection:
            collection.objects.link(copy)
        copy["plynth_collision_for"] = twin.name
        made.append(copy)
    return made


# Says whether the job asks for anything that needs the faces told apart: the split, the outside only version, or a far
# version of the building (which leaves the rooms out and reads the tags this step gives).
def wanted(params):
    shaping = params.get("shaping") or {}
    return bool(shaping.get("split_interior")) or bool(shaping.get("exterior_only")) or bool(params.get("far_proxy"))


# Tells every face of the building inside or outside, in the integer face attribute plynth_inside (1 inside) of every
# mesh, and every whole object by its custom property plynth_zone. Walls are told by the rooms their faces look into,
# furniture is inside, floors, ceilings, slabs, roofs and stairs by what a ray from the face can reach, doors
# and windows by the wall their opening is in, and the other parts are outside. With shaping.split_interior each mesh
# that has both kinds of faces is cut in two: the outside faces stay in the object under its name, the inside faces go
# into <name>_Inside. Nothing changes when the job asks for none of the split, the outside only version and a far version. Fills
# ctx.state["zone_report"] with the counts.
def run(ctx):
    ctx.state["zone_report"] = None
    shaping = ctx.params.get("shaping") or {}
    if not wanted(ctx.params):
        return
    meshes = [o for o in ctx.state["meshes"] if takes_part(o)]
    tree = blocking_tree(meshes)
    cuts = []
    flags_of = {}
    for obj in sorted((o for o in meshes if o.get("plynth_kind") == "walls"), key=lambda o: o.name):
        flags_of[obj.name], _, found = classify_walls(obj)
        cuts += found
    pieces = [o for o in ctx.state.get("opening_pieces", []) if o.type == "MESH"]
    in_wall = doors_inside(meshes + pieces, cuts)
    inside_openings = {o.get("plynth_id") for o in meshes + pieces if in_wall.get(o.name) and o.get("plynth_id")}
    for obj in sorted((o for o in meshes if o.name not in flags_of), key=lambda o: o.name):
        kind = obj.get("plynth_kind")
        count = len(obj.data.polygons)
        if kind in rules.RAY_KINDS:
            flags_of[obj.name] = classify_by_rays(obj, tree, kind in rules.TWO_SIDED_KINDS)
        elif kind in rules.INSIDE_KINDS:
            flags_of[obj.name] = [1] * count
        else:
            inside = rules.part_inside(kind, in_wall.get(obj.name, False))
            flags_of[obj.name] = [1 if inside else 0] * count
    report = {"inside_faces": 0, "outside_faces": 0, "inside_triangles": 0, "outside_triangles": 0,
              "split_objects": 0, "inside_openings": sorted(inside_openings)}
    added = []
    split = bool(shaping.get("split_interior"))
    for obj in sorted(meshes, key=lambda o: o.name):
        flags = flags_of[obj.name]
        write_flags(obj, flags)
        report["inside_faces"] += sum(flags)
        report["outside_faces"] += len(flags) - sum(flags)
        report["inside_triangles"] += triangles_with(obj, flags, 1)
        report["outside_triangles"] += triangles_with(obj, flags, 0)
        zone = rules.object_zone(flags)
        if not split or not len(flags):
            continue
        if zone is not None:
            obj[rules.ZONE_PROPERTY] = zone
            continue
        twin = cut_inside(obj, flags, rules.inside_name(obj.name))
        if twin is None:
            continue
        obj[rules.ZONE_PROPERTY] = rules.OUTSIDE
        twin[rules.ZONE_PROPERTY] = rules.INSIDE
        write_flags(obj, [0] * len(obj.data.polygons))
        write_flags(twin, [1] * len(twin.data.polygons))
        added.append(twin)
        ctx.state["collision"] = ctx.state["collision"] + copy_collision(ctx, obj, twin)
        report["split_objects"] += 1
    ctx.state["meshes"] = ctx.state["meshes"] + added
    ctx.state["zone_report"] = report


EXPORT_STEPS.register("interior_split", Step(ORDER, "Telling the inside of the building from the outside", run))
