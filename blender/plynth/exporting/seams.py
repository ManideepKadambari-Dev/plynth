import math
from collections import deque

import bmesh
from mathutils.kdtree import KDTree

from . import Step
from .prepare import world_matrix
from ..building import clean_faces
from ..registry import EXPORT_STEPS

ORDER = 23.8
KINDS = ("walls", "slab", "floor", "ceiling", "roof", "stair")
# A point this near another part's point is moved onto it, and one this near an edge splits the edge.
TOLERANCE = 1e-5
# How far along an edge one search reaches, in metres, so a long edge asks for the points near it piece by piece.
REACH = 0.5
ENDS = 1e-6
# Points of a joined mesh nearer than this are one point; the seams step has already made meeting points the same.
WELD = 1e-6
# Two faces whose normals differ by less than this, with every corner within PLANE_DISTANCE (metres) of one plane,
# are one flat surface whose shared edge may be turned. Far below any bend Plynth builds.
FLAT_ANGLE = math.radians(0.02)
PLANE_DISTANCE = 1e-6
# How far a texture place may lie from where the triangle beside it puts it for the two to count as one continuous
# texture. UVs are in metres, so this is a hundredth of a millimetre.
UV_TOLERANCE = 1e-5
# An edge is turned only when the smallest angle of its two triangles grows by more than this (radians), so a turn
# never undoes another and the search ends.
ANGLE_GAIN = 1e-7


# Returns the shell objects the seams are closed between: walls, slabs, floors, ceilings, roofs and stairs that Plynth
# built (never a catalog asset) and whose mesh no other object shares, in name order.
def shell_objects(ctx):
    found = [o for o in ctx.state["meshes"] if o.type == "MESH" and o.get("plynth_kind") in KINDS
             and not o.get("plynth_asset") and o.data.users == 1 and len(o.data.polygons)]
    return sorted(found, key=lambda o: o.name)


# Returns every point of the objects in world space as a list of (object number, vertex index, position), with a
# KD tree over them that answers with the place in that list.
def point_tree(objects):
    points = []
    for number, obj in enumerate(objects):
        matrix = world_matrix(obj)
        for vert in obj.data.vertices:
            points.append((number, vert.index, matrix @ vert.co))
    tree = KDTree(len(points))
    for place, (_, _, co) in enumerate(points):
        tree.insert(co, place)
    tree.balance()
    return points, tree


# Moves every point that lies within TOLERANCE of a point of an object earlier in the list onto that point, so two
# parts that meet share their corners to the last bit and no hairline opens between them. Returns how many moved.
def snap_points(objects):
    points, tree = point_tree(objects)
    moved = 0
    for number, obj in enumerate(objects):
        if number == 0:
            continue
        matrix = world_matrix(obj)
        inverse = matrix.inverted_safe()
        mesh = obj.data
        changed = False
        for vert in mesh.vertices:
            best = None
            for co, place, distance in tree.find_range(matrix @ vert.co, TOLERANCE):
                owner = points[place][0]
                if owner < number and (best is None or (owner, distance) < best[0]):
                    best = ((owner, distance), co)
            if best is not None and best[0][1] > 0.0:
                vert.co = inverse @ best[1]
                changed = True
                moved += 1
        if changed:
            mesh.update()
    return moved


# Returns, for one edge given by its world end points, the points of the other parts and of its own object that lie on
# it within TOLERANCE, strictly between its ends, as (fraction along the edge, world position) in order along it.
# skip holds the places of the edge's own two points.
def points_on_edge(tree, start, end, skip):
    direction = end - start
    length = direction.length
    if length < 1e-9:
        return []
    found = {}
    steps = max(1, int(math.ceil(length / REACH)))
    for step in range(steps):
        middle = start + direction * ((step + 0.5) / steps)
        for co, place, _ in tree.find_range(middle, length / steps / 2.0 + TOLERANCE):
            if place in skip or place in found:
                continue
            t = (co - start).dot(direction) / (length * length)
            if t <= ENDS or t >= 1.0 - ENDS:
                continue
            if (start + direction * t - co).length > TOLERANCE:
                continue
            if (co - start).length <= TOLERANCE or (co - end).length <= TOLERANCE:
                continue
            found[place] = (t, co.copy())
    return sorted(found.values(), key=lambda pair: pair[0])


