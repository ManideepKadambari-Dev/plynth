import unreal

from . import blueprint_plan as bp
from . import component_state
from . import game_classes as gc
from . import ies_profiles, ue
from .errors import LinkError

# The engine class of each class key of blueprint_plan.
CLASS_NAMES = {"mesh": "StaticMeshComponent", "instanced": "InstancedStaticMeshComponent",
               "child": "ChildActorComponent", "light_point": "PointLightComponent",
               "light_spot": "SpotLightComponent", "light_rect": "RectLightComponent",
               "spline": "SplineComponent", "marker": "ArrowComponent", "root": "SceneComponent",
               "holder": "ChildActorComponent"}

LIB = None
# The end cull distance of an instanced component that only has a nearest distance, in centimetres: Unreal applies an
# instance's nearest distance only when it also has an end, so the end lies farther than any level reaches.
NO_END_CM = 2000000000


# Returns the engine's subobject data library, which reads a component handle.
def library():
    global LIB
    if LIB is None:
        LIB = unreal.SubobjectDataBlueprintFunctionLibrary
    return LIB


# Returns the subobject subsystem that adds, renames and removes a Blueprint's components.
def subsystem():
    return unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)


# Returns the engine class of a class key. The light switch, the near openings and the near lights components are
# Plynth's own component classes.
def engine_class(key):
    if key in ("switch", "openings", bp.NEAR_OPENINGS_KEY, "near_lights"):
        key = "openings" if key == bp.NEAR_OPENINGS_KEY else key
        found = unreal.EditorAssetLibrary.load_blueprint_class(gc.class_path(key))
        if found is None:
            what = {"switch": "light switch", "openings": "near openings", "near_lights": "near lights"}[key]
            raise LinkError("level_failed", "The %s class %s is missing." % (what, gc.class_path(key)))
        return found
    return getattr(unreal, CLASS_NAMES[key])


# Returns the component template a handle stands for.
def template_of(handle):
    data = library().get_data(handle)
    return library().get_object(data)


# Returns the variable name of the component a handle stands for.
def name_of(handle):
    return str(library().get_variable_name(library().get_data(handle)))


# Returns the Blueprint's components as (actor root handle, {name: (handle, template)}).
def read(blueprint):
    handles = list(subsystem().k2_gather_subobject_data_for_blueprint(blueprint))
    if not handles:
        raise LinkError("level_failed", "The parts of the Blueprint %s could not be read." % blueprint.get_name())
    found = {}
    for handle in handles[1:]:
        template = template_of(handle)
        if template is not None:
            found[name_of(handle)] = (handle, template)
    return handles[0], found


# Returns the lower case names of the Blueprint's components, without looking at the components themselves.
def names(blueprint):
    handles = list(subsystem().k2_gather_subobject_data_for_blueprint(blueprint))
    return set(name_of(handle).lower() for handle in handles[1:])


# Returns what Plynth noted on each component, the form blueprint_plan.diff takes.
def notes(found):
    return dict((name, bp.read_tags(ue.try_get(template, "component_tags", []))) for name, (_, template)
                in found.items())


# Adds a component of a class key under the parent handle with the name. Returns (handle, template).
def add(blueprint, parent, key, name):
    params = unreal.AddNewSubobjectParams(parent_handle=parent, new_class=engine_class(key),
                                          blueprint_context=blueprint)
    handle, reason = subsystem().add_new_subobject(params)
    is_valid = getattr(library(), "is_handle_valid", None)
    if handle is None or (is_valid is not None and not is_valid(handle)):
        raise LinkError("level_failed", "The component %s could not be added to %s: %s"
                        % (name, blueprint.get_name(), reason))
    if subsystem().rename_subobject(handle, unreal.Text(name)) is False:
        ue.warn("Unreal did not take the name %s for a new part of %s" % (name, blueprint.get_name()))
    return handle, template_of(handle)


# Removes a component from the Blueprint. Returns True when it is gone.
def remove(blueprint, context, handle):
    return subsystem().delete_subobject(context, handle, blueprint) >= 1


