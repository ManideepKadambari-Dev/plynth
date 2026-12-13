import copy
import math
import time

import unreal

from .. import blueprint_plan as bp
from .. import components, ue
from ..context import value_hash
from ..registry import step
from . import blueprint, starter_level, upgrade

PACKED_VERSION = "packed-level-1"
LEVEL_PREFIX = "LV_"
LEVEL_SUFFIX = "_Packed"
BLUEPRINT_PREFIX = "BPP_"
PACKED_TAG = "Plynth.Packed"
GAP_CM = 500.0
STILL_KINDS = ("mesh", "instanced")

# Unreal Engine 5.8 offers no Python call that packs a level (FPackedLevelActorUtils is not exposed), but its
# PackedLevelActor class is, and a Blueprint of that class whose World Asset is the level and whose mesh components carry
# the tag "PackedComponent" is what the engine's own packing writes. Plynth writes it itself, and the editor's Update
# Blueprint button then repacks it from the level the same way, on 5.8 and 5.9.
PACKED_COMPONENT_TAG = "PackedComponent"


class PackedUnavailable(Exception):
    pass


# Returns the package path of the building's packed level.
def level_path(ctx):
    return ctx.content_path + "/" + LEVEL_PREFIX + ctx.building + LEVEL_SUFFIX


# Returns the package path of the building's Packed Level Actor Blueprint.
def blueprint_path(ctx):
    return ctx.content_path + "/" + BLUEPRINT_PREFIX + ctx.building


# Says whether the job asks for the packed level.
def wanted(ctx):
    return ctx.job.get("packed_level") is True


# Turns a Plynth rotation (pitch, yaw, roll in degrees) into a unit quaternion (x, y, z, w) as the engine does.
def quaternion(rotation):
    pitch, yaw, roll = (math.radians(value) / 2.0 for value in rotation)
    sp, cp = math.sin(pitch), math.cos(pitch)
    sy, cy = math.sin(yaw), math.cos(yaw)
    sr, cr = math.sin(roll), math.cos(roll)
    return (cr * sp * sy - sr * cp * cy, -cr * sp * cy - sr * cp * sy, cr * cp * sy - sr * sp * cy,
            cr * cp * cy + sr * sp * sy)


# Turns a unit quaternion back into (pitch, yaw, roll) in degrees, as the engine does.
def rotation_of(q):
    x, y, z, w = q
    test = z * x - w * y
    yaw = math.atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z))
    if test < -0.4999995:
        return -90.0, math.degrees(yaw), normal_angle(-math.degrees(yaw) - 2.0 * math.degrees(math.atan2(x, w)))
    if test > 0.4999995:
        return 90.0, math.degrees(yaw), normal_angle(math.degrees(yaw) - 2.0 * math.degrees(math.atan2(x, w)))
    roll = math.atan2(-2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y))
    return math.degrees(math.asin(2.0 * test)), math.degrees(yaw), math.degrees(roll)


# Returns an angle in degrees between -180 and 180.
def normal_angle(angle):
    angle = math.fmod(angle, 360.0)
    if angle > 180.0:
        angle -= 360.0
    elif angle < -180.0:
        angle += 360.0
    return angle


# Multiplies two quaternions: the second turn happens first, then the first.
def multiply(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


# Turns a vector by a quaternion.
def turn(q, v):
    x, y, z, w = q
    tx, ty, tz = (2.0 * (y * v[2] - z * v[1]), 2.0 * (z * v[0] - x * v[2]), 2.0 * (x * v[1] - y * v[0]))
    return (v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx))


# Returns the transform of a child that sits in a parent, both as blueprint_plan transforms (centimetres, pitch yaw roll
# in degrees, scale). A scale that differs by axis under a turned parent is only approximate.
def compose(parent, child):
    scaled = [a * b for a, b in zip(parent["scale"], child["location"])]
    moved = turn(quaternion(parent["rotation"]), scaled)
    return {"location": [a + b for a, b in zip(parent["location"], moved)],
            "rotation": list(rotation_of(multiply(quaternion(parent["rotation"]), quaternion(child["rotation"])))),
            "scale": [a * b for a, b in zip(parent["scale"], child["scale"])]}