# Splits every edge of one object at the points of the shell that lie on it, each new point placed exactly on the point
# it meets, so the faces on both sides of a T junction share it and no crack can open there. UVs and other corner
# values of the new points are shared out along the edge by Blender. Left whole, a face with three points in a line
# is cut by the engine into triangles with no area or into slivers, so the flat surface around each face that got a
# point is cut into triangles chosen for their shape (clean_faces.triangulate_fair) and its edges are turned to make
# the thinnest triangles fatter (turn_edges). Returns how many points were added.
def split_object(obj, number, points, tree):
    mesh = obj.data
    matrix = world_matrix(obj)
    inverse = matrix.inverted_safe()
    places = {(owner, index): place for place, (owner, index, _) in enumerate(points) if owner == number}
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bm.verts.index_update()
        plans = []
        for edge in bm.edges:
            a, b = edge.verts
            if a.index >= len(mesh.vertices) or b.index >= len(mesh.vertices):
                continue
            skip = {places.get((number, a.index)), places.get((number, b.index))}
            hits = points_on_edge(tree, matrix @ a.co, matrix @ b.co, skip)
            if hits:
                plans.append((a, b, hits))
        added = 0
        touched = set()
        made = []
        for start, end, hits in plans:
            current = start
            for _, co in hits:
                edge = bm.edges.get((current, end))
                if edge is None:
                    break
                local = inverse @ co
                span = end.co - current.co
                fraction = (local - current.co).dot(span) / max(span.length_squared, 1e-18)
                if fraction <= ENDS or fraction >= 1.0 - ENDS:
                    continue
                _, fresh = bmesh.utils.edge_split(edge, current, fraction)
                fresh.co = local
                touched.update(fresh.link_faces)
                made.append(fresh)
                current = fresh
                added += 1
        if added:
            if len(made) > 1:
                # Two edges of one object that lie on each other get the same point twice: one point is kept.
                bmesh.ops.remove_doubles(bm, verts=made, dist=WELD)
            bm.normal_update()
            bm.faces.index_update()
            region = flat_region(bm, [face for face in touched if face.is_valid])
            cut = clean_faces.triangulate_fair(bm, [face for face in region if face.is_valid and len(face.verts) > 3])
            bm.normal_update()
            bm.faces.index_update()
            turn_edges(bm, flat_region(bm, [face for face in region if face.is_valid] + cut))
            bm.to_mesh(mesh)
            mesh.update()
        return added
    finally:
        bm.free()


# Returns the normal of the first of the faces that has an area, or None. A triangle with no area has no normal of
# its own and takes the one of the face beside it.
def plane_normal(*faces):
    return next((face.normal for face in faces if face.normal.length > 0.0), None)


# Says whether two faces are one flat surface with the same material, shading and face values.
def same_surface(face, other, layers):
    if face.material_index != other.material_index or face.smooth != other.smooth:
        return False
    if any(face[layer] != other[layer] for layer in layers):
        return False
    if face.normal.length > 0.0 and other.normal.length > 0.0 and face.normal.angle(other.normal) > FLAT_ANGLE:
        return False
    normal = plane_normal(face, other)
    if normal is None:
        return False
    origin = face.verts[0].co
    return all(abs((vert.co - origin).dot(normal)) <= PLANE_DISTANCE for vert in list(face.verts) + list(other.verts))


# Returns the faces reachable from the given ones across edges that are no UV seam and lie between faces of one flat
# surface (same_surface), in index order. These are the faces whose triangles may be laid out anew.
def flat_region(bm, faces):
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    for face in bm.faces:
        face.tag = False
    queue = deque(sorted(faces, key=lambda face: face.index))
    for face in queue:
        face.tag = True
    found = []
    while queue:
        face = queue.popleft()
        found.append(face)
        for edge in face.edges:
            if edge.seam or len(edge.link_faces) != 2:
                continue
            for other in edge.link_faces:
                if not other.tag and same_surface(face, other, layers):
                    other.tag = True
                    queue.append(other)
    return sorted(found, key=lambda face: face.index)


# The smallest corner angle of a triangle, in radians: zero for one with no area.
def smallest_angle(a, b, c):
    angles = []
    for p, q, r in ((a, b, c), (b, c, a), (c, a, b)):
        u, v = q - p, r - p
        if u.length == 0.0 or v.length == 0.0:
            return 0.0
        angles.append(u.angle(v))
    return min(angles)


# Says whether the texture places of the corners on both sides of the edge between two flat triangles agree, so
# turning the edge leaves the texture as it was: tried with the mapping of either triangle.
def same_mapping(edge, face, other, uv_layers):
    return carried_mapping(edge, face, other, uv_layers) or carried_mapping(edge, other, face, uv_layers)


# Says whether the mapping of face, carried on across edge, gives every corner of other its own texture place, the
# ends of the edge included. False when face has no area to carry a mapping.
def carried_mapping(edge, face, other, uv_layers):
    p, q = edge.verts
    tip = next(loop for loop in face.loops if loop.vert not in edge.verts)
    far = next(loop for loop in other.loops if loop.vert not in edge.verts)
    mine = {loop.vert: loop for loop in face.loops}
    theirs = {loop.vert: loop for loop in other.loops}
    side, across = q.co - p.co, tip.vert.co - p.co
    target = far.vert.co - p.co
    uu, uv, vv = side.dot(side), side.dot(across), across.dot(across)
    det = uu * vv - uv * uv
    if det <= 0.0:
        return False
    tu, tv = target.dot(side), target.dot(across)
    s = (tu * vv - tv * uv) / det
    t = (tv * uu - tu * uv) / det
    for layer in uv_layers:
        for vert in (p, q):
            if (mine[vert][layer].uv - theirs[vert][layer].uv).length > UV_TOLERANCE:
                return False
        base = mine[p][layer].uv
        guess = base + (mine[q][layer].uv - base) * s + (tip[layer].uv - base) * t
        if (guess - far[layer].uv).length > UV_TOLERANCE * (1.0 + guess.length):
            return False
    return True