# Returns the root scene component Plynth's components hang from, adding it the first time, and whether its mobility
# changed. The root is static when the parts that hang from it may be (a static part cannot hang from a movable
# root); moving pieces and lights under it stay movable.
def root(blueprint, actor_root, found, static=False):
    if bp.ROOT in found:
        handle, template = found[bp.ROOT]
    else:
        handle, template = add(blueprint, actor_root, "root", bp.ROOT)
        ue.try_set(template, "component_tags", [unreal.Name(bp.MADE_TAG), unreal.Name(bp.CLASS_PREFIX + "root")])
    return handle, set_mobility(template, "static" if static else "movable")


# Sets the mobility of a template by name, static or movable. Returns True when it changed.
def set_mobility(template, name):
    wanted = ue.enum_value("ComponentMobility", name.upper())
    if wanted is None or ue.try_get(template, "mobility") == wanted:
        return False
    return ue.try_set(template, "mobility", wanted)


# Returns an engine transform of a blueprint_plan transform.
def engine_transform(t):
    pitch, yaw, roll = t["rotation"]
    return unreal.Transform(unreal.Vector(*t["location"]), unreal.Rotator(roll, pitch, yaw), unreal.Vector(*t["scale"]))


# Puts a template where the spec's transform says, relative to its parent.
def place(template, t):
    pitch, yaw, roll = t["rotation"]
    ue.try_set(template, "relative_location", unreal.Vector(*t["location"]))
    ue.try_set(template, "relative_rotation", unreal.Rotator(roll, pitch, yaw))
    ue.try_set(template, "relative_scale3d", unreal.Vector(*t["scale"]))


# Loads a mesh for a component, or fails the send when it is missing.
def load_mesh(path, name):
    if path is None:
        return None
    mesh = ue.load(path)
    if mesh is None:
        raise LinkError("level_failed", "The mesh %s is missing, so the component %s could not show it." % (path, name))
    return mesh


# Returns the material instances of material keys, in slot order. A key without a made instance leaves its slot
# to the mesh's own material.
def materials(ctx, keys):
    return [ctx.instances.get(key) if key else None for key in keys]


# Writes everything a spec holds into its template: the place, the tags and what its kind carries.
def write(ctx, template, item):
    values = item["values"]
    if item["kind"] not in ("switch", "openings", "near_lights"):  # these have no place of their own
        place(template, values["transform"])
    ue.try_set(template, "component_tags", [unreal.Name(tag) for tag in bp.spec_tags(item)])
    kind = item["kind"]
    if kind == "mesh":
        write_mesh(ctx, template, item)
        write_draw(template, values)
        write_looks(template, values, False)
        write_hlod(template, values)
    elif kind == "instanced":
        write_mesh(ctx, template, item)
        write_instances(template, values["instances"], values.get("instance_data"))
        write_draw(template, values)
        write_looks(template, values, True)
        write_hlod(template, values)
    elif kind == "child":
        write_child(ctx, template, item)
    elif kind == "light":
        write_light(template, values)
    elif kind == "spline":
        write_spline(template, values)
    elif kind == "openings":
        write_openings(template, values.get("data") or {})
    elif kind == "near_lights":
        write_near_lights(template, values.get("data") or {})


# A value a template lacks, told apart from a value that is None.
MISSING = object()


# Returns the values of a template that a user may change and a send keeps (component_state.GUARDED), as name to
# value. A value its class does not have is left out.
def snapshot(template):
    found = {}
    for name in component_state.GUARDED:
        value = ue.try_get(template, name, MISSING)
        if value is not MISSING:
            found[name] = value
    return found


# Writes a spec into its template like write, but keeps every value the user changed since Plynth last wrote it
# (issue 289): last holds the fingerprints Plynth noted then, None for none. before, the values to compare, defaults to
# the template's own; a component made again under another class passes the old one's. skip lists values never kept.
# Returns (the fingerprints to note, the names of the values kept).
def guarded_write(ctx, template, item, last, before=None, skip=()):
    before = snapshot(template) if before is None else before
    write(ctx, template, item)
    after = snapshot(template)
    before = component_state.without_lost_materials(before, after)
    kept, wrote = component_state.decide(before, after, last, skip)
    for name in kept:
        ue.try_set(template, name, before[name])
    return wrote, kept


