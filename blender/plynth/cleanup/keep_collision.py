import bpy
import numpy as np

from . import Step
from ..building import collision
from ..registry import CLEANUP_STEPS

ORDER = 98
STATE = "own_collision"
SUFFIX = "_collision"


# Returns the name of the collection that holds the collision an asset's own file brought.
def collection_name(asset_id):
    return asset_id + SUFFIX


# Moves the collision shapes kept from the model file by a matrix, as the model itself is moved.
def move(ctx, matrix):
    matrix = np.array(matrix, dtype=np.float64)
    for shape in ctx.state.get(STATE, []):
        points = np.array(shape["vertices"], dtype=np.float64)
        shape["vertices"] = (points @ matrix[:3, :3].T + matrix[:3, 3]).tolist()


# Puts the collision shapes kept from the model file into asset.blend as closed convex meshes, in a collection
# named <asset id>_collision that is in no scene: nothing measures, renders or places them as part of the model,
# and the build and the exports read them as the asset's own collision. Notes how many there are.
def run(ctx):
    shapes = ctx.state.get(STATE, [])
    asset_id = ctx.params["asset_id"]
    made = []
    for number, shape in enumerate(shapes, start=1):
        mesh = collision.mesh_from_stored("%s%s_%02d" % (asset_id, SUFFIX, number), shape)
        if mesh is not None:
            made.append(mesh)
    if len(made) != len(shapes):
        for mesh in made:
            bpy.data.meshes.remove(mesh)
        made = []
    ctx.state["collision_hulls"] = len(made)
    if not made:
        return
    holder = bpy.data.collections.new(collection_name(asset_id))
    holder.use_fake_user = True
    for mesh in made:
        obj = bpy.data.objects.new(mesh.name, mesh)
        obj.display_type = "WIRE"
        obj.hide_render = True
        holder.objects.link(obj)


CLEANUP_STEPS.register("keep_collision", Step(ORDER, "Keeping the model's collision", run))
