import re
import time

import unreal

from .. import blueprint_plan as bp
from .. import interior_floors, ue
from ..errors import LinkError
from ..registry import step
from . import blueprint, upgrade

FOLDER = "Plynth"
SAME_CM = 0.01


# Returns the package path of the building's inside Blueprint, or of one part of an inside sent by floor.
def interior_path(ctx, part=interior_floors.SHARED):
    return ctx.content_path + "/" + bp.interior_blueprint_name(ctx.building, part)


# Returns the actor tags every interior copy carries. The building's own tag is left out on purpose: the upgrade step
# takes every loose actor with that tag for an actor of an older send. A floor's copy also names its floor.
def actor_tags(ctx, part=interior_floors.SHARED):
    tags = ["Plynth", ctx.job["level"]["tag"] + ":Interior", bp.INTERIOR_TAG]
    return tags + [interior_floors.FLOOR_TAG + part] if part else tags


# Says whether this send sets the inside apart.
def split(ctx):
    return bool(getattr(ctx, "interior_components", None))


# Returns the class of an inside Blueprint, or None when there is none.
def interior_class(ctx, part=interior_floors.SHARED):
    if not ue.exists(interior_path(ctx, part)):
        return None
    try:
        return unreal.EditorAssetLibrary.load_blueprint_class(interior_path(ctx, part))
    except Exception:
        return None


# Returns the placed copies of an inside Blueprint in the open level.
def interior_copies(ctx, part=interior_floors.SHARED):
    found = interior_class(ctx, part)
    if found is None:
        return []
    return [actor for actor in ue.actors().get_all_level_actors() if actor.get_class() == found]


# Returns the parts whose inside Blueprints are in the project, from this send or an earlier one, the shared one first.
# A Blueprint Plynth did not make for the building, or one that holds doors and windows, is none.
def made_parts(ctx):
    start = interior_path(ctx)
    found = [interior_floors.SHARED]
    for path in ue.list_folder(ctx.content_path):
        part = path[len(start) + 1:]
        if not path.startswith(start + "_") or not re.match(r"^[A-Za-z0-9_]+$", part) or part.endswith("Openings"):
            continue
        asset = ue.load(path)
        if asset is not None and ue.get_tag(asset, ue.TAG_BUILDING) == ctx.building:
            found.append(part)
    return found


# Makes or updates BP_<Building>_Interior beside the building's Blueprint when the send set the inside apart: the inside
# half of the shell and the doors and windows of inside walls, with the same piece Blueprints, kit and materials as the
# building. An inside sent by floor gets one more Blueprint for each floor, BP_<Building>_Interior_<floor>, and the first
# one keeps what runs through several floors. A Blueprint that is there is updated in place. When a send no longer makes
# one of them, its copies are taken out of the open level; without an inside apart it goes back into the building's
# Blueprint.
@step("interior_blueprint", 101, "level_failed")
def run(ctx):
    parts = interior_floors.parts(ctx)
    drop_old(ctx, [part for part, _ in parts])
    for part, planned in parts:
        make(ctx, part, planned)
    if parts:
        ctx.result.interior = {"blueprint": interior_path(ctx, parts[0][0]), "data_layer": None}


# Makes or updates the inside Blueprint of one part.
def make(ctx, part, planned):
    started = time.monotonic()
    path = interior_path(ctx, part)
    name = bp.interior_blueprint_name(ctx.building, part)
    blueprint_asset, action, plan = blueprint.load_or_make(ctx, ctx.content_path, name,
                                                           lambda made: blueprint.update(ctx, made, planned))
    if action != "created":
        plan = blueprint.update(ctx, blueprint_asset, planned)
        if bp.changes_anything(plan):
            unreal.BlueprintEditorLibrary.compile_blueprint(blueprint_asset)
    set_class_tags(ctx, blueprint_asset, part)
    changed = action == "created" or bp.changes_anything(plan)
    ctx.claim(blueprint_asset, path, action if action == "created" else ("updated" if changed else "unchanged"))
    ctx.result.note("%s: %d components added, %d changed, %d removed, %d kept in %.1f s." % (
        name, len(plan["add"]), len(plan["change"]), len(plan["remove"]), len(plan["keep"]),
        time.monotonic() - started))
    for item in plan["blocked"]:
        ctx.result.note("%s already has a component %s of its own, so Plynth left it and did not add its own."
                        % (name, item["name"]))


