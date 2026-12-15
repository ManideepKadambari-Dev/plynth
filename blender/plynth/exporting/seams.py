import math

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
# values of the new points are shared out along the edge by Blender. Each face that got a point is then cut into
# triangles chosen for their shape, and the slivers left are unfolded into the flat faces beside them
# (clean_faces.triangulate_fair and unfold_slivers): left whole, a face with three points in a line is cut by the
# engine into triangles with no area or into slivers. Returns how many points were added.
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
                current = fresh
                added += 1
        if added:
            bm.faces.index_update()
            faces = sorted((face for face in touched if face.is_valid and len(face.verts) > 3), key=lambda f: f.index)
            bm.normal_update()
            clean_faces.triangulate_fair(bm, faces)
            bm.normal_update()
            clean_faces.unfold_slivers(bm)
            bm.to_mesh(mesh)
            mesh.update()
        return added
    finally:
        bm.free()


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
