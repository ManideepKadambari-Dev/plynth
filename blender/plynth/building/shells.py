import math

import bmesh
import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

from . import report, shell_types
from .. import meshes, registry
from .shell_types import _frame
from ..registry import SHELL_TYPES

# The slots of a shell part, in the order its faces use them.
ROLES = ("outer", "inner", "edge", "frame", "glass")
OUTER, INNER, EDGE, FRAME, GLASS = range(5)
# How far a cutter reaches below the floor line when a door has no sill, so the cut goes clean through the rim.
BELOW = 0.1
# The gap between a window pane and its frame, and the thickness of a pane, in metres.
GAP = 0.01
PANE = 0.02
# The smallest cosine between a pane's ray and the shell's surface normal, the farthest a pane point may slide along its
# ray (metres) and the shortest a corner mitre may be as a share of the inset.
MIN_SLANT = 0.1
MAX_ALONG = 50.0
MITRE_LIMIT = 0.3
# Collision: about this many metres across each piece, at most this many sectors and bands.
CELL = 1.0
MAX_SECTORS = 48
MAX_BANDS = 16
MAX_HULL_POINTS = 60
SMOOTH_ANGLE = math.radians(35.0)
# A group of points thinner than this (the spread across its flattest direction, in metres) makes no hull.
MIN_SPREAD = 0.01


# Makes the object of a shell part: the closed solid of its type with each opening cut through it and framed, UVs in
# metres, and the material slots of the recipe. The collision hulls are kept in ctx.state["shell_hulls"] by object name.
def make_shell(ctx, part, collection):
    registry.discover(shell_types)
    recipe = part["shell"]
    kind = SHELL_TYPES.get(recipe["type"])
    if kind is None:
        raise ValueError("there is no shell type %s" % recipe["type"])
    solid = kind.build(recipe)
    bm = bmesh.new()
    try:
        verts = [bm.verts.new(p) for p in solid.verts]
        for indices, role in solid.faces:
            face = bm.faces.new([verts[i] for i in indices])
            face.material_index = {"outer": OUTER, "inner": INNER, "rim": EDGE}[role]
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        mesh = bpy.data.meshes.new(part["object"])
        bm.to_mesh(mesh)
    finally:
        bm.free()
    obj = bpy.data.objects.new(part["object"], mesh)
    obj["plynth_id"] = part["plynth_id"]
    obj["plynth_kind"] = part["plynth_kind"]
    collection.objects.link(obj)
    temporary = [bpy.data.materials.new("plynth_shell_%d" % i) for i in range(len(ROLES))]
    for material in temporary:
        mesh.materials.append(material)
    panes = []
    try:
        for opening in recipe["openings"]:
            panes += cut_opening(ctx, obj, recipe, opening, temporary[FRAME])
        finish(ctx, obj, recipe, kind, panes, temporary)
    except BaseException:
        remove_half_built(obj, mesh)
        raise
    finally:
        for material in temporary:
            if material.users == 0:
                bpy.data.materials.remove(material)
    ctx.state.setdefault("shell_hulls", {})[part["object"]] = collision_hulls(obj, recipe)
    return obj


# Takes a shell that failed part way out of the scene, so no half built object or mesh is left behind. A cut swaps the
# object's mesh for a new one and removes the first, so the mesh the object holds now is removed as well as the first
# one when it is still there. The temporary materials are removed by the caller once nothing uses them.
def remove_half_built(obj, mesh):
    held = [obj.data, mesh]
    bpy.data.objects.remove(obj)
    for item in held:
        try:
            if item.users == 0:
                bpy.data.meshes.remove(item)
        except ReferenceError:
            pass


# Returns the point of a place on an opening's own frame: lateral u, height v above the sill and w along the
# direction out of the shell's centre.
def placer(recipe, opening):
    cx, cy = recipe["centre"]
    dx, dy = opening["direction"]
    low = recipe["base"] + opening["sill"]

    def place(u, v, w):
        return (cx + dx * w - dy * u, cy + dy * w + dx * u, low + v)
    return place


