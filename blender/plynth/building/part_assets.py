import bpy
from mathutils import Euler, Matrix, Vector

from . import Step, count, report
from . import assets, collision
from ..registry import BUILD_STEPS

ORDER = 62


# Places every catalog asset that replaces a Plynth part or one role of it (the floors' "part_assets" of the job,
# PartAssets.h in core). A copy with no look is an instance of the asset's collection, as an opening asset is; a
# copy with a look is a real copy without its hidden parts and with the library material on each listed slot, as
# an asset stair is. Each copy gets one convex hull for collision. Core leaves Plynth's own part out only for an
# asset it could use, so an asset that does not load here is reported once for each part and role.
def run(ctx):
    loaded = ctx.state.get("asset_collections", {})
    hulls = {}
    for floor in ctx.params["floors"]:
        reported = set()
        for entry in floor.get("part_assets", []):
            collection = loaded.get(entry["asset"])
            if collection is None:
                key = (entry["part"], entry["role"])
                if key not in reported:
                    reported.add(key)
                    report(ctx, "asset_load_failed", "error", "The asset %s of the %s of %s could not be loaded." % (
                        entry["asset"], entry["role"], entry["part"]), floor["id"], entry["part"])
                continue
            try:
                obj = place(ctx, floor, entry, collection)
            except Exception as error:
                report(ctx, "part_asset_failed", "error", "The asset %s of the %s of %s could not be placed: %s" % (
                    entry["asset"], entry["role"], entry["part"], error), floor["id"], entry["part"])
                continue
            make_hull(ctx, floor, entry, obj, collection, hulls)


# Says whether a copy has a look of its own: a library material on a slot, or a part left out.
def has_look(entry):
    return any(m.get("material") for m in entry.get("materials", [])) or bool(entry.get("hidden_parts"))


# Makes the object of one copy, placed by its location, tilt, turn and scale, and tags it with the part, its host's
# kind, its role and the asset. Returns the object.
def place(ctx, floor, entry, collection):
    if has_look(entry):
        obj = assets.copy_asset(ctx, floor, entry["asset"], collection, entry["object"], entry.get("hidden_parts", []),
                                entry.get("materials", []))
    else:
        obj = bpy.data.objects.new(entry["object"], None)
        obj.empty_display_type = "PLAIN_AXES"
        obj.empty_display_size = 0.1
        obj.instance_type = "COLLECTION"
        obj.instance_collection = collection
        ctx.state["collections"][floor["id"]].objects.link(obj)
    obj.location = tuple(entry["location"])
    # rotation_x tilts the copy about its own x before it is turned, as a rafter falls with its roof.
    obj.rotation_euler = (entry.get("rotation_x", 0.0), 0.0, entry["rotation_z"])
    obj.scale = tuple(entry["scale"])
    obj["plynth_id"] = entry["part"]
    obj["plynth_kind"] = entry["kind"]
    obj["plynth_asset"] = entry["asset"]
    obj["plynth_role"] = entry["role"]
    return obj


# Makes the collision of one copy, placed where the copy is: the hulls its asset's own model file brought, or else
# the convex hull of its asset without the hidden parts, shared by every copy of the same asset and hidden parts.
# An asset with no solid hull gets a warning and no hull.
def make_hull(ctx, floor, entry, obj, source, hulls):
    hidden = tuple(sorted(assets.plain_name(name) for name in entry.get("hidden_parts", [])))
    placed = Matrix.LocRotScale(Vector(obj.location), Euler(obj.rotation_euler), Vector(obj.scale))
    own = collision.add_own_hulls(ctx, entry["asset"], hidden, obj.name, entry["part"], placed,
                                  collision.collision_collection())
    if own:
        count(ctx, "collision", own, floor=floor["id"])
        return
    key = (entry["asset"], hidden)
    if key not in hulls:
        hulls[key] = collision.hull_mesh("%s_%s" % (entry["asset"], collision.COLLISION_WORD), source, hidden)
    mesh = hulls[key]
    if mesh is None:
        report(ctx, "collision_failed", "warning", "The asset %s of the %s of %s has no collision hull." % (
            entry["asset"], entry["role"], entry["part"]), floor["id"], entry["part"])
        return
    hull = collision.add_object(collision.collision_name(obj.name, 0), mesh, collision.collision_collection(), obj.name,
                                entry["part"])
    hull.matrix_world = Matrix.LocRotScale(Vector(obj.location), Euler(obj.rotation_euler), Vector(obj.scale))
    count(ctx, "collision", floor=floor["id"])


BUILD_STEPS.register("part_assets", Step(ORDER, "Placing part assets", run))