# Sets the mesh and the material overrides of a mesh or instanced mesh template. Materials given with slot names go
# on the mesh's slots of those names, wherever they are in its list; without names they go in slot order.
def write_mesh(ctx, template, item):
    mesh = load_mesh(item["values"].get("mesh"), item["name"])
    ue.try_set(template, "static_mesh", mesh)
    keys = item["values"].get("materials") or []
    names = item["values"].get("slots")
    if names and mesh is not None:
        keys = keys_by_slot(mesh_slot_names(mesh), names, keys)
    ue.try_set(template, "override_materials", materials(ctx, keys))


# Sets how a mesh template draws: static when the plan says the part never moves, and no shadow for a small prop. A
# template the plan says nothing about is movable and casts shadows, as the engine makes it. Its shadow stays cached
# until it moves (Rigid): no Plynth material moves its points, so nothing else can change it. A small glowing piece
# such as a bulb lights its room in Lumen when the plan says so.
def write_draw(template, values):
    set_mobility(template, values.get("mobility") or "movable")
    ue.try_set(template, "cast_shadow", bool(values.get("cast_shadow", True)))
    write_hidden(template, values)
    rigid = ue.enum_value("ShadowCacheInvalidationBehavior", SHADOW_CACHE)
    if rigid is not None:
        ue.try_set(template, "shadow_cache_invalidation_behavior", rigid)
    if "emissive_light_source" in values:
        ue.try_set(template, "emissive_light_source", bool(values["emissive_light_source"]))
    write_pieces(template, values)


# Hides a mesh component for good when the plan says hidden, so it keeps only its collision: never drawn in the game
# and not shown in the editor, whatever turns its visibility on later. A template hidden before is shown again.
def write_hidden(template, values):
    hidden = bool(values.get("hidden"))
    if hidden or ue.try_get(template, "hidden_in_game", False):
        ue.try_set(template, "hidden_in_game", hidden)
        ue.try_set(template, "visible", not hidden)


# The engine's switches of a mesh component that the plan's piece values set (issue 274), as (value key, property,
# value when the plan sets it, the engine's default).
PIECE_SWITCHES = (("distance_field", "affect_distance_field_lighting", False, True),)
# Switches 0.5.5 set on glass and small pieces that do not stop the engine's occlusion queries (issue 278), as
# (property, the value 0.5.5 set, the engine's default). A template that still holds the old value goes back.
RETIRED_SWITCHES = (("treat_as_background_for_occlusion", True, False), ("use_as_occluder", False, True))


# Sets what a small prop skips: Lumen's distance fields and collision. A switch the plan no longer sets goes back to
# the engine's default, as does a switch of 0.5.5 that did nothing, and a switch this engine lacks is left with a
# warning.
def write_pieces(template, values):
    for key, name, wanted, default in PIECE_SWITCHES:
        if key in values:
            set_switch(template, name, wanted)
        elif ue.try_get(template, name, default) != default:
            set_switch(template, name, default)
    for name, old, default in RETIRED_SWITCHES:
        if ue.try_get(template, name, default) == old:
            ue.try_set(template, name, default)
    if values.get("far"):
        return
    none = ue.enum_value("CollisionEnabled", "NO_COLLISION")
    if values.get("collision") is False:
        set_collision(template, False)
    elif none is not None and collision_of(template) == none:
        set_collision(template, True)


# Sets a switch of a mesh component when this engine has it. Returns False, with a warning, when it has not.
def set_switch(template, name, value):
    try:
        template.get_editor_property(name)
    except Exception:
        ue.warn("this Unreal Engine has no mesh component setting %s, so %s keeps the engine's own" % (
            name, template.get_name() if hasattr(template, "get_name") else "a component"))
        return False
    return ue.try_set(template, name, value)