# Takes the copies of the inside Blueprints that this send no longer makes out of the open level, so its cleanup can
# delete the Blueprints, and records each as removed. kept are the parts this send makes.
def drop_old(ctx, kept):
    copies = [(part, actor) for part in made_parts(ctx) if part not in kept for actor in interior_copies(ctx, part)]
    if not copies:
        return
    with upgrade.transaction("Plynth: take out the interior copies of %s" % ctx.building):
        for part, actor in copies:
            label = actor.get_actor_label()
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, interior_path(ctx, part), "removed")
    if kept:
        ctx.result.note("%d interior copies of %s belong to floors it no longer sends apart, so they were taken out of the "
                        "level." % (len(copies), ctx.building))
    else:
        ctx.result.note("%s no longer sets its inside apart, so its interior copies were taken out of the level."
                        % ctx.building)


# Gives an inside Blueprint's default object its actor tags, so every placed copy carries them.
def set_class_tags(ctx, blueprint_asset, part=interior_floors.SHARED):
    try:
        actor_class = unreal.EditorAssetLibrary.load_blueprint_class(interior_path(ctx, part))
        default = unreal.get_default_object(actor_class)
        wanted = actor_tags(ctx, part)
        if [str(tag) for tag in default.get_editor_property("tags")] != wanted:
            default.set_editor_property("tags", [unreal.Name(tag) for tag in wanted])
    except Exception as error:
        ue.warn("could not give %s its actor tags: %s" % (blueprint_asset.get_name(), error))


# Returns the label an interior copy gets for its building's copy.
def copy_label(house, part=interior_floors.SHARED):
    return house.get_actor_label() + "_Interior" + ("_" + part if part else "")


# Says whether two places are the same to a hundredth of a centimetre.
def same_place(one, other):
    try:
        a, b = one.get_actor_location(), other.get_actor_location()
        values = [(a.x, b.x), (a.y, b.y), (a.z, b.z)]
        turn_a, turn_b = one.get_actor_rotation(), other.get_actor_rotation()
        values += [(turn_a.roll, turn_b.roll), (turn_a.pitch, turn_b.pitch), (turn_a.yaw, turn_b.yaw)]
        size_a, size_b = ue.try_call(one, "get_actor_scale3d"), ue.try_call(other, "get_actor_scale3d")
        if size_a is not None and size_b is not None:
            values += [(size_a.x, size_b.x), (size_a.y, size_b.y), (size_a.z, size_b.z)]
        return all(abs(float(x) - float(y)) <= SAME_CM for x, y in values)
    except Exception:
        return False


# Pairs each building copy with its interior copy: first by the label (the building's plus _Interior), then, for what is
# left, by standing at the same place. Returns (pairs, building copies without one, interior copies without one).
def pair(houses, insides, part=interior_floors.SHARED):
    pairs = []
    free_houses = []
    free_insides = list(insides)
    for house in houses:
        label = copy_label(house, part)
        match = next((actor for actor in free_insides if actor.get_actor_label() == label), None)
        if match is None:
            free_houses.append(house)
        else:
            free_insides.remove(match)
            pairs.append((house, match))
    left = []
    for house in free_houses:
        match = next((actor for actor in free_insides if same_place(house, actor)), None)
        if match is None:
            left.append(house)
        else:
            free_insides.remove(match)
            pairs.append((house, match))
    return pairs, left, free_insides