# Returns the outline of an opening with its bottom edge pushed below the floor line when it has no sill, so the cut
# goes clean through the rim.
def cutter_outline(opening):
    ring = [tuple(p) for p in opening["outline"]]
    if opening["sill"] < 1e-3:
        ring = [(u, -BELOW if v < 1e-9 else v) for u, v in ring]
    return ring


# Cuts one opening: a prism through the shell with its sides in the frame slot, then returns the pane of a window as
# (opening, middle) so finish can add it.
def cut_opening(ctx, obj, recipe, opening, frame_material):
    place = placer(recipe, opening)
    reach = max(_frame.radius_at(recipe, k * _frame.TAU / 72) for k in range(72)) * 2.0 + 2.0
    pane = None
    if opening["kind"] == "window":
        pane = pane_middle(obj, recipe, opening)
    bm = bmesh.new()
    try:
        meshes.add_prism_uv(bm, cutter_outline(opening), [], 0.0, reach, place, FRAME)
        cutter_mesh = bpy.data.meshes.new("plynth_shell_cutter")
        bm.to_mesh(cutter_mesh)
        cutter_mesh.materials.append(frame_material)
        for polygon in cutter_mesh.polygons:
            polygon.material_index = 0
    finally:
        bm.free()
    cutter = bpy.data.objects.new("plynth_shell_cutter", cutter_mesh)
    bpy.context.scene.collection.objects.link(cutter)
    try:
        modifier = obj.modifiers.new("plynth_cut", "BOOLEAN")
        modifier.operation = "DIFFERENCE"
        modifier.solver = "EXACT"
        modifier.object = cutter
        try:
            modifier.material_mode = "TRANSFER"
        except (AttributeError, TypeError):
            pass
        meshes.apply_modifier(obj, modifier)
        if not meshes.heal_t_junctions(obj):
            report(ctx, "shell_not_closed", "warning", "The cut of opening %s left a gap in the shell." % opening["id"],
                   None, opening["id"])
    finally:
        bpy.data.objects.remove(cutter)
        bpy.data.meshes.remove(cutter_mesh)
    return [(opening, pane)] if pane is not None else []


# Returns the point in the middle of the shell's thickness at the middle of a window and the surface's normal there,
# found by shooting a ray in from outside through both surfaces, or None when the ray misses.
def pane_middle(obj, recipe, opening):
    place = placer(recipe, opening)
    reach = max(_frame.radius_at(recipe, k * _frame.TAU / 72) for k in range(72)) * 2.0 + 2.0
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    tree = BVHTree.FromBMesh(bm)
    bm.free()
    start = Vector(place(0.0, opening["height"] * 0.5, reach))
    heading = Vector(place(0.0, opening["height"] * 0.5, reach - 1.0)) - start
    hit, normal, _, _ = tree.ray_cast(start, heading)
    if hit is None:
        return None
    second, _, _, _ = tree.ray_cast(hit + heading * 1e-4, heading)
    if second is None:
        return None
    return (hit + second) * 0.5, normal


# Sets the final slots, the UVs, the panes and the smooth shading, and swaps the temporary materials for the recipe's.
def finish(ctx, obj, recipe, kind, panes, temporary):
    slots = recipe["slots"]
    names = [slots.get(role) or slots["edge"] for role in ROLES]
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    try:
        classify(bm, recipe)
        for opening, pane in panes:
            if pane is not None:
                add_pane(bm, recipe, opening, pane)
        bm.normal_update()
        layer = meshes.uv_layer(bm)
        mapper = polar_mapper(recipe, kind) if kind.uv == "polar" else None
        for face in bm.faces:
            role = face.material_index
            if role in (OUTER, INNER):
                if mapper is not None:
                    mapper(face, layer, role == INNER)
                else:
                    facet_uv(face, layer, role == INNER)
            else:
                meshes.project_face(face, layer)
        if kind.uv == "polar":
            soften(bm)
        used = []
        for face in bm.faces:
            name = names[face.material_index]
            if name not in used:
                used.append(name)
            face.material_index = used.index(name)
        obj.data.materials.clear()
        meshes.add_slots(obj, used)
        bm.to_mesh(obj.data)
    finally:
        bm.free()
    obj.data.update()