# Returns how a component collides, or None when this engine does not say.
def collision_of(template):
    return ue.try_call(template, "get_collision_enabled")


# Turns a component's collision off, or back to the engine's default of queries and physics. Returns False, with a
# warning, when this engine gives no way to.
def set_collision(template, enabled):
    wanted = ue.enum_value("CollisionEnabled", "QUERY_AND_PHYSICS" if enabled else "NO_COLLISION")
    setter = getattr(template, "set_collision_enabled", None)
    if wanted is None or setter is None:
        ue.warn("this Unreal Engine gives no set_collision_enabled for %s, so its collision stays" % (
            template.get_name() if hasattr(template, "get_name") else "a component"))
        return False
    try:
        setter(wanted)
    except Exception as error:
        ue.warn("could not set the collision of %s: %s" % (template.get_name(), error))
        return False
    return True


# Sets how far a mesh component draws. A single mesh takes its nearest and farthest draw distance, an instanced one the
# distances each instance draws between; no value takes an earlier distance away. The far version of the building, one
# instance, draws only beyond its swap distance and takes no part in the lighting of the building near by.
def write_distances(template, values, instanced):
    farthest = values.get("max_draw_cm")
    if instanced:
        nearest = int(round(float(values.get("min_draw_cm") or 0.0)))
        end = int(round(farthest)) if farthest else (NO_END_CM if nearest else 0)
        ue.try_set(template, "instance_min_draw_distance", nearest)
        ue.try_set(template, "instance_end_cull_distance", end)
        # The component's own nearest distance too (issue 282): with it at 0 the far version drew at every distance.
        if values.get("far"):
            ue.try_set(template, "min_draw_distance", float(nearest))
    else:
        ue.try_set(template, "ld_max_draw_distance", float(farthest or 0.0))
        ue.try_set(template, "min_draw_distance", float(values.get("min_draw_cm") or 0.0))
    if values.get("far"):
        write_far_switches(template)


# The switches of the far version (issue 282), as (property, value): it sits inside the building, so a shadow, a
# distance field, Lumen's light or ray tracing from it would show as dark blocks in the rooms, whatever its distance.
FAR_SWITCHES = (("cast_shadow", False), ("cast_hidden_shadow", False), ("affect_distance_field_lighting", False),
                ("affect_dynamic_indirect_lighting", False), ("visible_in_ray_tracing", False))


# Turns off on the far version everything that reaches the building near by: shadows, distance field and Lumen light,
# ray tracing and collision. A switch this engine lacks is left as it is.
def write_far_switches(template):
    for name, value in FAR_SWITCHES:
        ue.try_set(template, name, value)
    set_collision(template, False)


# Returns the nearest distance in centimetres a mesh template draws from: the larger of its own and its instances'.
def nearest_of(template):
    found = [ue.try_get(template, name, 0) for name in ("min_draw_distance", "instance_min_draw_distance")]
    return max([float(value) for value in found if isinstance(value, (int, float))] or [0.0])


# Returns the farthest distance in centimetres a mesh template draws to, 0 when it has no end: the nearer of its own
# and its instances' end.
def farthest_of(template):
    found = [ue.try_get(template, name, 0) for name in ("ld_max_draw_distance", "instance_end_cull_distance")]
    ends = [float(value) for value in found if isinstance(value, (int, float)) and float(value) > 0.0]
    return min(ends) if ends else 0.0


# Returns the slot names of a mesh in its own order.
def mesh_slot_names(mesh):
    return [str(slot.get_editor_property("material_slot_name")) for slot in ue.try_get(mesh, "static_materials", [])]


# Returns material keys in the order of the mesh's slots, from keys given for slot names. A slot the names do not
# list, or one with an empty key, keeps the mesh's own material.
def keys_by_slot(mesh_slots, names, keys):
    given = dict(zip(names, keys))
    out = [given.get(name, "") for name in mesh_slots]
    while out and not out[-1]:
        out.pop()
    return out