# Puts an interior copy where its building's copy stands, with its label, tags and outliner folder.
def line_up(ctx, house, inside, part=interior_floors.SHARED):
    ue.try_call(inside, "set_actor_location", house.get_actor_location(), False, False)
    ue.try_call(inside, "set_actor_rotation", house.get_actor_rotation(), False)
    scale = ue.try_call(house, "get_actor_scale3d")
    if scale is not None:
        ue.try_call(inside, "set_actor_scale3d", scale)
    dress(ctx, house, inside, part)


# Gives an interior copy its label, tags and the outliner folder of its building's copy.
def dress(ctx, house, inside, part=interior_floors.SHARED):
    if inside.get_actor_label() != copy_label(house, part):
        inside.set_actor_label(copy_label(house, part))
    if [str(tag) for tag in inside.get_editor_property("tags")] != actor_tags(ctx, part):
        inside.set_editor_property("tags", [unreal.Name(tag) for tag in actor_tags(ctx, part)])
    folder = ue.try_call(house, "get_folder_path")
    folder = str(folder) if folder is not None and str(folder) not in ("", "None") else FOLDER
    try:
        inside.set_folder_path(unreal.Name(folder))
    except Exception as error:
        ue.warn("could not put %s in an outliner folder: %s" % (inside.get_actor_label(), error))


# Returns the World Partition grid the user gave a placed copy of a floor, or None when none has one.
def grid_of(copies):
    for actor in copies:
        grid = ue.try_get(actor, "runtime_grid")
        if grid is not None and str(grid) not in ("", "None"):
            return grid
    return None


# Gives every building copy in the open level one copy of each inside Blueprint at the same place, made or moved here. Not
# attached, because actors on different data layers must not be. This is the one case where a send moves a placed copy:
# the building's own copies are never moved. An interior copy whose building copy is gone is taken out. A new floor's
# copy gets the World Partition grid the user gave the other floors' copies.
@step("interior_copies", 102, "level_failed",
      applies=lambda ctx: split(ctx) and bool(ctx.job["level"]["place_actors"]))
def place(ctx):
    houses = blueprint.placed_copies(ctx)
    parts = [part for part, _ in interior_floors.parts(ctx)]
    grid = grid_of([actor for part in parts if part for actor in interior_copies(ctx, part)])
    with upgrade.transaction("Plynth: interior copies of %s" % ctx.building):
        for part in parts:
            place_part(ctx, houses, part, grid if part else None)


# Places and lines up the copies of one inside Blueprint.
def place_part(ctx, houses, part, grid):
    found = interior_class(ctx, part)
    if found is None:
        raise_missing(ctx, part)
    pairs, bare, spare = pair(houses, interior_copies(ctx, part), part)
    path = interior_path(ctx, part)
    for house, inside in pairs:
        if same_place(house, inside) and inside.get_actor_label() == copy_label(house, part):
            dress(ctx, house, inside, part)
            ctx.result.actor(inside.get_actor_label(), path, "kept")
        else:
            line_up(ctx, house, inside, part)
            ctx.result.actor(inside.get_actor_label(), path, "moved")
    for house in bare:
        inside = ue.actors().spawn_actor_from_class(found, house.get_actor_location(), house.get_actor_rotation())
        if inside is None:
            raise LinkError("level_failed", "Unreal Engine could not place the interior of %s in the level."
                            % house.get_actor_label())
        line_up(ctx, house, inside, part)
        if grid is not None:
            ue.try_set(inside, "runtime_grid", grid)
        ctx.result.actor(inside.get_actor_label(), path, "spawned")
    for inside in spare:
        label = inside.get_actor_label()
        ue.actors().destroy_actor(inside)
        ctx.result.actor(label, path, "removed")


# Fails the send with a plain sentence when the inside Blueprint cannot be loaded as a class.
def raise_missing(ctx, part=interior_floors.SHARED):
    raise LinkError("level_failed", "The Blueprint %s could not be loaded to place the interior copies."
                    % bp.interior_blueprint_name(ctx.building, part))
