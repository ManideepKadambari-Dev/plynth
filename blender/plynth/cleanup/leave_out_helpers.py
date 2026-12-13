import bpy
import numpy as np

from . import Step, keep_collision
from .. import scene
from ..building import collision
from ..importers import helper_names
from ..quality import collision as quality_collision
from ..registry import CLEANUP_STEPS

ORDER = 12
SHOWN = 6
# How far a shape the author drew as convex may dent inward and still be used, as a share of its longest side.
CONVEX_SLACK = 0.01


# Returns the names as a short list for a message: the first few, then how many more.
def listed(names):
    if len(names) <= SHOWN:
        return ", ".join(names)
    return "%s and %d more" % (", ".join(names[:SHOWN]), len(names) - SHOWN)


# Returns the corner points of a mesh object where they are in the scene.
def world_points(obj):
    points = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
    obj.data.vertices.foreach_get("co", points)
    matrix = np.array(obj.matrix_world, dtype=np.float64)
    return points.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3]


# Says whether a collision shape can stand as the asset's own collision: one with volume, and a shape the author
# drew as a convex mesh must be closed and convex (a box, sphere or capsule is taken by its outline alone).
def is_usable(obj):
    if not helper_names.is_solid_shape(obj.name) or len(obj.data.vertices) < 4:
        return False
    if not helper_names.is_drawn_convex(obj.name):
        return True
    scale = max(max(abs(part) for part in obj.matrix_world.to_scale()), 1e-9)
    slack = max(max(obj.dimensions), 1e-6) * CONVEX_SLACK / scale
    return quality_collision.is_closed(obj.data) and quality_collision.is_convex(obj.data, slack)


# Returns the closed convex hull of each collision shape, in the form the hull cache keeps, or an empty list when
# any of them cannot be used: the collision of a model is then made by Plynth as a whole, never half of each.
def hulls_of(shapes):
    found = []
    for obj in shapes:
        mesh = collision.make_hull_mesh("plynth_shape", world_points(obj)) if is_usable(obj) else None
        if mesh is None:
            return []
        found.append(collision.stored_from_mesh(mesh))
        bpy.data.meshes.remove(mesh)
    return found


# Returns the collision an earlier cleanup kept in the asset's own blend file, which is read again when an asset
# is cleaned from its asset.blend, or an empty list.
def kept_before(ctx):
    source = ctx.params["source"]
    name = keep_collision.collection_name(ctx.params["asset_id"])
    if source.get("format") != "blend":
        return []
    try:
        with bpy.data.libraries.load(source["file"], link=False) as (found, target):
            if name not in found.collections:
                return []
            target.collections = [name]
    except Exception:
        return []
    holder = target.collections[0]
    shapes = [obj for obj in sorted(holder.objects, key=lambda o: o.name) if obj.type == "MESH"]
    stored = []
    # Only meshes named as keep_collision names them count, so a collection a user gave the same name is not taken.
    for obj in shapes if all(obj.name.startswith(name + "_") for obj in shapes) else []:
        mesh = obj.data
        mesh.transform(obj.matrix_world)
        stored.append(collision.stored_from_mesh(mesh))
    for obj in list(holder.objects):
        mesh = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        if mesh is not None and mesh.users == 0:
            bpy.data.meshes.remove(mesh)
    bpy.data.collections.remove(holder)
    return stored


# Takes the helpers a model file made for a game engine carries out of the model: its lower levels of detail,
# which would lie on top of the finest one and which Plynth makes itself for every export, and its collision
# shapes, which would show as solid blocks. Convex collision shapes are kept as the asset's own collision
# (keep_collision puts them into asset.blend); shapes that cannot be used are left out and Plynth makes the
# collision. An object that hangs from a removed one keeps its place. A removed_objects warning says what was
# left out and what was kept.
def run(ctx):
    meshes = {obj.name: obj for obj in scene.mesh_objects(scene.scene_objects())}
    lods, collisions = helper_names.helpers(meshes)
    before = kept_before(ctx)
    if before:
        ctx.state[keep_collision.STATE] = before
    if not lods and not collisions:
        return
    bpy.context.view_layer.update()
    kept = hulls_of([meshes[name] for name in collisions])
    if kept:
        ctx.state[keep_collision.STATE] = kept
    gone = {meshes[name] for name in lods + collisions}
    places = [(obj, obj.matrix_world.copy()) for obj in scene.scene_objects()
              if obj.parent in gone and obj not in gone]
    for obj, world in places:
        obj.parent = None
        obj.matrix_world = world
    for obj in gone:
        bpy.data.objects.remove(obj, do_unlink=True)
    bpy.context.view_layer.update()
    parts = []
    if lods:
        parts.append("%d lower level%s of detail (%s)" % (len(lods), "" if len(lods) == 1 else "s", listed(lods)))
    shapes = "%d collision shape%s (%s)" % (len(collisions), "" if len(collisions) == 1 else "s", listed(collisions))
    if collisions and not kept:
        parts.append(shapes)
    sentences = []
    if parts:
        sentences.append("Left out %s: Plynth makes its own for every export." % " and ".join(parts))
    if kept:
        sentences.append("Kept %s as the asset's own collision, used in place of the one Plynth makes." % shapes)
    ctx.warn("removed_objects", " ".join(sentences))


CLEANUP_STEPS.register("leave_out_helpers", Step(ORDER, "Leaving out engine helpers", run))