# Shades the two big surfaces smooth, keeping the edges where faces meet at more than SMOOTH_ANGLE sharp, so the rim, the
# reveals and the panes keep their corners.
def soften(bm):
    for face in bm.faces:
        face.smooth = face.material_index in (OUTER, INNER)
    for edge in bm.edges:
        linked = edge.link_faces
        edge.smooth = (len(linked) == 2 and all(f.material_index in (OUTER, INNER) for f in linked)
                       and linked[0].normal.angle(linked[1].normal, math.pi) < SMOOTH_ANGLE)


# Gives every face its role by where it is, because the cut does not keep the material of a face: the flat bottom is the
# rim, a face with every point on the outline of an opening is that opening's frame, and of the rest the faces that
# look away from the hollow inside are the outer surface and the others the inner surface.
def classify(bm, recipe):
    bm.normal_update()
    cx, cy = recipe["centre"]
    base = recipe["base"]
    inside = Vector((cx, cy, base + 0.05))
    openings = [(opening, opening_frame(recipe, opening)) for opening in recipe["openings"]]
    for face in bm.faces:
        centre = face.calc_center_median()
        if face.normal.z < -0.99 and all(abs(v.co.z - base) < 1e-4 for v in face.verts):
            face.material_index = EDGE
        elif any(all(on_outline(frame, v.co) for v in face.verts) for _, frame in openings):
            face.material_index = FRAME
        elif face.normal.dot(centre - inside) > 0.0:
            face.material_index = OUTER
        else:
            face.material_index = INNER


# Returns (origin, direction, lateral, outline) of an opening: what on_outline needs to put a point on its (u, v) frame.
def opening_frame(recipe, opening):
    place = placer(recipe, opening)
    origin = Vector(place(0.0, 0.0, 0.0))
    direction = Vector(place(0.0, 0.0, 1.0)) - origin
    lateral = Vector(place(1.0, 0.0, 0.0)) - origin
    return origin, direction, lateral, cutter_outline(opening)


# Says whether a point lies on the outline of an opening seen along the opening's direction.
def on_outline(frame, point):
    origin, direction, lateral, ring = frame
    offset = point - origin
    if offset.dot(direction) < -1e-6:
        return False
    u, v = offset.dot(lateral), offset.z
    for i, a in enumerate(ring):
        b = ring[(i + 1) % len(ring)]
        ex, ey = b[0] - a[0], b[1] - a[1]
        length = ex * ex + ey * ey
        t = 0.0 if length < 1e-12 else max(0.0, min(1.0, ((u - a[0]) * ex + (v - a[1]) * ey) / length))
        if math.hypot(u - (a[0] + t * ex), v - (a[1] + t * ey)) < 2e-4:
            return True
    return False