# Writes the instances of an instanced mesh template. The template must not be editable in placed copies, or each
# placed copy keeps the instances it had and never shows a later change (issue 237).
def write_instances(template, instances, instance_data=None):
    ue.try_set(template, "editable_when_inherited", False)
    template.clear_instances()
    floats = max([len(data) for data in instance_data or []] or [0])
    ue.try_set(template, "num_custom_data_floats", floats)
    if instances:
        template.add_instances([engine_transform(t) for t in instances], False)
    for index, data in enumerate(instance_data or []):
        for slot, value in enumerate(data):
            template.set_custom_data_value(index, slot, float(value), False)


# Writes the looks of a mesh or instanced template: its custom primitive data (issue 245, all zero length when the
# Blueprint has no variation) and the distances it shows between in centimetres (issue 253), 0 for no limit. An
# instanced template culls by instance, so its distances go on the instance cull range.
def write_looks(template, values, instanced):
    set_custom_data(template, values.get("custom_data") or [])
    if "min_distance" not in values and "max_distance" not in values:
        write_distances(template, values, instanced)
        return
    near = float(values.get("min_distance") or 0.0)
    far = float(values.get("max_distance") or 0.0)
    if instanced:
        # The start cull distance only says where the fade to the end begins, so a far glass twin set there drew up
        # close (issue 283); the nearest distance of each instance is the instance min draw distance. One instance
        # also takes the component's own, which measures from the same place.
        end = int(round(far)) if far else (NO_END_CM if near else 0)
        ue.try_set(template, "instance_start_cull_distance", 0)
        ue.try_set(template, "instance_min_draw_distance", int(round(near)))
        ue.try_set(template, "instance_end_cull_distance", end)
        if instance_count(template, values) <= 1:
            ue.try_set(template, "min_draw_distance", near)
    else:
        ue.try_set(template, "min_draw_distance", near)
        ue.try_set(template, "ld_max_draw_distance", far)


# Returns how many instances an instanced template shows: the plan's when it gives them, else the template's own.
def instance_count(template, values):
    if "instances" in values:
        return len(values["instances"] or [])
    return int(ue.try_call(template, "get_instance_count") or 0)


# Sets the custom primitive data of a component or template to a list of numbers. Returns True when it was set.
def set_custom_data(component, data):
    numbers = [float(value) for value in data]
    try:
        found = ue.try_get(component, "custom_primitive_data")
        if found is None:
            found = unreal.CustomPrimitiveData()
        found.set_editor_property("data", numbers)
        component.set_editor_property("custom_primitive_data", found)
        return True
    except Exception as error:
        first = error
    try:
        for index, value in enumerate(numbers):
            component.set_custom_primitive_data_float(index, value)
        return True
    except Exception as error:
        name = component.get_name() if hasattr(component, "get_name") else "a component"
        ue.warn("could not set the custom primitive data of %s: %s; %s" % (name, first, error))
        return False


# Sets the custom primitive data of a component of a placed copy, kept in the level as that copy's own values. The
# engine's setter of the default data marks the change on the copy; a whole struct set on a copy is put back from
# the Blueprint when the copy is rebuilt. Only the numbers given change. Returns True when every value reads back.
def set_copy_custom_data(component, data):
    numbers = [float(value) for value in data]
    try:
        component.modify()
    except Exception:
        pass
    try:
        for index, value in enumerate(numbers):
            component.set_default_custom_primitive_data_float(index, value)
    except Exception as error:
        ue.warn("could not set the copy's custom primitive data: %s" % error)
        return set_custom_data(component, numbers + custom_data_of(component)[len(numbers):])
    found = custom_data_of(component)
    return len(found) >= len(numbers) and all(abs(a - b) < 1e-4 for a, b in zip(found, numbers))


# Returns the custom primitive data of a component or template as a list of numbers, empty when it has none.
def custom_data_of(component):
    found = ue.try_get(component, "custom_primitive_data")
    if found is None:
        return []
    return [float(value) for value in ue.try_get(found, "data", []) or []]


