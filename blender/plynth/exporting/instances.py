import bpy
import numpy as np
from mathutils import Matrix, Vector

from . import COLLISION_KIND, Step, pascal, sanitize, unique_name
from . import shape_rules as rules
from . import split_meshes
from .groups import INSTANCE_HULL, INSTANCE_KIND, group_of
from .prepare import world_matrix
from .. import scene
from ..meshes import transform_mesh
from ..building import collision as build_collision
from ..registry import EXPORT_STEPS

ORDER = 15
COLLECTION = "Instances"
DEFAULT_SMALL_SIZE = 0.5
MIRROR = (-1.0, 1.0, 1.0, 1.0)


# Returns the shaping words of the job. A job without them gets the defaults: nothing is instanced.
def shaping_of(ctx):
    return ctx.params.get("shaping") or {}


# Returns every empty of the scene that places a collection, in name order.
def placing_empties():
    found = [o for o in scene.scene_objects()
             if o.type == "EMPTY" and o.instance_type == "COLLECTION" and o.instance_collection is not None]
    return sorted(found, key=lambda o: o.name)


# Returns the mesh objects of an asset collection in name order.
def asset_meshes(collection):
    return [o for o in sorted(collection.all_objects, key=lambda o: o.name) if o.type == "MESH"]


# Returns the matrix that takes a mesh of an asset collection to the asset's own frame: its place in the
# collection, moved so the collection's instance offset is the origin.
def asset_matrix(collection, source):
    return Matrix.Translation(-collection.instance_offset) @ world_matrix(source)


# Counts the triangles of the meshes of an asset.
def asset_triangles(meshes):
    total = 0
    for source in meshes:
        source.data.calc_loop_triangles()
        total += len(source.data.loop_triangles)
    return total


# Returns the size of an asset along its own axes, from the corners of its meshes' boxes, before any placement.
def asset_extent(collection, meshes):
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    for source in meshes:
        matrix = asset_matrix(collection, source)
        for corner in source.bound_box:
            point = matrix @ Vector(corner)
            for axis in range(3):
                low[axis] = min(low[axis], point[axis])
                high[axis] = max(high[axis], point[axis])
    if low[0] == float("inf"):
        return [0.0, 0.0, 0.0]
    return [high[axis] - low[axis] for axis in range(3)]


# Returns the plan id of a placing empty for the instances file: its id, or None for set dressing, whose id is
# the room it stands in.
def placement_id(empty, kind):
    if kind == "dressing":
        return None
    return empty.get("plynth_id") or None


# Returns the rows of the world matrix of an empty as lists of numbers.
def matrix_rows(empty):
    return [list(row) for row in empty.matrix_world]