# Returns what the packed level holds, one entry per mesh to place: {"name", "item", "transform"}. Only still meshes of
# the building's own Blueprint: the mesh and instanced components. An instanced one gives one entry per instance. No
# light, moving piece, near openings holder or spline is in it, and neither is the inside when the send set it apart.
def pieces(ctx):
    found = []
    for item in ctx.components:
        values = item["values"]
        if item["kind"] not in STILL_KINDS or not values.get("mesh") or values.get("hidden"):
            continue
        if item["kind"] == "mesh":
            found.append({"name": item["name"], "item": item, "transform": values["transform"]})
            continue
        for index, instance in enumerate(values.get("instances") or []):
            found.append({"name": "%s_%04d" % (item["name"], index), "item": item,
                          "transform": compose(values["transform"], instance)})
    return found


# Returns the fingerprint of what the packed level would hold.
def fingerprint(items):
    return value_hash("packed", PACKED_VERSION, [(entry["name"], entry["item"]["values"], entry["transform"]) for entry in items])


# Returns the engine's Packed Level Actor class, or raises PackedUnavailable with the sentence for the report. Logs the
# names the engine has that are close to it when it is missing.
def find_class():
    found = getattr(unreal, "PackedLevelActor", None)
    if found is not None:
        return found
    seen = sorted(name for name in dir(unreal) if "Packed" in name or "LevelInstance" in name)
    ue.log("names of the engine's Python module that might make a packed level actor: %s" % ", ".join(seen[:40]))
    raise PackedUnavailable("This Unreal Engine version has no PackedLevelActor class in Python, so the packed level was not "
                            "made. The building itself was sent as always.")


# Returns the still mesh components of the building's Blueprint as the components of the packed Blueprint: the same
# specs, each also tagged as a packed component.
def packed_specs(ctx):
    found = []
    for item in ctx.components:
        if item["kind"] not in STILL_KINDS or not item["values"].get("mesh") or item["values"].get("hidden"):
            continue
        made = copy.deepcopy(item)
        made["values"]["tags"] = list(made["values"].get("tags", [])) + [PACKED_COMPONENT_TAG]
        found.append(made)
    return found