# Sets the class a child actor template makes. Only the property reaches placed copies at once: the engine's
# set_child_actor_class call leaves placed copies on the old class (issue 237).
def write_child(ctx, template, item):
    path = item["values"]["actor_class"]
    actor_class = None
    try:
        actor_class = unreal.EditorAssetLibrary.load_blueprint_class(path)
    except Exception:
        actor_class = None
    if actor_class is None:
        actor_class = unreal.load_class(None, path) if hasattr(unreal, "load_class") else None
    if actor_class is None:
        raise LinkError("level_failed", "The class %s for %s could not be loaded." % (path, item["name"]))
    template.set_editor_property("child_actor_class", actor_class)
    write_child_data(template, item["values"].get("data") or {})
    write_leaf_distance(ctx, template, item)
    write_hlod(ue.try_get(template, "child_actor_template"), item["values"])


# The property names the engine versions use for taking a component or actor into HLOD generation, newest first.
HLOD_PROPERTIES = ("enable_auto_lod_generation", "include_in_hlod", "is_hlod_relevant")
# The tag a user's own door or window class puts on the component that is its leaf.
LEAF_TAG = gc.LEAF_TAG
# How the shadow of every mesh component Plynth makes is kept: cached until the component moves.
SHADOW_CACHE = "RIGID"


# Sets the first of the names that the object has to the value. Returns True when one was set.
def set_first(obj, names, value):
    if obj is None:
        return False
    for name in names:
        try:
            obj.get_editor_property(name)
        except Exception:
            continue
        return ue.try_set(obj, name, value)
    return False


# Says whether the template goes into the HLOD mesh: the far version does, every other component does not, so the
# merged mesh is the far version alone. A spec without the value is left as it is.
def write_hlod(template, values):
    if "hlod" not in values or template is None:
        return
    if not set_first(template, HLOD_PROPERTIES, bool(values["hlod"])):
        ue.warn("could not set whether %s goes into the HLOD mesh: this engine has none of %s"
                % (template.get_name(), ", ".join(HLOD_PROPERTIES)))


# Returns the leaf component of a door or window copy: the one tagged PlynthLeaf, or for Plynth's own class the one
# named Leaf.
def leaf_of(actor, own_class):
    found = ue.try_call(actor, "get_components_by_class", unreal.StaticMeshComponent) or []
    for component in found:
        if any(str(tag) == LEAF_TAG for tag in ue.try_get(component, "component_tags", [])):
            return component
    if own_class:
        for component in found:
            if str(component.get_name()) == gc.LEAF:
                return component
    return None


# Gives the leaf of a door or window the far version's swap distance, on the copy its child actor component makes and
# never on the class the other copies share. A user's class without a tagged leaf gets a note instead.
def write_leaf_distance(ctx, template, item):
    values = item["values"]
    if "leaf_max_draw_cm" not in values:
        return
    actor = ue.try_get(template, "child_actor_template")
    own = values["actor_class"] in (gc.class_path("door"), gc.class_path("window"))
    leaf = leaf_of(actor, own) if actor is not None else None
    if leaf is None:
        ctx.result.note("The leaf of %s has no %s component, so it keeps showing beyond the far swap distance. Tag the "
                        "leaf component of your class %s to hide it there."
                        % (item["name"], LEAF_TAG, values["actor_class"].rsplit("/", 1)[-1]))
        return
    ue.try_set(leaf, "ld_max_draw_distance", float(values["leaf_max_draw_cm"]))


# Sets the values of the near openings component: its distances, how often it looks, the holder class and, for each
# door and window, its holder component, its still leaf and its opening.
def write_openings(template, data):
    for name, value in sorted(data.items()):
        if name == "HolderClass":
            found = unreal.EditorAssetLibrary.load_blueprint_class(value)
            if found is None:
                raise LinkError("level_failed", "The Blueprint %s of the doors and windows near the player could not "
                                "be loaded." % value)
            value = found
        elif name in ("Holders", "Leaves", "Openings"):
            value = [unreal.Name(text) for text in value]
        else:
            value = float(value)
        try:
            template.set_editor_property(name, value)
        except Exception as error:
            raise LinkError("level_failed", "The near openings component could not take %s: %s" % (name, error))