# Describes every asset, generator item and real copy of an asset for the output: [{"name", "kind", "placed",
# "instanced", "small", "triangles"}], sorted by name. instanced names the assets that were taken out.
def list_items(ctx, empties, instanced):
    small_size = float((ctx.params.get("texture_budget") or {}).get("small_item_size", DEFAULT_SMALL_SIZE))
    by_asset = {}
    for empty in empties:
        asset = empty.get("plynth_asset") or empty.instance_collection.name
        by_asset.setdefault(asset, []).append(empty)
    found = []
    for asset, placed in sorted(by_asset.items()):
        collection = placed[0].instance_collection
        meshes = asset_meshes(collection)
        extent = asset_extent(collection, meshes)
        # Copies of one asset may be sized differently, so the largest of them decides.
        size = [max(abs(e.matrix_world.to_scale()[axis]) for e in placed) * side for axis, side in enumerate(extent)]
        found.append({"name": asset, "kind": "asset", "placed": len(placed), "instanced": asset in instanced,
                      "small": rules.is_small(size, small_size), "triangles": asset_triangles(meshes)})
    copies = {}
    for obj in scene.scene_objects():
        if obj.type != "MESH" or obj.get("plynth_kind") == COLLISION_KIND:
            continue
        if obj.get("plynth_generator"):
            obj.data.calc_loop_triangles()
            found.append({"name": obj.name, "kind": "generator", "placed": 1, "instanced": False,
                          "small": rules.is_small(list(obj.dimensions), small_size),
                          "triangles": len(obj.data.loop_triangles)})
        elif obj.get("plynth_asset"):
            copies.setdefault(obj["plynth_asset"], {}).setdefault(obj.get("plynth_id") or obj.name, []).append(obj)
    for asset, placements in sorted(copies.items()):
        objects = [o for parts in placements.values() for o in parts]
        first = next(iter(placements.values()))
        extent = scene.world_bounds(first)
        size = [extent[1][axis] - extent[0][axis] for axis in range(3)] if extent else []
        found.append({"name": asset, "kind": "asset", "placed": len(placements), "instanced": False,
                      "small": rules.is_small(size, small_size),
                      "triangles": scene.triangle_count(objects) // max(1, len(placements))})
    return sorted(found, key=lambda item: (item["name"], item["kind"]))


# Returns the Instances collection, linked under the scene and away from the building's collections, made on
# first use.
def instance_collection():
    found = bpy.data.collections.get(COLLECTION)
    if found is None:
        found = bpy.data.collections.new(COLLECTION)
        bpy.context.scene.collection.children.link(found)
    return found


# Makes one mesh object of an asset at the asset's own origin: every mesh of the collection moved there and joined.
# A mirrored one is the asset mirrored on its own X axis, with its faces turned back out. Returns None when
# the asset has no mesh.
def make_asset_mesh(collection, meshes, name, mirrored, target):
    flip = Matrix.Diagonal(MIRROR) if mirrored else Matrix.Identity(4)
    parts = []
    for source in meshes:
        data = source.data.copy()
        matrix = flip @ asset_matrix(collection, source)
        transform_mesh(data, matrix)
        part = bpy.data.objects.new(source.name, data)
        target.objects.link(part)
        parts.append(part)
    if not parts:
        return None
    joined = parts[0]
    if len(parts) > 1:
        with bpy.context.temp_override(active_object=joined, object=joined, selected_objects=parts,
                                       selected_editable_objects=parts):
            bpy.ops.object.join()
    joined.name = name
    joined.data.name = name
    return joined


# Makes the one convex hull of an instance mesh in its own frame, tagged as an instance hull so no group takes
# it. Returns the hull object, or None when the mesh has no solid hull.
def make_hull(obj, target):
    points = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
    obj.data.vertices.foreach_get("co", points)
    name = "%s_%s" % (obj.name, build_collision.COLLISION_WORD)
    mesh = build_collision.hull_points_mesh(name, points.reshape(-1, 3))
    if mesh is None:
        return None
    hull = bpy.data.objects.new(name, mesh)
    hull["plynth_kind"] = COLLISION_KIND
    hull["plynth_collision_for"] = obj.name
    hull[INSTANCE_HULL] = 1
    hull.display_type = "WIRE"
    hull.hide_render = True
    target.objects.link(hull)
    return hull


# Returns the collision meshes the build gave one placement from its asset's own model file, in number order.
def own_hulls(empty):
    found = [o for o in bpy.data.objects if o.get("plynth_kind") == COLLISION_KIND
             and o.get("plynth_collision_for") == empty.name and o.get(build_collision.OWN_HULL) and o.type == "MESH"]
    return sorted(found, key=lambda o: o.name)


# Gives an instance mesh the collision its asset's own model file brought: a copy of each hull of one placement,
# in the mesh's own frame and mirrored with it, tagged as instance hulls so no group takes them. Returns False
# when the placement has none.
def make_own_hulls(obj, sources, mirrored, target):
    flip = Matrix.Diagonal(MIRROR) if mirrored else Matrix.Identity(4)
    for number, source in enumerate(sources):
        name = "%s_%s_%02d" % (obj.name, build_collision.COLLISION_WORD, number)
        mesh = source.data.copy()
        mesh.name = name
        transform_mesh(mesh, flip)
        hull = bpy.data.objects.new(name, mesh)
        hull["plynth_kind"] = COLLISION_KIND
        hull["plynth_collision_for"] = obj.name
        hull[INSTANCE_HULL] = 1
        hull[build_collision.OWN_HULL] = 1
        hull.display_type = "WIRE"
        hull.hide_render = True
        target.objects.link(hull)
    return bool(sources)


# Takes the placing empties and the collision meshes made for them out of the scene, and the hull meshes nobody
# uses any more.
def remove_placements(empties):
    names = {empty.name for empty in empties}
    hulls = [o for o in bpy.data.objects if o.get("plynth_kind") == COLLISION_KIND
             and o.get("plynth_collision_for") in names]
    mesh_names = {o.data.name for o in hulls if o.data is not None}
    for obj in hulls + list(empties):
        bpy.data.objects.remove(obj, do_unlink=True)
    for mesh_name in mesh_names:
        mesh = bpy.data.meshes.get(mesh_name)
        if mesh is not None and mesh.users == 0:
            bpy.data.meshes.remove(mesh)


# Takes every asset placed two or more times out of the scene, with shaping.instances on: its meshes are joined
# once at the asset's own origin into a mesh of kind "instance" in the Instances collection, a placement that
# turns the asset inside out uses the mirrored mesh, and an item or set dressing mesh gets the collision its
# asset's own model file brought, or else one convex hull. The
# placing empties and their world collision go. An asset used once, or by an object no group takes, stays as it
# is. A stair is never taken. Fills ctx.state["instance_records"] (object, asset, kind, mirrored, placements) and ["item_output"].
def run(ctx):
    ctx.state["instance_records"] = []
    if shaping_of(ctx).get("parts_apart"):
        ctx.state.setdefault("item_output", [])
        return
    bpy.context.view_layer.update()
    groups = ctx.params["groups"]
    empties = placing_empties()
    usable = {}
    for empty in empties:
        if empty.get("plynth_kind") == "stair":
            continue
        kind = rules.instance_kind(empty.get("plynth_kind"))
        group = group_of(groups, empty.get("plynth_kind"), empty.get("plynth_id") or None)
        if kind is not None and group is not None:
            usable.setdefault((empty.instance_collection.name, kind), []).append((empty, group))
    taken_keys = rules.repeated({key: len(found) for key, found in usable.items()}) \
        if shaping_of(ctx).get("instances") else []
    instanced = {found[0][0].get("plynth_asset") or key[0] for key, found in usable.items() if key in taken_keys}
    ctx.state["item_output"] = list_items(ctx, empties, instanced)
    if not taken_keys:
        return
    target = instance_collection()
    taken = {o.name.lower() for o in bpy.data.objects}
    for key in taken_keys:
        make_instances(ctx, key, usable[key], target, taken)


# Makes the meshes of one repeated asset and their placements, and removes the empties. A mirrored placement
# gets the mirrored mesh. Adds one record for each mesh that has a placement.
def make_instances(ctx, key, found, target, taken):
    first = found[0][0]
    collection = first.instance_collection
    meshes = asset_meshes(collection)
    if not meshes:
        return
    kind = key[1]
    asset = first.get("plynth_asset") or collection.name
    base = pascal(asset) or sanitize(asset) or "Asset"
    records = {}
    for empty, group in found:
        rows = matrix_rows(empty)
        mirrored = rules.is_mirrored(rows)
        if mirrored not in records:
            name = unique_name(rules.mesh_name(base, mirrored), taken)
            obj = make_asset_mesh(collection, meshes, name, mirrored, target)
            if obj is None:
                return
            obj["plynth_kind"] = INSTANCE_KIND
            obj["plynth_asset"] = asset
            obj["plynth_instance_kind"] = kind
            obj["plynth_mirrored"] = 1 if mirrored else 0
            if rules.wants_hull(kind) and not make_own_hulls(obj, own_hulls(empty), mirrored, target):
                make_hull(obj, target)
            records[mirrored] = {"object": obj, "asset": asset, "kind": kind, "mirrored": mirrored,
                                 "placements": []}
        placed = rules.with_mirror_x(rows) if mirrored else rows
        records[mirrored]["placements"].append({"id": placement_id(empty, kind), "group": group,
                                                "matrix": rules.flatten(placed), "floor": split_meshes.floor_of(empty)})
    remove_placements([empty for empty, _ in found])
    ctx.state["instance_records"] += [records[mirrored] for mirrored in sorted(records)]


EXPORT_STEPS.register("instances", Step(ORDER, "Taking repeated assets out of the scene", run))
