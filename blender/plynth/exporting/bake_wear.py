import bmesh
import bpy
import numpy as np
from mathutils.bvhtree import BVHTree

from . import Step, share_repeats
from . import bake_wear_rules as rules
from ..registry import EXPORT_STEPS

ORDER = 54.5
SKIPPED_KINDS = ("instance", "kit", "light", "lod")


# Says whether an object gets a baked layer from its own surroundings: not a repeated placement that shares one mesh
# with others, a kit piece or an asset at its own origin, which would read the wrong neighbours.
def is_baked(obj):
    return obj.get("plynth_kind") not in SKIPPED_KINDS and share_repeats.SOURCE_PROPERTY not in obj


# Returns the BVH tree of every face of the baked objects that is not see-through, in the one space they all share, and
# nothing when there are no faces.
def scene_tree(objects, translucent):
    points = []
    polygons = []
    for obj in objects:
        mesh = obj.data
        base = len(points)
        coords = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
        mesh.vertices.foreach_get("co", coords)
        points.extend(map(tuple, coords.reshape(-1, 3)))
        names = [material.name if material is not None else None for material in mesh.materials]
        for polygon in mesh.polygons:
            slot = polygon.material_index
            if slot >= len(names) or names[slot] not in translucent:
                polygons.append([base + v for v in polygon.vertices])
    if not polygons:
        return None
    return BVHTree.FromPolygons(points, polygons, epsilon=0.0)


# Returns the nearest hit distance of a ray, or inf when there is none within the limit.
def cast(tree, origin, direction, limit):
    hit = tree.ray_cast(origin, direction, limit)
    return hit[3] if hit[0] is not None else np.inf


# Returns the area weighted vertex normals of a mesh as an array (vertex count, 3), unit length.
def vertex_normals(mesh):
    normals = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertex_normals.foreach_get("vector", normals)
    return normals.reshape(-1, 3)


# Returns the signed angle of the sharpest edge at each vertex of a mesh.
def edge_angles(mesh):
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bm.edges.ensure_lookup_table()
        pairs = np.zeros((len(bm.edges), 2), dtype=np.int64)
        angles = np.zeros(len(bm.edges), dtype=np.float64)
        for edge in bm.edges:
            pairs[edge.index] = (edge.verts[0].index, edge.verts[1].index)
            angles[edge.index] = edge.calc_face_angle_signed(0.0)
    finally:
        bm.free()
    return rules.sharpest_angles(pairs, angles, len(mesh.vertices))


# Writes the corner colour layer of a mesh from per vertex values (vertex count, 4), replacing an earlier one.
def write_layer(mesh, values):
    if rules.LAYER in mesh.color_attributes:
        mesh.color_attributes.remove(mesh.color_attributes[rules.LAYER])
    layer = mesh.color_attributes.new(rules.LAYER, "FLOAT_COLOR", "CORNER")
    corners = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", corners)
    layer.data.foreach_set("color", values[corners].reshape(-1).astype(np.float32))
    mesh.update()


# Returns the per vertex values of one object's mesh: occlusion from rays out of the surface, thickness from a ray into
# it, and the edge value from its sharpest edge. The counts of rays go into report.
def bake_object(obj, tree, report):
    mesh = obj.data
    normals = vertex_normals(mesh)
    points = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    count = len(points)
    values = np.ones((count, 4), dtype=np.float64)
    if tree is not None and count:
        around = rules.directions_around(normals, rules.RAYS)
        distances = np.full((count, rules.RAYS), np.inf)
        thick = np.full(count, np.inf)
        for index in range(count):
            origin = tuple(points[index] + normals[index] * rules.OFFSET)
            for ray in range(rules.RAYS):
                distances[index, ray] = cast(tree, origin, tuple(around[index, ray]), rules.AO_DISTANCE)
            inside = tuple(points[index] - normals[index] * rules.OFFSET)
            thick[index] = cast(tree, inside, tuple(-normals[index]), rules.THICKNESS_LIMIT)
        values[:, 0] = rules.occlusion(distances)
        values[:, 2] = rules.thickness(thick)
        report["rays"] += count * (rules.RAYS + 1)
    values[:, 1] = rules.edge_value(edge_angles(mesh))
    return values


# Bakes the wear layer (issue 161), with shaping.bake_wear on: every exported mesh that sits in the building gets a
# corner colour layer Plynth_Shape from its real shape. Red holds ambient occlusion (corners, under sills, behind frames),
# green the edge (convex edges that stick out above 0.5, concave corners below), blue the thickness, alpha 1. The engine
# material reads the one layer to put dirt in the real corners and wear on the real edges. A mesh the bake does not
# read (a repeated asset, a kit piece) gets the neutral layer, so a joined mesh never has a layer on only part of
# it. What was done is in ctx.state["wear_report"].
def run(ctx):
    if not (ctx.params.get("shaping") or {}).get("bake_wear"):
        return
    translucent = set((ctx.params.get("shaping") or {}).get("translucent_slots") or [])
    meshes = [obj for obj in ctx.state["meshes"] if obj.type == "MESH"]
    baked = [obj for obj in meshes if is_baked(obj)]
    report = {"layer": rules.LAYER, "objects": len(baked), "neutral": len(meshes) - len(baked), "vertices": 0,
              "rays": 0}
    ctx.state["wear_report"] = report
    tree = scene_tree(baked, translucent)
    for obj in sorted(baked, key=lambda o: o.name):
        write_layer(obj.data, bake_object(obj, tree, report))
        report["vertices"] += len(obj.data.vertices)
    for obj in meshes:
        if obj not in baked:
            write_layer(obj.data, np.tile(np.array(rules.NEUTRAL), (len(obj.data.vertices), 1)))


EXPORT_STEPS.register("bake_wear", Step(ORDER, "Baking occlusion, edge and thickness", run))
