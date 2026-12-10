import unreal

from .. import placements_file, ue
from ..errors import LinkError
from ..registry import step
from .level import PLACEMENT_TAG, attach, has_tag, spawn_folder, transaction


# Puts every repeated mesh in the level once for each group that uses it: one actor named <group actor>_<mesh
# without SM_> with one instanced static mesh component holding every placement, attached to the group's actor.
# An actor that is already there stays where the user left it; only its placements are written again. Where
# this engine will not add the component from Python, each placement is an actor of its own instead.
@step("placements", 105, "level_failed", applies=lambda ctx: ctx.job["level"]["place_actors"])
def run(ctx):
    tag = ctx.job["level"]["tag"]
    planned = plan(ctx)
    with transaction("Plynth: place instances of %s" % ctx.building):
        ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)
                and has_tag(actor, PLACEMENT_TAG)]
        parents = dict((actor.get_actor_label(), actor) for actor in ue.actors().get_all_level_actors()
                       if has_tag(actor, tag) and not has_tag(actor, PLACEMENT_TAG))
        kept = set()
        total = 0
        for item in planned:
            asset = ue.load(item["path"])
            if asset is None:
                raise LinkError("level_failed", "The mesh %s is missing, so its copies could not be placed."
                                % item["path"])
            made = place_item(ctx, item, asset, ours, parents.get(item["parent"]), tag, kept)
            total += made
        for actor in ours:
            if actor.get_actor_label() not in kept:
                label = actor.get_actor_label()
                ue.actors().destroy_actor(actor)
                ctx.result.actor(label, "", "removed")
        ctx.result.instances = total


# Works out what the level should hold for the placements file: for each group and mesh, the actor's label, the
# label of the group's actor it hangs from, the mesh and the transforms in Unreal's frame. A placement whose
# group is not one of the job's groups goes to the first group's actor.
def plan(ctx):
    doc = ctx.instance_doc
    if doc is None:
        return []
    actors = dict((mesh["group"], mesh["actor"]) for mesh in ctx.job["meshes"])
    first = ctx.job["meshes"][0]["actor"]
    found = {}
    order = []
    for mesh in doc["meshes"]:
        for placement in mesh["placements"]:
            owner = actors.get(placement["group"], first)
            key = (owner, mesh["mesh"])
            if key not in found:
                found[key] = {"label": "%s_%s" % (owner, placements_file.short_name(mesh["mesh"])), "parent": owner,
                              "mesh": mesh["mesh"], "path": ctx.mesh_path(mesh["mesh"]), "transforms": [],
                              "cull": mesh.get("cull_distance")}
                order.append(key)
            found[key]["transforms"].append(placements_file.to_unreal(placement["matrix"]))
    return [found[key] for key in order]


# Makes or updates the actor or actors for one planned item. Returns how many copies it put in the level.
def place_item(ctx, item, asset, ours, parent, tag, kept):
    actor = next((candidate for candidate in ours if candidate.get_actor_label() == item["label"]), None)
    action = "kept"
    if actor is None:
        actor = spawn_empty(ctx, item["label"], tag)
        action = "spawned"
    component = instance_component(actor)
    if component is None:
        if action == "spawned":
            ue.actors().destroy_actor(actor)
        ue.warn("could not add an instanced mesh component for %s, so each copy is an actor of its own"
                % item["label"])
        return place_singly(ctx, item, asset, ours, parent, tag, kept)
    component.set_static_mesh(asset)
    component.clear_instances()
    for location, rotation, scale in item["transforms"]:
        component.add_instance(transform_of(location, rotation, scale), False)
    apply_cull(component, item.get("cull"))
    kept.add(item["label"])
    attach(actor, parent)
    ctx.result.actor(item["label"], item["path"], action)
    return len(item["transforms"])


# Sets the distance, in metres in the file and centimetres in the engine, beyond which the instances stop drawing
# (issue 258). Without a distance a component that holds one from an earlier send gets it taken off again.
def apply_cull(component, metres):
    if metres:
        ue.try_set_if_changed(component, "instance_end_cull_distance", int(round(metres * 100.0)))
    elif ue.try_get(component, "instance_end_cull_distance", 0):
        ue.try_set_if_changed(component, "instance_end_cull_distance", 0)


# Sets the same distance on a single mesh actor's static mesh component (its "max draw distance").
def apply_actor_cull(actor, metres):
    component = ue.try_get(actor, "static_mesh_component")
    if component is None:
        return
    if metres:
        ue.try_set_if_changed(component, "ld_max_draw_distance", float(round(metres * 100.0)))
    elif ue.try_get(component, "ld_max_draw_distance", 0.0):
        ue.try_set_if_changed(component, "ld_max_draw_distance", 0.0)


# Places each copy as an actor of its own, named <label>_<number>, in the world place the converted matrix gives.
def place_singly(ctx, item, asset, ours, parent, tag, kept):
    for number, (location, rotation, scale) in enumerate(item["transforms"], 1):
        label = "%s_%03d" % (item["label"], number)
        actor = next((candidate for candidate in ours if candidate.get_actor_label() == label), None)
        action = "kept"
        if actor is None:
            actor = ue.actors().spawn_actor_from_object(asset, unreal.Vector(*location), unreal.Rotator(
                rotation[2], rotation[0], rotation[1]))
            if actor is None:
                raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
            actor.set_actor_label(label)
            actor.set_actor_scale3d(unreal.Vector(*scale))
            mark(ctx, actor, tag)
            action = "spawned"
        apply_actor_cull(actor, item.get("cull"))
        kept.add(label)
        attach(actor, parent)
        ctx.result.actor(label, item["path"], action)
    return len(item["transforms"])


# Returns the transform of a placement from its location, its (pitch, yaw, roll) and its scale.
def transform_of(location, rotation, scale):
    return unreal.Transform(unreal.Vector(*location), unreal.Rotator(rotation[2], rotation[0], rotation[1]),
                            unreal.Vector(*scale))


# Gives an actor the building's tag, the placement tag and the building's outliner folder.
def mark(ctx, actor, tag):
    actor.set_editor_property("tags", [unreal.Name(tag), unreal.Name(PLACEMENT_TAG)])
    spawn_folder(ctx, actor)


# Places a new actor with no mesh at the origin, with the label and its tags.
def spawn_empty(ctx, label, tag):
    actor = ue.actors().spawn_actor_from_class(unreal.Actor, unreal.Vector(0.0, 0.0, 0.0),
                                               unreal.Rotator(0.0, 0.0, 0.0))
    if actor is None:
        raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
    actor.set_actor_label(label)
    mark(ctx, actor, tag)
    return actor


# Returns the actor's instanced static mesh component, adding one when it has none. Returns None when this
# engine does not let Python add one.
def instance_component(actor):
    existing = find_component(actor)
    if existing is not None:
        return existing
    try:
        subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
        root = subsystem.k2_gather_subobject_data_for_instance(actor)[0]
        params = unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.InstancedStaticMeshComponent,
                                              blueprint_context=None)
        subsystem.add_new_subobject(params)
    except Exception as error:
        ue.warn("adding a component to %s did not work: %s" % (actor.get_actor_label(), error))
        return None
    return find_component(actor)


# Returns the instanced static mesh component of an actor, or None.
def find_component(actor):
    try:
        found = actor.get_components_by_class(unreal.InstancedStaticMeshComponent)
    except Exception:
        return None
    return found[0] if found else None
