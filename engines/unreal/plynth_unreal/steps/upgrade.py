import contextlib

import unreal

from .. import ue
from ..registry import step

# The tag the actors of repeated meshes carried besides the building's in sends before the Blueprint.
PLACEMENT_TAG = "PlynthInstances"


# Returns the tags the loose actors of a send before the Blueprint carried: the group meshes and repeated meshes,
# the doors and windows, the strip and spot lights and the library slots.
def old_tags(ctx):
    tag = ctx.job["level"]["tag"]
    return (tag, tag + ":Openings", tag + ":Lights", tag + ":Spots", "PlynthSlot:" + ctx.building)


# Returns True when an actor carries any of the tags.
def has_any_tag(actor, tags):
    try:
        return any(str(item) in tags for item in actor.tags)
    except Exception:
        return False


# Returns the loose actors an older send of this building left in the open level. Copies of any of the building's
# Blueprints (the full building, its outside only and inside versions and its packed version) and the actors their
# components hold are not among them, although some carry the building's tag too.
def old_actors(ctx, actor_class):
    tags = old_tags(ctx)
    classes = [found for found in building_classes(ctx) if found is not None]
    if actor_class is not None:
        classes.append(actor_class)
    found = []
    for actor in ue.actors().get_all_level_actors():
        if not has_any_tag(actor, tags):
            continue
        if classes and actor.get_class() in classes:
            continue
        if parent_actor(actor) is not None:
            continue
        found.append(actor)
    return found


# Returns the actor whose component holds this one as a child actor, or None.
def parent_actor(actor):
    try:
        return actor.get_parent_actor()
    except Exception:
        return None


# Returns the actor an actor hangs from, or None.
def attach_parent(actor):
    try:
        return actor.get_attach_parent_actor()
    except Exception:
        return None


# Returns the old actor that stood for the whole building: a group actor with the building's tag that hangs from
# nothing, the one labelled as the building first. None when there is none.
def building_actor(ctx, actors):
    tag = ctx.job["level"]["tag"]
    roots = [actor for actor in actors if ue.has_tag(actor, tag) and not ue.has_tag(actor, PLACEMENT_TAG)
             and attach_parent(actor) is None]
    roots.sort(key=lambda actor: (actor.get_actor_label() != ctx.building, actor.get_actor_label()))
    return roots[0] if roots else None


# Notes where the old building stood: its location, turn, size and outliner folder. None without one.
def old_place(actor):
    if actor is None:
        return None
    place = {"location": actor.get_actor_location(), "rotation": actor.get_actor_rotation(),
             "scale": ue.try_call(actor, "get_actor_scale3d"), "folder": None}
    folder = ue.try_call(actor, "get_folder_path")
    if folder is not None and str(folder) and str(folder) != "None":
        place["folder"] = str(folder)
    return place


# Finds the loose actors an older send of this building left in the open level, and where the building stood, so
# the blueprint step can put the Blueprint there in their place once it is made. Nothing is changed yet.
@step("upgrade", 99, "level_failed",
      applies=lambda ctx: (ctx.job.get("blueprint") or {}).get("upgrade_old", True) and ctx.job["level"]["place_actors"])
def find(ctx):
    actors = old_actors(ctx, blueprint_class(ctx))
    ctx.old_actors = actors
    ctx.old_place = old_place(building_actor(ctx, actors)) if actors else None
    if actors:
        ue.log("%d actors of an older send of %s are in the open level and will be replaced by its Blueprint"
               % (len(actors), ctx.building))


# Returns the building's Blueprint class when the Blueprint is there, else None.
def blueprint_class(ctx):
    return load_class(ctx.content_path + "/BP_" + ctx.building)


# Returns the package paths of every Blueprint Plynth makes for the building.
def building_blueprint_paths(ctx):
    from .. import blueprint_plan as bp
    from . import interior_blueprint, packed_level
    return [ctx.content_path + "/" + bp.blueprint_name(ctx.building),
            ctx.content_path + "/" + bp.exterior_blueprint_name(ctx.building),
            ctx.content_path + "/" + bp.interior_blueprint_name(ctx.building),
            packed_level.blueprint_path(ctx)] + [interior_blueprint.interior_path(ctx, part)
                                                 for part in interior_blueprint.made_parts(ctx) if part]


# Returns the classes of the building's Blueprints that are there, None for each one that is not.
def building_classes(ctx):
    return [load_class(path) for path in building_blueprint_paths(ctx)]


# Loads the class of a Blueprint, or None when it is not there.
def load_class(path):
    if not ue.exists(path):
        return None
    try:
        return unreal.EditorAssetLibrary.load_blueprint_class(path)
    except Exception:
        return None


# Takes the older send's actors out of the open level and records each one as removed. Done in the same undo step
# as placing the Blueprint, after the Blueprint was made, so a failed send leaves them where they were.
def remove_old(ctx):
    actors = getattr(ctx, "old_actors", None) or []
    for actor in actors:
        label = actor.get_actor_label()
        ue.actors().destroy_actor(actor)
        ctx.result.actor(label, "", "removed")
    if actors:
        ctx.result.note("%d actors of the older send of %s were replaced by one copy of its Blueprint at the same place."
                        % (len(actors), ctx.building))
    ctx.old_actors = []


# Wraps level changes in one undo step when the engine offers it.
@contextlib.contextmanager
def transaction(description):
    scoped = getattr(unreal, "ScopedEditorTransaction", None)
    if scoped is None:
        yield
        return
    with scoped(description):
        yield