# Returns a ring moved inward by the same distance on every edge (corners are mitred, with the mitre kept short), so a
# pane keeps an even gap to its frame whatever the shape. A ring too small to inset is returned unchanged.
def inset_ring(ring, distance):
    count = len(ring)
    if count < 3:
        return list(ring)
    area = sum(ring[i][0] * ring[(i + 1) % count][1] - ring[(i + 1) % count][0] * ring[i][1] for i in range(count))
    side = 1.0 if area > 0.0 else -1.0
    normals = []
    for i in range(count):
        a, b = ring[i], ring[(i + 1) % count]
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        if length < 1e-9:
            normals.append(None)
            continue
        normals.append((-(b[1] - a[1]) / length * side, (b[0] - a[0]) / length * side))
    result = []
    for i in range(count):
        before = next((normals[(i - k) % count] for k in range(1, count + 1) if normals[(i - k) % count]), None)
        after = next((normals[(i + k - 1) % count] for k in range(1, count + 1) if normals[(i + k - 1) % count]), None)
        if before is None or after is None:
            return list(ring)
        mx, my = before[0] + after[0], before[1] + after[1]
        length = math.hypot(mx, my)
        if length < 1e-9:
            result.append(ring[i])
            continue
        mx, my = mx / length, my / length
        cosine = max(MITRE_LIMIT, mx * after[0] + my * after[1])
        result.append((ring[i][0] + mx * distance / cosine, ring[i][1] + my * distance / cosine))
    for i in range(count):
        j = (i + 1) % count
        before = (ring[j][0] - ring[i][0]) * (result[j][0] - result[i][0]) + (ring[j][1] - ring[i][1]) * (
            result[j][1] - result[i][1])
        if before <= 0.0:
            return list(ring)
    return result


# Adds the glass of a window: a thin slab the shape of the opening, a little smaller, lying in the surface at the middle
# of the shell's thickness (the opening's outline carried along its direction onto that plane).
def add_pane(bm, recipe, opening, pane):
    middle, normal = pane
    place = placer(recipe, opening)
    origin = Vector(place(0.0, 0.0, 0.0))
    direction = Vector(place(0.0, 0.0, 1.0)) - origin
    normal = normal.normalized()
    if normal.dot(direction) < 0.0:
        normal = -normal
    ring = inset_ring([tuple(p) for p in opening["outline"]], GAP)
    points = []
    for u, v in ring:
        start = Vector(place(u, v, 0.0))
        slant = direction.dot(normal)
        if abs(slant) < MIN_SLANT:
            slant = math.copysign(MIN_SLANT, slant if slant != 0.0 else 1.0)
        along = (middle - start).dot(normal) / slant
        along = max(-MAX_ALONG, min(MAX_ALONG, along))
        points.append(start + direction * along)
    front = [bm.verts.new(p + normal * (PANE * 0.5)) for p in points]
    back = [bm.verts.new(p - normal * (PANE * 0.5)) for p in points]
    faces = []
    for a, b, c in meshes.triangulate(ring, []):
        faces.append(bm.faces.new((front[a], front[b], front[c])))
        faces.append(bm.faces.new((back[a], back[c], back[b])))
    for i in range(len(ring)):
        j = (i + 1) % len(ring)
        faces.append(bm.faces.new((back[i], back[j], front[j], front[i])))
    bmesh.ops.recalc_face_normals(bm, faces=faces)
    layer = meshes.uv_layer(bm)
    for face in faces:
        face.material_index = GLASS
        meshes.project_face(face, layer)


# Returns a function that sets the UVs of a face of the two big surfaces, in metres: u round the centre at the true
# distance from it (one radius for the whole face, so a face is not sheared), v the way up the surface from the foot,
# found from the nearest point of the profile so the steep foot of a dome gets its true height too. The inner surface
# is turned round so a texture is not mirrored when seen from inside.
def polar_mapper(recipe, kind):
    cx, cy = recipe["centre"]
    base = recipe["base"]
    mean = _frame.mean_radius(recipe)
    locate = _frame.length_locator(kind.profile, mean, recipe["rise"])
    heights = {}

    def way_up(vert, rho, r):
        key = vert
        if key not in heights:
            x = min(1.0, r / rho) * mean if rho > 1e-9 else 0.0
            heights[key] = locate(x, vert.co.z - base)
        return heights[key]

    def mapper(face, layer, inside):
        centre = face.calc_center_median()
        look = math.atan2(centre.y - cy, centre.x - cx)
        across = max(sum(math.hypot(l.vert.co.x - cx, l.vert.co.y - cy) for l in face.loops) / len(face.loops), 1e-3)
        for loop in face.loops:
            co = loop.vert.co
            dx, dy = co.x - cx, co.y - cy
            r = math.hypot(dx, dy)
            theta = math.atan2(dy, dx)
            theta += _frame.TAU * round((look - theta) / _frame.TAU)
            rho = _frame.radius_at(recipe, theta)
            u = theta * across
            loop[layer].uv = (-u if inside else u, way_up(loop.vert, rho, r))
    return mapper


