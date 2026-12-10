import os

import unreal

from .. import placements_file, ue
from ..errors import LinkError
from ..registry import step
from .level import attach, child_label, spawn_folder, transaction, has_tag
from .placements import apply_actor_cull, apply_cull, find_component, instance_component, transform_of

SLOT_TAG = "PlynthSlot:"


# Returns the tag the slot actors of this building carry. It is not the level step's tag, so the level and the
# placements steps never remove a slot.
def slot_tag(ctx):
    return SLOT_TAG + ctx.building


# Returns the name a library mesh has in a word: the PascalCase asset id of the mesh name, with the variant.
def short_name(mesh, library):
    return placements_file.short_name(mesh) + ("_" + library["variant"] if library["variant"] else "")


# Returns the package path of the shared mesh of a library asset: SM_<AssetPascal>[_<variant>] in the asset's
# folder of the shared library (core EngineLibrary.h).
def library_mesh_path(ctx, mesh, library):
    variant = library["variant"]
    base = mesh[:-len(variant) - 1] if variant and mesh.endswith("_" + variant) else mesh
    name = "SM_" + base + ("_" + library["variant"] if library["variant"] else "")
    return "%s/%s/%s" % (ctx.library_assets_folder, base, name)


# Reads the parts placements file of the job.
def read_doc(ctx):
    filename = ctx.source(ctx.job["parts"]["placements_file"])
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The parts file %s is missing." % filename)
    ctx.parts_doc = placements_file.read(filename)
    return ctx.parts_doc


# Works out what the level should hold for the parts file: one entry for each library mesh used in each group.
# A mesh placed once is a slot actor of its own, named for the part it stands for; a mesh placed two or more times
# is one actor with an instanced mesh component whose instances are the slots. The Plynth-made parts meshes each
# get an actor too.
def plan(ctx, doc):
    actors = dict((mesh["group"], mesh["actor"]) for mesh in ctx.job["meshes"])
    first = ctx.job["meshes"][0]["actor"]
    found = {}
    order = []
    for mesh in doc["meshes"]:
        library = mesh.get("library")
        if library is None:
            continue
        for placement in mesh["placements"]:
            owner = actors.get(placement["group"], first)
            key = (owner, mesh["mesh"], library["variant"])
            if key not in found:
                found[key] = {"owner": owner, "mesh": mesh["mesh"], "library": library, "kind": mesh["kind"],
                              "path": library_mesh_path(ctx, mesh["mesh"], library), "placements": [],
                              "cull": mesh.get("cull_distance")}
                order.append(key)
            found[key]["placements"].append(
                (placement.get("id"), placements_file.to_unreal(placement["matrix"])))
    planned = []
    for key in order:
        item = found[key]
        short = short_name(item["mesh"], item["library"])
        item["short"] = short
        if len(item["placements"]) >= 2:
            item["label"] = "%s_%s" % (item["owner"], short)
            item["single"] = False
            planned.append(item)
            continue
        slot_id, transform = item["placements"][0]
        item["label"] = "%s_%s_%s" % (item["owner"], item["kind"], slot_id or short)
        item["single"] = True
        planned.append(item)
    return planned


# Returns the actors that carry the building's slot tag.
def slot_actors(ctx):
    tag = slot_tag(ctx)
    return [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]


# Gives the slot actors of the parts file and of the Plynth-made parts meshes, and fills them with their meshes
# when this run sends the parts. A shell send makes the same actors empty, so the bare house shows its slots. An
# actor that is already there stays where the user left it, and keeps a mesh the user swapped in; an actor of a
# part that is no longer in the plan is removed.
@step("part_slots", 106, "level_failed",
      applies=lambda ctx: ctx.job.get("parts") is not None and ctx.job["level"]["place_actors"])
def run(ctx):
    doc = read_doc(ctx)
    planned = plan(ctx, doc)
    made = plain_parts(ctx)
    tag = slot_tag(ctx)
    fill = ctx.send_parts()
    with transaction("Plynth: update the parts of %s" % ctx.building):
        ours = slot_actors(ctx)
        parents = dict((actor.get_actor_label(), actor) for actor in ue.actors().get_all_level_actors()
                       if has_tag(actor, ctx.job["level"]["tag"]))
        kept = set()
        total = 0
        for item in planned:
            asset = ue.load(item["path"]) if fill else None
            if fill and asset is None:
                ue.warn("the library mesh %s is missing, so %s stays an empty slot" % (item["path"], item["label"]))
            if item["single"]:
                total += place_slot(ctx, item, asset, ours, parents.get(item["owner"]), tag, kept)
            else:
                total += place_many(ctx, item, asset, ours, parents.get(item["owner"]), tag, kept)
        for entry in made:
            asset = ue.load(entry["path"])
            if asset is not None:
                place_part_mesh(ctx, entry, asset, ours, parents.get(entry["parent"]), tag, kept)
        for actor in ours:
            label = actor.get_actor_label()
            if label not in kept:
                ue.actors().destroy_actor(actor)
                ctx.result.actor(label, "", "removed")
        ctx.result.instances = total