class Engine:
    # Makes the level and the Blueprint in the editor. Every call may raise PackedUnavailable with a plain sentence.

    # Returns the class of the Blueprint, before anything else is made.
    def route(self):
        return find_class()

    # Fills the level asset at the path with one static mesh actor for each piece, then saves it. The level is added to the
    # open world as a sub level for the time it takes, so the level the user has open is never changed or saved. A level
    # made by an earlier send is opened and emptied, since the engine cannot make a new level where one is.
    def make_level(self, ctx, path, items):
        streaming = None
        spawned = []
        try:
            ue.make_folder(path.rsplit("/", 1)[0])
            utils = unreal.EditorLevelUtils
            streaming = self.open_level(utils, path)
            if streaming is None:
                raise PackedUnavailable("Unreal Engine could not make the level %s, so the packed level was not made." % path)
            for actor in self.level_meshes(streaming.get_loaded_level()):
                ue.actors().destroy_actor(actor)
            for entry in items:
                actor = self.spawn(ctx, entry)
                if actor is not None:
                    spawned.append(actor)
            utils.move_actors_to_level(spawned, streaming)
            unreal.EditorLoadingAndSavingUtils.save_packages([streaming.get_loaded_level().get_outermost()], False)
        except PackedUnavailable:
            raise
        except Exception as error:
            raise PackedUnavailable("Unreal Engine could not fill the level %s (%s), so the packed level was not made."
                                    % (path, error))
        finally:
            if streaming is not None:
                ue.try_call(unreal.EditorLevelUtils, "remove_level_from_world", streaming.get_loaded_level())

    # Adds the level at the path to the open world as a sub level: the one there when an earlier send made it, else a new
    # one. Returns the streaming level, or None when the engine made or opened none.
    def open_level(self, utils, path):
        if ue.exists(path):
            return utils.add_level_to_world(ue.editor_world(), path, unreal.LevelStreamingAlwaysLoaded)
        return utils.create_new_streaming_level(unreal.LevelStreamingAlwaysLoaded, path, False)

    # Returns the static mesh actors of a loaded level, the pieces an earlier send put there.
    def level_meshes(self, level):
        if level is None:
            return []
        return [actor for actor in ue.actors().get_all_level_actors()
                if isinstance(actor, unreal.StaticMeshActor) and ue.try_call(actor, "get_level") == level]

    # Spawns one static mesh actor of a piece with the mesh, materials, draw distances and shadow the building has.
    def spawn(self, ctx, entry):
        t = entry["transform"]
        actor = ue.actors().spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*t["location"]),
                                                   unreal.Rotator(t["rotation"][2], t["rotation"][0], t["rotation"][1]))
        if actor is None:
            return None
        ue.try_call(actor, "set_actor_scale3d", unreal.Vector(*t["scale"]))
        ue.try_call(actor, "set_actor_label", entry["name"])
        component = ue.try_get(actor, "static_mesh_component")
        values = entry["item"]["values"]
        components.write_mesh(ctx, component, entry["item"])
        components.write_draw(component, values)
        components.write_looks(component, values, False)
        return actor

    # Makes or updates the Packed Level Actor Blueprint of the level: a Blueprint of the engine's class, holding the
    # building's still meshes as packed components, with the level as its World Asset. Returns it.
    def make_blueprint(self, ctx, parent, level, path):
        folder, _, name = path.rpartition("/")
        specs = packed_specs(ctx)
        try:
            made, action, _ = blueprint.load_or_make(ctx, folder, name, lambda new: blueprint.update(ctx, new, specs), parent)
            if action != "created":
                plan = blueprint.update(ctx, made, specs)
                if bp.changes_anything(plan):
                    unreal.BlueprintEditorLibrary.compile_blueprint(made)
            default = unreal.get_default_object(unreal.EditorAssetLibrary.load_blueprint_class(path))
            world = ue.load(level)
            if world is None or not ue.try_set(default, "world_asset", world):
                raise PackedUnavailable("Unreal Engine would not take the level %s as the World Asset of %s, so the packed "
                                        "level was only partly made." % (level, path))
            unreal.BlueprintEditorLibrary.compile_blueprint(made)
        except PackedUnavailable:
            raise
        except Exception as error:
            raise PackedUnavailable("Unreal Engine could not make the Packed Level Actor %s (%s), so the packed level was "
                                    "only partly made." % (path, error))
        return ue.load(path) or made


ENGINE = Engine()


# Returns the actor tags of the packed copy: the building's, without the level tag, because the upgrade step takes every
# loose actor with that tag for one of an older send and would remove the copy each time.
def actor_tags(ctx):
    level_tag = ctx.job["level"]["tag"]
    return [tag for tag in blueprint.actor_tags(ctx) if tag != level_tag] + [PACKED_TAG]


# Gives the packed Blueprint's default object its actor tags, so every placed copy carries them.
def set_class_tags(ctx, asset):
    try:
        default = unreal.get_default_object(unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path(ctx)))
        wanted = actor_tags(ctx)
        if [str(tag) for tag in default.get_editor_property("tags")] != wanted:
            default.set_editor_property("tags", [unreal.Name(tag) for tag in wanted])
    except Exception as error:
        ue.warn("could not give %s its actor tags: %s" % (asset.get_name(), error))


# Returns the placed copies of the packed Blueprint in the open level.
def placed_copies(ctx):
    if not ue.exists(blueprint_path(ctx)):
        return []
    try:
        found = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path(ctx))
    except Exception:
        return []
    if found is None:
        return []
    return [actor for actor in ue.actors().get_all_level_actors() if actor.get_class() == found]


# Takes the placed copies of the packed Blueprint out of the open level, so its cleanup can delete the Blueprint.
def drop_old(ctx):
    copies = placed_copies(ctx)
    if not copies:
        return
    with upgrade.transaction("Plynth: take out the packed copies of %s" % ctx.building):
        for actor in copies:
            label = actor.get_actor_label()
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, blueprint_path(ctx), "removed")
    ctx.result.note("%s no longer makes a packed level, so its packed copies were taken out of the level." % ctx.building)