# Turns the shared edges of the triangles in the region to the other diagonal of their two triangles wherever that
# makes the smaller corner angle of the pair larger (the Delaunay rule), so thin triangles left next to a new point
# become fatter ones. Only edges between triangles of one flat surface with the same texture mapping on both sides are
# turned, so no point moves and the look stays the same. Returns how many edges were turned.
def turn_edges(bm, region):
    layers = list(bm.faces.layers.int.values()) + list(bm.faces.layers.float.values())
    uv_layers = list(bm.loops.layers.uv.values())
    inside = set(face for face in region if face.is_valid and len(face.verts) == 3)
    queue = deque()
    waiting = set()
    for face in sorted(inside, key=lambda face: face.index):
        for edge in face.edges:
            if edge not in waiting:
                waiting.add(edge)
                queue.append(edge)
    turned = 0
    budget = 50 * len(queue) + 100
    while queue and budget > 0:
        budget -= 1
        edge = queue.popleft()
        waiting.discard(edge)
        if not edge.is_valid or edge.seam or len(edge.link_faces) != 2:
            continue
        face, other = edge.link_faces
        if face not in inside or other not in inside or not same_surface(face, other, layers):
            continue
        p, q = (vert.co for vert in edge.verts)
        tip = next(vert.co for vert in face.verts if vert not in edge.verts)
        far = next(vert.co for vert in other.verts if vert not in edge.verts)
        if not clean_faces.crosses_inside(p, q, tip, far, plane_normal(face, other)):
            continue
        before = min(smallest_angle(p, q, tip), smallest_angle(p, q, far))
        after = min(smallest_angle(tip, far, p), smallest_angle(tip, far, q))
        if after <= before + ANGLE_GAIN or not same_mapping(edge, face, other, uv_layers):
            continue
        smooth = edge.smooth
        new = bmesh.utils.edge_rotate(edge, False)
        if new is None:
            continue
        new.smooth = smooth
        turned += 1
        inside.discard(face)
        inside.discard(other)
        for made in new.link_faces:
            inside.add(made)
            made.normal_update()
            for side in made.edges:
                if side is not new and side not in waiting:
                    waiting.add(side)
                    queue.append(side)
    return turned

# Welds the points where the parts of a joined mesh meet: the open edges of the parts that lie on each other become
# one edge, so the mesh is closed across walls, slabs, floors and ceilings and Nanite and the lighting see no seam. Each
# edge welded this way is kept sharp, so the shading on both sides stays as it was, custom normals included. Returns
# how many points were welded away.
def weld_joined(obj):
    mesh = obj.data
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        faces = len(bm.faces)
        was_open = bm.edges.layers.int.new("plynth_was_open")
        edges = [edge for edge in bm.edges if len(edge.link_faces) == 1]
        for edge in edges:
            edge[was_open] = 1
        # In index order: a set of points has no fixed order, and the weld must give the same mesh every time.
        bm.verts.index_update()
        verts = sorted({vert for edge in edges for vert in edge.verts}, key=lambda vert: vert.index)
        before = len(bm.verts)
        if verts:
            bmesh.ops.remove_doubles(bm, verts=verts, dist=WELD)
        welded = before - len(bm.verts)
        if not welded or len(bm.faces) != faces:
            return 0
        for edge in bm.edges:
            if edge[was_open] and len(edge.link_faces) == 2:
                edge.smooth = False
        bm.edges.layers.int.remove(was_open)
        bm.to_mesh(mesh)
        mesh.update()
        return welded
    finally:
        bm.free()


# Closes the seams between the shell parts of the building before they are joined or written (issue 287): points
# that nearly meet are made to meet, and every edge that runs past a point of another part (a wall face that breaks at
# a window while the slab's band runs on corner to corner) is split there. One pass is enough: every new point sits on
# a point that was already there. Shape, faces, UVs and normals stay as they were. The count goes to
# ctx.state["seam_points"].
def run(ctx):
    ctx.state["seam_points"] = 0
    objects = shell_objects(ctx)
    if not objects:
        return
    snap_points(objects)
    points, tree = point_tree(objects)
    ctx.state["seam_points"] = sum(split_object(obj, number, points, tree) for number, obj in enumerate(objects))


EXPORT_STEPS.register("seams", Step(ORDER, "Closing the seams between walls and slabs", run))