# Lists the meshes of the Plynth-made parts files with the label of the actor each one gets.
def plain_parts(ctx):
    found = []
    for mesh in ctx.job["parts"]["meshes"]:
        for number, asset in enumerate(mesh["assets"]):
            label = mesh["actor"] if number == 0 else child_label(mesh["actor"], asset["asset"])
            found.append({"label": label, "path": ctx.mesh_path(asset["asset"]),
                          "parent": ctx.job["meshes"][0]["actor"]})
    return found


# Finds the actor with a label among the building's slot actors.
def find_label(actors, label):
    return next((actor for actor in actors if actor.get_actor_label() == label), None)


# Puts a new empty slot actor, a static mesh actor with no mesh, in the level with its label and tags.
def spawn_slot(ctx, label, tag, transform):
    location, rotation, scale = transform
    actor = ue.actors().spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*location),
                                               unreal.Rotator(rotation[2], rotation[0], rotation[1]))
    if actor is None:
        raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
    actor.set_actor_label(label)
    actor.set_actor_scale3d(unreal.Vector(*scale))
    actor.set_editor_property("tags", [unreal.Name(tag)])
    spawn_folder(ctx, actor)
    return actor


# Sets the mesh of a slot actor when it has none, so a mesh the user swapped in stays.
def fill_mesh(actor, asset):
    if asset is None:
        return
    component = ue.try_get(actor, "static_mesh_component")
    if component is not None and ue.try_get(component, "static_mesh") is None:
        component.set_static_mesh(asset)


# Makes or keeps the actor of one mesh placed once. Returns the number of slots it holds.
def place_slot(ctx, item, asset, ours, parent, tag, kept):
    label = item["label"]
    actor = find_label(ours, label)
    action = "kept"
    if actor is None:
        actor = spawn_slot(ctx, label, tag, item["placements"][0][1])
        action = "spawned"
    fill_mesh(actor, asset)
    apply_actor_cull(actor, item.get("cull"))
    kept.add(label)
    attach(actor, parent)
    ctx.result.actor(label, item["path"], action)
    return 1


# Makes or keeps the one actor of a mesh placed two or more times, its instances the slots. Where the engine will
# not add the component from Python, each slot is an actor of its own instead.
def place_many(ctx, item, asset, ours, parent, tag, kept):
    label = item["label"]
    actor = find_label(ours, label)
    action = "kept"
    if actor is None:
        actor = ue.actors().spawn_actor_from_class(unreal.Actor, unreal.Vector(0.0, 0.0, 0.0),
                                                   unreal.Rotator(0.0, 0.0, 0.0))
        if actor is None:
            raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
        actor.set_actor_label(label)
        actor.set_editor_property("tags", [unreal.Name(tag)])
        spawn_folder(ctx, actor)
        action = "spawned"
    component = instance_component(actor)
    if component is None:
        if action == "spawned":
            ue.actors().destroy_actor(actor)
        ue.warn("could not add an instanced mesh component for %s, so each slot is an actor of its own" % label)
        return place_each(ctx, item, asset, ours, parent, tag, kept)
    if asset is not None and ue.try_get(component, "static_mesh") is None:
        component.set_static_mesh(asset)
    component.clear_instances()
    for _, (location, rotation, scale) in item["placements"]:
        component.add_instance(transform_of(location, rotation, scale), False)
    apply_cull(component, item.get("cull"))
    kept.add(label)
    attach(actor, parent)
    ctx.result.actor(label, item["path"], action)
    return len(item["placements"])


# Makes or keeps one actor for each slot of a mesh, named <label>_<id or number>.
def place_each(ctx, item, asset, ours, parent, tag, kept):
    for number, (slot_id, transform) in enumerate(item["placements"], 1):
        label = "%s_%s" % (item["label"], slot_id or "%03d" % number)
        actor = find_label(ours, label)
        action = "kept"
        if actor is None:
            actor = spawn_slot(ctx, label, tag, transform)
            action = "spawned"
        fill_mesh(actor, asset)
        apply_actor_cull(actor, item.get("cull"))
        kept.add(label)
        attach(actor, parent)
        ctx.result.actor(label, item["path"], action)
    return len(item["placements"])


# Makes or keeps the actor of one Plynth-made parts mesh, at the origin, as the level step does for the shell.
def place_part_mesh(ctx, entry, asset, ours, parent, tag, kept):
    label = entry["label"]
    actor = find_label(ours, label)
    action = "kept"
    if actor is None:
        actor = ue.actors().spawn_actor_from_object(asset, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
        if actor is None:
            raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
        actor.set_actor_label(label)
        actor.set_editor_property("tags", [unreal.Name(tag)])
        spawn_folder(ctx, actor)
        action = "spawned"
    kept.add(label)
    attach(actor, parent)
    ctx.result.actor(label, entry["path"], action)