# Sets the values of the near lights component: the distances at which the building's lights show and hide, how
# often it looks, and the rooms of the room switch (room_lights.data), each a list of names, whole numbers, numbers or
# switches.
def write_near_lights(template, data):
    lists = {"RoomIds": unreal.Name, "RoomTags": unreal.Name, "RoomWords": int, "RoomBits": float, "RoomForced": bool}
    for name, value in sorted(data.items()):
        value = [lists[name](part) for part in value] if name in lists else float(value)
        try:
            template.set_editor_property(name, value)
        except Exception as error:
            raise LinkError("level_failed", "The near lights component could not take %s: %s" % (name, error))


# Sets the values a door, window or light carries on the copy its child actor component makes: the leaf mesh, the
# open angle, the rooms and the like. A value the class has no variable for is left out, so a user's own class
# gets only what it asks for.
def write_child_data(template, data):
    if not data:
        return
    actor = ue.try_get(template, "child_actor_template")
    if actor is None:
        ue.warn("the child actor of %s has no template, so its values were not set" % template.get_name())
        return
    for name, value in sorted(data.items()):
        try:
            actor.get_editor_property(name)
        except Exception:
            continue
        if name == "LeafMesh":
            value = load_mesh(value, template.get_name())
        elif name == "LightColor":
            value = unreal.LinearColor(*value)
        elif name in ("Opening", "RoomFront", "RoomBack", "Room"):
            value = unreal.Name(value)
        try:
            actor.set_editor_property(name, value)
        except Exception as error:
            ue.warn("could not set %s on the child actor of %s: %s" % (name, template.get_name(), error))


# Sets a light template's brightness in lumens, reach, colour, shadows, the distance it fades out at, and its cone or
# size and the size of its bulb. Lights move, so the building needs no light build.
def write_light(template, values):
    mobility = ue.enum_value("ComponentMobility", "MOVABLE")
    if mobility is not None:
        ue.try_set(template, "mobility", mobility)
    units = ue.enum_value("LightUnits", "LUMENS")
    if units is not None:
        ue.try_set(template, "intensity_units", units)
    ue.try_set(template, "intensity", float(values["lumens"]))
    ue.try_set(template, "attenuation_radius", float(values["radius"]))
    ue.try_set(template, "cast_shadows", bool(values["shadows"]))
    ue.try_set(template, "max_draw_distance", float(values.get("max_draw_cm") or 0.0))
    ue.try_set(template, "max_distance_fade_range", float(values.get("fade_cm") or 0.0))
    red, green, blue = values["color"]
    try:
        template.set_light_color(unreal.LinearColor(red, green, blue, 1.0), True)
    except Exception as error:
        ue.warn("could not set the colour of a light: %s" % error)
    if values["light"] in ("point", "spot"):
        ue.try_set(template, "source_radius", float(values.get("source_radius") or 0.0))
        ue.try_set(template, "soft_source_radius", float(values.get("soft_source_radius") or 0.0))
        ue.try_set(template, "source_length", float(values.get("source_length") or 0.0))
    if values["light"] == "spot":
        ue.try_set(template, "outer_cone_angle", float(values["outer"]))
        ue.try_set(template, "inner_cone_angle", float(values["inner"]))
    elif values["light"] == "rect":
        ue.try_set(template, "source_width", float(values["width"]))
        ue.try_set(template, "source_height", float(values["height"]))
    ies_profiles.write(template, values)


# Sets the points of a spline template, in its own space, and whether it closes.
def write_spline(template, values):
    points = [unreal.Vector(*point) for point in values["points"]]
    space = ue.enum_value("SplineCoordinateSpace", "LOCAL")
    template.set_spline_points(points, space, True)
    template.set_closed_loop(bool(values.get("closed", True)), True)


# Returns the parts of every placed copy of a Blueprint in the open level, each copy as name to component.
def placed(blueprint):
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint)
    return [dict((part.get_name(), part) for part in actor.get_components_by_class(unreal.SceneComponent))
            for actor in ue.actors().get_all_level_actors() if actor.get_class() == actor_class]
