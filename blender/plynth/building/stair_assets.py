import bpy
import numpy as np
from mathutils import Euler, Matrix, Vector

from . import Step, count, report
from . import assets, collision
from ..registry import BUILD_STEPS

ORDER = 61
MINIMUM_POINTS = 4


# Builds every stair that comes from a catalog asset, after the assets step has appended the asset files. Each
# one is a real copy of the asset's objects without its hidden parts, with the library material of each listed
# slot on, joined into one mesh named like a stair Plynth builds itself, placed by its location, turn and scale.
# An asset that did not load is reported like one an item uses; a copy that fails gives stair_failed.
def run(ctx):
    loaded = ctx.state.get("asset_collections", {})
    for floor in ctx.params["floors"]:
        for stair in floor["stairs"]:
            asset = stair.get("asset")
            if not asset:
                continue
            collection = loaded.get(asset["id"])
            if collection is None:
                report(ctx, "asset_load_failed", "error", "The asset %s of stair %s could not be loaded." % (
                    asset["id"], stair["id"]), floor["id"], stair["id"])
                continue
            try:
                make_stair(ctx, floor, stair, asset, collection)
            except Exception as error:
                report(ctx, "stair_failed", "error", "Stair %s could not be built: %s" % (stair["id"], error),
                       floor["id"], stair["id"])


# Makes the object of one asset stair and its collision hull. A copy with no mesh left stops the stair.
def make_stair(ctx, floor, stair, asset, collection):
    name = "%s_%s_Stair" % (floor["id"], stair["id"])
    joined = assets.copy_asset(ctx, floor, asset["id"], collection, name, asset.get("hidden_parts", []),
                               asset.get("materials", []))
    if joined.type != "MESH":
        bpy.data.objects.remove(joined)
        raise ValueError("the asset %s has no mesh left to show" % asset["id"])
    joined.location = tuple(asset["location"])
    joined.rotation_euler = (0.0, 0.0, asset["rotation_z"])
    joined.scale = tuple(asset["scale"])
    joined["plynth_id"] = stair["id"]
    joined["plynth_kind"] = "stair"
    joined["plynth_asset"] = asset["id"]
    count(ctx, "stairs")
    if not listed_in_collision(floor, stair["id"]):
        make_hull(ctx, floor, stair, joined)


# Tells whether the job's collision for the floor already has an entry for this stair.
def listed_in_collision(floor, stair_id):
    return any(shape["target"]["kind"] == "stair" and shape["target"]["id"] == stair_id
               for shape in floor.get("collision", []))


# Makes the convex hull of the joined stair, in the stair's own space, placed where the stair is. A stair with
# too few points or a flat shape gets a warning and no hull.
def make_hull(ctx, floor, stair, obj):
    name = collision.collision_name(obj.name, 0)
    mesh = None
    if len(obj.data.vertices) >= MINIMUM_POINTS:
        corners = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
        obj.data.vertices.foreach_get("co", corners)
        mesh = collision.hull_points_mesh(name, corners.reshape(-1, 3))
    if mesh is None:
        report(ctx, "collision_failed", "warning", "The stair %s has no collision hull." % stair["id"],
               floor["id"], stair["id"])
        return
    hull = collision.add_object(name, mesh, collision.collision_collection(), obj.name, stair["id"])
    hull.matrix_world = Matrix.LocRotScale(Vector(obj.location), Euler(obj.rotation_euler), Vector(obj.scale))
    count(ctx, "collision")


BUILD_STEPS.register("stair_assets", Step(ORDER, "Placing stair assets", run))