# Puts one copy of the packed Blueprint in the open level beside the building's own copy, once. A copy that is there is
# left where the user put it.
def place(ctx):
    if placed_copies(ctx):
        for actor in placed_copies(ctx):
            ctx.result.actor(actor.get_actor_label(), blueprint_path(ctx), "kept")
        return
    houses = blueprint.placed_copies(ctx)
    house = houses[0] if houses else None
    base = house.get_actor_location() if house is not None else unreal.Vector(0.0, 0.0, 0.0)
    rotation = house.get_actor_rotation() if house is not None else unreal.Rotator(0.0, 0.0, 0.0)
    bounds = starter_level.building_bounds(ctx)
    width = (bounds[1][0] - bounds[0][0]) if bounds else 0.0
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path(ctx))
    label = ctx.building + "_Packed"
    with upgrade.transaction("Plynth: place the packed %s" % ctx.building):
        actor = ue.actors().spawn_actor_from_class(actor_class, unreal.Vector(base.x + width + GAP_CM, base.y, base.z), rotation)
        if actor is None:
            ue.warn("Unreal Engine could not place the packed level actor of %s in the level" % ctx.building)
            return
        actor.set_actor_label(label)
        tags = actor_tags(ctx)
        actor.set_editor_property("tags", [unreal.Name(tag) for tag in tags])
        folder = ue.try_call(house, "get_folder_path") if house is not None else None
        try:
            actor.set_folder_path(unreal.Name(str(folder) if folder is not None and str(folder) not in ("", "None") else blueprint.FOLDER))
        except Exception as error:
            ue.warn("could not put %s in an outliner folder: %s" % (label, error))
        ctx.result.actor(label, blueprint_path(ctx), "spawned")


# Makes or updates LV_<Building>_Packed, a level of the building's still meshes, and BPP_<Building>, the Packed Level
# Actor made from it, in the building's folder, when the job asks for it, and places one copy beside the building's. It
# holds no lights, real doors or windows, splines or interior Blueprint. A level and Blueprint that already hold what
# the send would make are left as they are. The step never fails the send: when the engine offers no route, or a call
# fails, it says so in the notes and the packed check, and the building is sent as always. When the job no longer asks
# for it, the placed packed copies are taken out so the cleanup can delete both.
@step("packed_level", 104, "level_failed")
def run(ctx):
    ctx.packed_problem = None
    if not wanted(ctx):
        drop_old(ctx)
        return
    started = time.monotonic()
    try:
        make(ctx)
    except PackedUnavailable as problem:
        ctx.packed_problem = str(problem)
        ctx.result.note(ctx.packed_problem)
        ue.warn(ctx.packed_problem)
        return
    ctx.result.note("%s and %s: %d meshes in %.1f s." % (LEVEL_PREFIX + ctx.building + LEVEL_SUFFIX,
                                                         BLUEPRINT_PREFIX + ctx.building, len(ctx.packed_pieces),
                                                         time.monotonic() - started))


# Does the work of the step for a job that asks for the packed level.
def make(ctx):
    items = pieces(ctx)
    ctx.packed_pieces = items
    if not items:
        raise PackedUnavailable("The building has no still meshes, so the packed level was not made.")
    route = ENGINE.route()
    level, path = level_path(ctx), blueprint_path(ctx)
    stamp = fingerprint(items)
    meshes = set(entry["item"]["values"]["mesh"] for entry in items)
    fresh = any(ctx.result.asset_action(mesh) in ("created", "updated") for mesh in meshes)
    held = ue.load(level)
    asset = ue.load(path)
    if held is not None and asset is not None and not fresh and ue.get_tag(held, ue.TAG_SOURCE) == stamp:
        ctx.claim(held, level, "unchanged")
        ctx.claim(asset, path, "unchanged")
    else:
        ENGINE.make_level(ctx, level, items)
        held = ue.load(level)
        asset = ENGINE.make_blueprint(ctx, route, level, path)
        action = "updated" if ue.get_tag(asset, ue.TAG_BUILDING) == ctx.building else "created"
        if held is not None:
            ctx.claim(held, level, action, stamp)
        ctx.claim(asset, path, action, stamp)
        set_class_tags(ctx, asset)
    ctx.result.packed = {"blueprint": path, "level": level}
    if ctx.job["level"]["place_actors"]:
        place(ctx)