# Gives a flat face UVs in metres on its own plane, with v up the slope.
def facet_uv(face, layer, inside):
    normal = face.normal
    up = Vector((0.0, 0.0, 1.0))
    across = up.cross(normal)
    if across.length < 1e-6:
        across = Vector((1.0, 0.0, 0.0))
    across.normalize()
    slope = normal.cross(across)
    for loop in face.loops:
        co = loop.vert.co
        u = co.dot(across)
        loop[layer].uv = (-u if inside else u, co.dot(slope))


# Returns convex hulls (lists of points) that stand for the collision of the shell: the faces are grouped by sector,
# height band and side of each opening, and each group gives the hull of its points. A group never reaches across an
# opening, so a doorway stays open.
def collision_hulls(obj, recipe):
    cx, cy = recipe["centre"]
    sectors = max(8, min(MAX_SECTORS, int(round(_frame.TAU * _frame.mean_radius(recipe) / CELL))))
    bands = max(2, min(MAX_BANDS, int(round(recipe["rise"] / CELL))))
    groups = {}
    mesh = obj.data
    for polygon in mesh.polygons:
        centre = polygon.center
        theta = math.atan2(centre.y - cy, centre.x - cx) % _frame.TAU
        sector = min(sectors - 1, int(theta / _frame.TAU * sectors))
        band = min(bands - 1, max(0, int((centre.z - recipe["base"]) / recipe["rise"] * bands)))
        key = [sector, band]
        for opening in recipe["openings"]:
            key.append(side_of(recipe, opening, centre))
        groups.setdefault(tuple(key), set()).update(polygon.vertices)
    hulls = []
    for _, indices in sorted(groups.items()):
        points = [tuple(round(c, 5) for c in mesh.vertices[i].co) for i in sorted(indices)]
        if len(points) < 4 or not has_volume(points):
            continue
        hulls.append([list(p) for p in thin_out(points)])
    return hulls


# Says whether a point set is thick in all three directions, so a hull can be made of it.
def has_volume(points):
    cloud = np.array(points, dtype=float)
    centred = cloud - cloud.mean(axis=0)
    spread = np.linalg.svd(centred, compute_uv=False)
    return bool(spread[2] / math.sqrt(len(cloud)) > MIN_SPREAD)


# Returns which side of an opening a point lies on: 0 away from it, 1 left, 2 right, 3 above, 4 below.
def side_of(recipe, opening, point):
    dx, dy = opening["direction"]
    ox, oy = point.x - recipe["centre"][0], point.y - recipe["centre"][1]
    along = ox * dx + oy * dy
    if along <= 0.0:
        return 0
    lateral = -ox * dy + oy * dx
    half = opening["width"] * 0.5
    if lateral < -half:
        return 1
    if lateral > half:
        return 2
    if point.z - recipe["base"] > opening["sill"] + opening["height"]:
        return 3
    return 4


# Keeps at most MAX_HULL_POINTS points, the ones farthest along a fixed set of directions.
def thin_out(points):
    if len(points) <= MAX_HULL_POINTS:
        return points
    keep = set()
    steps = 8
    for a in range(steps):
        for b in range(1, steps):
            phi = math.pi * b / steps
            theta = _frame.TAU * a / steps
            d = (math.sin(phi) * math.cos(theta), math.sin(phi) * math.sin(theta), math.cos(phi))
            keep.add(max(range(len(points)), key=lambda i: sum(points[i][m] * d[m] for m in range(3))))
    return [points[i] for i in sorted(keep)]
