import contextlib

import unreal

from .. import placements_file, ue
from ..errors import LinkError
from ..registry import step

# The tag the actors of repeated meshes carry besides the building's, so this step leaves them to the placements step.
PLACEMENT_TAG = "PlynthInstances"


# Gives every mesh of the job one actor in the open level with the building's tag, at the origin the first
# time and kept where the user moved it after that, and removes this building's actors whose mesh is gone. A
# group's first mesh sits on the group's actor and its other meshes on actors attached to it. The level is
# not saved.
@step("level", 100, "level_failed")
def run(ctx):
    level = ctx.job["level"]
    tag = level["tag"]
    planned = actor_plan(ctx)
    wanted = set(item["path"] for item in planned)
    labels = set(item["label"] for item in planned)
    with transaction("Plynth: update %s" % ctx.building):
        ours = [actor for actor in ue.actors().get_all_level_actors()
                if has_tag(actor, tag) and not has_tag(actor, PLACEMENT_TAG)]
        remaining = []
        for actor in ours:
            path = actor_mesh_path(actor)
            label = actor.get_actor_label()
            if path in wanted or label in labels:
                remaining.append(actor)
                continue
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, path or "", "removed")
        if not level["place_actors"]:
            return
        placed = {}
        for item in planned:
            actor = find_actor(remaining, item["label"], item["path"])
            asset = ue.load(item["path"])
            if asset is None:
                raise LinkError("level_failed", "The mesh %s is missing, so it could not be placed." % item["path"])
            if actor is not None:
                remaining.remove(actor)
                if actor_mesh_path(actor) != item["path"]:
                    ue.try_get(actor, "static_mesh_component").set_static_mesh(asset)
                ctx.result.actor(actor.get_actor_label(), item["path"], "kept")
            else:
                actor = spawn(ctx, asset, item["label"], tag)
                ctx.result.actor(actor.get_actor_label(), item["path"], "spawned")
            placed[item["label"]] = actor
            if item["parent"] is not None:
                attach(actor, placed.get(item["parent"]))


# Returns what the level should hold for the job's meshes: for each, its label, mesh path and the label of the
# actor it hangs from (None for a group's first mesh). The first mesh of a group takes the group's actor label.
def actor_plan(ctx):
    planned = []
    for mesh in ctx.job["meshes"]:
        for number, asset in enumerate(mesh["assets"]):
            label = mesh["actor"] if number == 0 else child_label(mesh["actor"], asset["asset"])
            planned.append({"label": label, "path": ctx.mesh_path(asset["asset"]),
                            "parent": None if number == 0 else mesh["actor"]})
    return planned


# Returns the label of the actor for a group's further mesh: the mesh name without SM_, after the group's actor
# label unless it starts with it already.
def child_label(actor, asset):
    stem = placements_file.short_name(asset)
    return stem if stem.startswith(actor) else actor + "_" + stem


# Hangs an actor from another, keeping the place it has in the world. Does nothing when it already hangs there.
def attach(actor, parent):
    if parent is None:
        return
    try:
        if actor.get_attach_parent_actor() == parent:
            return
        rule = unreal.AttachmentRule.KEEP_WORLD
        actor.attach_to_actor(parent, "", rule, rule, rule, False)
    except Exception as error:
        ue.warn("could not attach %s to %s: %s" % (actor.get_actor_label(), parent.get_actor_label(), error))


# Wraps level changes in one undo step when the engine offers it.
@contextlib.contextmanager
def transaction(description):
    scoped = getattr(unreal, "ScopedEditorTransaction", None)
    if scoped is None:
        yield
        return
    with scoped(description):
        yield


# Returns True when an actor carries the tag.
def has_tag(actor, tag):
    try:
        return any(str(item) == tag for item in actor.tags)
    except Exception:
        return False


# Returns the package path of the static mesh an actor shows, or None.
def actor_mesh_path(actor):
    component = ue.try_get(actor, "static_mesh_component")
    if component is None:
        return None
    mesh = ue.try_get(component, "static_mesh")
    if mesh is None:
        return None
    return ue.package_path(mesh.get_path_name())


# Returns this building's actor for a mesh: the one with its label, else the one showing its mesh.
def find_actor(actors, label, path):
    for actor in actors:
        if actor.get_actor_label() == label:
            return actor
    for actor in actors:
        if actor_mesh_path(actor) == path:
            return actor
    return None


# Places a new actor for a mesh at the origin with the label, the tag and an outliner folder for the building.
def spawn(ctx, asset, label, tag):
    actor = ue.actors().spawn_actor_from_object(asset, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
    if actor is None:
        raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
    actor.set_actor_label(label)
    actor.set_editor_property("tags", [unreal.Name(tag)])
    spawn_folder(ctx, actor)
    return actor


# Puts an actor in the outliner folder for the building.
def spawn_folder(ctx, actor):
    try:
        actor.set_folder_path(unreal.Name("Plynth/" + ctx.building))
    except Exception as error:
        ue.warn("could not put %s in an outliner folder: %s" % (actor.get_actor_label(), error))
