"""Checks whether editor Python in Unreal 5.8 can make one Blueprint per building and update it later.

Run it three times in a fresh editor each time, with SPIKE_PHASE set to create, update and verify, and SPIKE_OUT set
to a results file. Each phase appends PASS or FAIL lines to the results file and prints them to the log.
SPIKE_DOOR_MODE picks how the door's child class is changed (property or setter), SPIKE_SAVE_LEVEL=1 saves the
levels again after the update. The TilesPlain component keeps the default inherit setting on purpose: its lines
show that placed copies keep their own instance list unless editable_when_inherited is off.
"""

import json
import os
import time
import traceback

import unreal

FOLDER = "/Game/Spike"
BUILDING = "BP_SpikeBuilding"
BUILDING_BIG = "BP_SpikeBuildingBig"
CHILD = "BP_SpikeChild"
CHILD_TWO = "BP_SpikeChildTwo"
LEVEL = FOLDER + "/L_Spike"
LEVEL_BIG = FOLDER + "/L_SpikeBig"
CUBE = "/Engine/BasicShapes/Cube.Cube"
SPHERE = "/Engine/BasicShapes/Sphere.Sphere"
CYLINDER = "/Engine/BasicShapes/Cylinder.Cylinder"
CONE = "/Engine/BasicShapes/Cone.Cone"
GRID_MATERIAL = "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"
SHAPE_MATERIAL = "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"
SMALL = 1000
BIG = 10000
PLAIN = 10
MOVE = 500.0

LIB = unreal.SubobjectDataBlueprintFunctionLibrary
RESULTS = []


# Records one check as PASS or FAIL and prints it.
def check(name, ok, note=""):
    line = "%s  %s  %s" % ("PASS" if ok else "FAIL", name, note)
    RESULTS.append({"phase": os.environ.get("SPIKE_PHASE", ""), "name": name, "ok": bool(ok), "note": str(note)})
    unreal.log("SPIKE " + line)
    return ok


# Records a timing in seconds.
def timing(name, seconds):
    RESULTS.append({"phase": os.environ.get("SPIKE_PHASE", ""), "name": name, "timing": round(seconds, 3)})
    unreal.log("SPIKE TIME  %s  %.3f s" % (name, seconds))


# Runs a step, records a FAIL with the error when it raises, and returns its result.
def guarded(name, step, *args):
    try:
        return step(*args)
    except Exception as error:
        check(name, False, "raised %s: %s" % (type(error).__name__, error))
        unreal.log_warning(traceback.format_exc())
        return None


# Returns the subobject subsystem.
def subobjects():
    return unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)


# Returns a list of engine transforms in a square grid, lifted by the height.
def grid(count, height=0.0):
    side = max(1, int(count ** 0.5 + 0.999))
    out = []
    for i in range(count):
        x = (i % side) * 120.0
        y = (i // side) * 120.0
        out.append(unreal.Transform(unreal.Vector(x, y, height), unreal.Rotator(0.0, 0.0, 0.0),
                                    unreal.Vector(0.5, 0.5, 0.5)))
    return out


# Makes an empty Blueprint with an Actor parent, replacing an old one of the same name.
def new_blueprint(name):
    path = FOLDER + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.EditorAssetLibrary.delete_asset(path)
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.Actor)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    blueprint = tools.create_asset(name, FOLDER, unreal.Blueprint, factory)
    if blueprint is None:
        raise RuntimeError("create_asset returned None for %s" % name)
    return blueprint


# Adds a component under the parent handle, names it and returns its handle.
def add(blueprint, parent, component_class, name):
    params = unreal.AddNewSubobjectParams(parent_handle=parent, new_class=component_class,
                                          blueprint_context=blueprint)
    handle, reason = subobjects().add_new_subobject(params)
    if not LIB.is_handle_valid(handle):
        raise RuntimeError("add_new_subobject failed for %s: %s" % (name, reason))
    subobjects().rename_subobject(handle, unreal.Text(name))
    return handle


# Returns the component template a handle stands for.
def template(handle):
    return LIB.get_object(LIB.get_data(handle))


# Returns the root handle and a name to handle map for the Blueprint's components.
def handles_of(blueprint):
    handles = list(subobjects().k2_gather_subobject_data_for_blueprint(blueprint))
    named = {}
    for handle in handles:
        data = LIB.get_data(handle)
        named[str(LIB.get_variable_name(data))] = handle
    return handles[0], named


# Loads an asset and fails loudly when it is missing.
def load(path):
    asset = unreal.load_asset(path)
    if asset is None:
        raise RuntimeError("could not load %s" % path)
    return asset


# Makes a child Blueprint holding one mesh, used by the child actor component.
def make_child(name, mesh_path):
    blueprint = new_blueprint(name)
    root, _ = handles_of(blueprint)
    leaf = template(add(blueprint, root, unreal.StaticMeshComponent, "Leaf"))
    leaf.set_editor_property("static_mesh", load(mesh_path))
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    unreal.EditorAssetLibrary.save_loaded_asset(blueprint, False)
    return blueprint


# Tries to make placed copies take the instance list from the Blueprint, and records which property name worked.
def set_inherit_flag(tiles):
    names = [n for n in dir(tiles) if "inherit" in n.lower() or "editable_when" in n.lower()]
    unreal.log("SPIKE INFO  instanced mesh names with inherit: %s" % names)
    for name in ("inherit_per_instance_data", "b_inherit_per_instance_data", "editable_when_inherited"):
        try:
            tiles.set_editor_property(name, name != "editable_when_inherited")
            check("instance inherit flag set through " + name, True, "")
            return
        except Exception as error:
            unreal.log("SPIKE INFO  %s not settable: %s" % (name, error))
    check("instance inherit flag set", False, "no property name worked")


# Builds the building Blueprint with every component kind, with the given number of instances.
def make_building(name, count):
    times = {}
    start = time.perf_counter()
    blueprint = new_blueprint(name)
    root, _ = handles_of(blueprint)
    frame_handle = add(blueprint, root, unreal.SceneComponent, "Frame")

    wall = template(add(blueprint, frame_handle, unreal.StaticMeshComponent, "Wall"))
    wall.set_editor_property("static_mesh", load(CUBE))
    wall.set_material(0, load(GRID_MATERIAL))
    wall.set_editor_property("relative_location", unreal.Vector(0.0, 0.0, 50.0))

    tiles_handle = add(blueprint, frame_handle, unreal.InstancedStaticMeshComponent, "Tiles")
    tiles = template(tiles_handle)
    tiles.set_editor_property("static_mesh", load(CUBE))
    tiles.set_material(0, load(SHAPE_MATERIAL))
    set_inherit_flag(tiles)
    t0 = time.perf_counter()
    tiles.add_instances(grid(count), False)
    times["add_instances"] = time.perf_counter() - t0

    plain = template(add(blueprint, frame_handle, unreal.InstancedStaticMeshComponent, "TilesPlain"))
    plain.set_editor_property("static_mesh", load(CUBE))
    plain.add_instances(grid(PLAIN, 1000.0), False)

    door = template(add(blueprint, frame_handle, unreal.ChildActorComponent, "Door"))
    child_class = unreal.EditorAssetLibrary.load_blueprint_class(FOLDER + "/" + CHILD)
    door.set_child_actor_class(child_class)
    door.set_editor_property("relative_location", unreal.Vector(300.0, 0.0, 0.0))

    point = template(add(blueprint, frame_handle, unreal.PointLightComponent, "Point"))
    point.set_editor_property("intensity", 5000.0)
    point.set_editor_property("attenuation_radius", 1234.0)
    point.set_editor_property("light_color", unreal.Color(r=255, g=128, b=0, a=255))

    spot = template(add(blueprint, frame_handle, unreal.SpotLightComponent, "Spot"))
    spot.set_editor_property("intensity", 8000.0)
    spot.set_editor_property("inner_cone_angle", 20.0)
    spot.set_editor_property("outer_cone_angle", 35.0)

    rect = template(add(blueprint, frame_handle, unreal.RectLightComponent, "Rect"))
    rect.set_editor_property("intensity", 3000.0)
    rect.set_editor_property("source_width", 150.0)
    rect.set_editor_property("source_height", 80.0)
    rect.set_editor_property("barn_door_angle", 45.0)
    times["build"] = time.perf_counter() - start

    t0 = time.perf_counter()
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    times["compile"] = time.perf_counter() - t0
    t0 = time.perf_counter()
    saved = unreal.EditorAssetLibrary.save_loaded_asset(blueprint, False)
    times["save"] = time.perf_counter() - t0
    times["total"] = time.perf_counter() - start
    return blueprint, saved, times


# Makes a new level, places three copies of the Blueprint in it and saves it.
def place_copies(level_path, blueprint_path):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if unreal.EditorAssetLibrary.does_asset_exist(level_path):
        unreal.EditorAssetLibrary.delete_asset(level_path)
    if not levels.new_level(level_path):
        raise RuntimeError("new_level failed for %s" % level_path)
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path)
    placed = []
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    for i in range(3):
        actor = actors.spawn_actor_from_class(actor_class, unreal.Vector(i * 10000.0, 0.0, 0.0),
                                              unreal.Rotator(0.0, 0.0, 0.0))
        actor.set_actor_label("Copy%d" % i)
        placed.append(actor)
    saved = levels.save_current_level()
    return placed, saved


# Returns the placed copies of the Blueprint in the open level.
def copies_in_level(blueprint_path):
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    return [a for a in actors if a.get_class() == actor_class]


# Returns an actor's component with the given name, or None.
def component(actor, name):
    for comp in actor.get_components_by_class(unreal.ActorComponent):
        if str(comp.get_name()) == name:
            return comp
    return None


# Returns the name of a material slot override on a mesh component, or an empty string.
def material_name(comp, slot=0):
    overrides = comp.get_editor_property("override_materials")
    if overrides and len(overrides) > slot and overrides[slot] is not None:
        return str(overrides[slot].get_name())
    return ""


# Returns the first instance location of an instanced mesh component in its own space.
def first_instance_z(comp):
    found = comp.get_instance_transform(0, False)
    if isinstance(found, tuple):
        found = found[-1] if isinstance(found[-1], unreal.Transform) else found[0]
    return found.translation.z


# Checks one placed or template set of components against what the Blueprint should hold.
def check_state(prefix, comps, count, updated):
    wall = comps.get("Wall")
    tiles = comps.get("Tiles")
    plain = comps.get("TilesPlain")
    door = comps.get("Door")
    point = comps.get("Point")
    spot = comps.get("Spot")
    rect = comps.get("Rect")
    added = comps.get("Added")
    want_mesh = "Sphere" if updated else "Cube"
    got_mesh = str(wall.get_editor_property("static_mesh").get_name()) if wall else "missing"
    check(prefix + ": wall mesh is " + want_mesh, got_mesh == want_mesh, got_mesh)
    check(prefix + ": wall material override kept", wall is not None and material_name(wall) == "WorldGridMaterial",
          material_name(wall) if wall else "missing")
    got_count = tiles.get_instance_count() if tiles else -1
    check(prefix + ": tiles hold %d instances" % count, got_count == count, got_count)
    if tiles and got_count > 0:
        z = first_instance_z(tiles)
        want_z = MOVE if updated else 0.0
        check(prefix + ": first tile at height %.0f" % want_z, abs(z - want_z) < 0.01, "z=%.2f" % z)
    check(prefix + ": tiles material override kept",
          tiles is not None and material_name(tiles) == "BasicShapeMaterial",
          material_name(tiles) if tiles else "missing")
    if plain is not None:
        pz = first_instance_z(plain) if plain.get_instance_count() else None
        want_pz = 1000.0 + (MOVE if updated else 0.0)
        check(prefix + ": plain tiles (no inherit flag) count %d, first at %.0f" % (PLAIN, want_pz),
              plain.get_instance_count() == PLAIN and pz is not None and abs(pz - want_pz) < 0.01,
              "count=%d z=%s" % (plain.get_instance_count(), pz))
    else:
        check(prefix + ": plain tiles present", False, "missing")
    want_child = CHILD_TWO if updated else CHILD
    got_child = ""
    if door is not None:
        cls = door.get_editor_property("child_actor_class")
        got_child = str(cls.get_name()) if cls else ""
    check(prefix + ": door child class is " + want_child, got_child.startswith(want_child) and
          (updated or not got_child.startswith(CHILD_TWO)), got_child)
    ok_point = point is not None and abs(point.get_editor_property("intensity") - 5000.0) < 0.1 and \
        abs(point.get_editor_property("attenuation_radius") - 1234.0) < 0.1 and \
        point.get_editor_property("light_color").g == 128
    check(prefix + ": point light values kept", ok_point, "")
    if updated:
        check(prefix + ": spot light removed", spot is None, "present" if spot else "")
        check(prefix + ": added cone component present", added is not None and
              str(added.get_editor_property("static_mesh").get_name()) == "Cone", "")
    else:
        ok_spot = spot is not None and abs(spot.get_editor_property("outer_cone_angle") - 35.0) < 0.01 and \
            abs(spot.get_editor_property("intensity") - 8000.0) < 0.1
        check(prefix + ": spot light values kept", ok_spot, "")
    ok_rect = rect is not None and abs(rect.get_editor_property("source_width") - 150.0) < 0.01 and \
        abs(rect.get_editor_property("barn_door_angle") - 45.0) < 0.01
    check(prefix + ": rect light values kept", ok_rect, "")


# Returns the Blueprint's component templates by name.
def template_map(blueprint):
    _, named = handles_of(blueprint)
    out = {}
    for name, handle in named.items():
        obj = template(handle)
        if obj is not None:
            out[name] = obj
    return out


# Returns a placed actor's components by name, and checks the attachment and the spawned child actor.
def placed_map(prefix, actor):
    out = {}
    for comp in actor.get_components_by_class(unreal.ActorComponent):
        out[str(comp.get_name())] = comp
    point = out.get("Point")
    parent = point.get_attach_parent() if point else None
    check(prefix + ": point light attached under Frame", parent is not None and str(parent.get_name()) == "Frame",
          str(parent.get_name()) if parent else "no parent")
    door = out.get("Door")
    child = door.get_editor_property("child_actor") if door else None
    check(prefix + ": door child actor spawned", child is not None, str(child.get_class().get_name()) if child else "")
    return out


# Phase one: makes both child Blueprints, the building Blueprints and the levels with three copies each.
def phase_create():
    make_child(CHILD, CYLINDER)
    make_child(CHILD_TWO, CONE)
    check("child Blueprints made", unreal.EditorAssetLibrary.does_asset_exist(FOLDER + "/" + CHILD_TWO))
    for name, count, level in ((BUILDING, SMALL, LEVEL), (BUILDING_BIG, BIG, LEVEL_BIG)):
        blueprint, saved, times = make_building(name, count)
        check("%s made, compiled and saved" % name, saved, "")
        for key, value in times.items():
            timing("create %d: %s" % (count, key), value)
        check_state("%s template right after create" % name, template_map(blueprint), count, False)
        t0 = time.perf_counter()
        placed, level_saved = place_copies(level, FOLDER + "/" + name)
        timing("create %d: place 3 copies and save level" % count, time.perf_counter() - t0)
        check("%s: 3 copies placed and level saved" % name, len(placed) == 3 and level_saved, "")
        check_state("%s copy 0 in same session" % name, placed_map(name + " copy 0", placed[0]), count, False)


# Gives the door template a new child class in the way SPIKE_DOOR_MODE names.
def set_door_class(door, actor_class):
    mode = os.environ.get("SPIKE_DOOR_MODE", "property")
    unreal.log("SPIKE INFO  door mode %s" % mode)
    if mode == "property":
        door.set_editor_property("child_actor_class", actor_class)
    else:
        door.set_child_actor_class(actor_class)


# Phase two, in a fresh editor: checks what survived the reload, then updates the Blueprints.
def phase_update():
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    for name, count, level in ((BUILDING, SMALL, LEVEL), (BUILDING_BIG, BIG, LEVEL_BIG)):
        path = FOLDER + "/" + name
        blueprint = load(path)
        check_state("%s template after reload" % name, template_map(blueprint), count, False)
        levels.load_level(level)
        copies = copies_in_level(path)
        check("%s: 3 copies found after reload" % name, len(copies) == 3, len(copies))
        for i, actor in enumerate(copies):
            check_state("%s copy %d after reload" % (name, i), placed_map("%s copy %d" % (name, i), actor),
                        count, False)

        t_all = time.perf_counter()
        root, named = handles_of(blueprint)
        templates = template_map(blueprint)
        templates["Wall"].set_editor_property("static_mesh", load(SPHERE))
        t0 = time.perf_counter()
        tiles = templates["Tiles"]
        moved = grid(count, MOVE)
        tiles.batch_update_instances_transforms(0, moved, False, False, True)
        plain = templates["TilesPlain"]
        plain.batch_update_instances_transforms(0, grid(PLAIN, 1000.0 + MOVE), False, False, True)
        timing("update %d: move instances" % count, time.perf_counter() - t0)
        set_door_class(templates["Door"], unreal.EditorAssetLibrary.load_blueprint_class(FOLDER + "/" + CHILD_TWO))
        removed = subobjects().delete_subobject(root, named["Spot"], blueprint)
        check("%s: spot light removed with delete_subobject" % name, removed == 1, removed)
        added = template(add(blueprint, named["Frame"], unreal.StaticMeshComponent, "Added"))
        added.set_editor_property("static_mesh", load(CONE))
        t0 = time.perf_counter()
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        timing("update %d: compile" % count, time.perf_counter() - t0)
        t0 = time.perf_counter()
        saved = unreal.EditorAssetLibrary.save_loaded_asset(blueprint, False)
        timing("update %d: save" % count, time.perf_counter() - t0)
        timing("update %d: total" % count, time.perf_counter() - t_all)
        check("%s updated, compiled and saved" % name, saved, "")
        check_state("%s template right after update" % name, template_map(blueprint), count, True)
        copies = copies_in_level(path)
        for i, actor in enumerate(copies):
            if os.environ.get("SPIKE_DOOR_MODE") == "rerun":
                actor.rerun_construction_scripts()
            check_state("%s copy %d in same session after update" % (name, i),
                        placed_map("%s copy %d" % (name, i), actor), count, True)
        if os.environ.get("SPIKE_SAVE_LEVEL") == "1":
            check("%s: level saved again after the update" % name, levels.save_current_level(), "")


# Phase three, in a fresh editor: checks the update reached the placed copies of levels that were not saved again.
def phase_verify():
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    for name, count, level in ((BUILDING, SMALL, LEVEL), (BUILDING_BIG, BIG, LEVEL_BIG)):
        path = FOLDER + "/" + name
        check_state("%s template after second reload" % name, template_map(load(path)), count, True)
        levels.load_level(level)
        copies = copies_in_level(path)
        check("%s: 3 copies found after second reload" % name, len(copies) == 3, len(copies))
        for i, actor in enumerate(copies):
            check_state("%s copy %d after second reload" % (name, i),
                        placed_map("%s copy %d" % (name, i), actor), count, True)


# Runs the phase named in SPIKE_PHASE, writes the results and closes the editor.
def main():
    phase = os.environ.get("SPIKE_PHASE", "")
    steps = {"create": phase_create, "update": phase_update, "verify": phase_verify}
    try:
        if phase not in steps:
            check("phase is known", False, phase)
        else:
            guarded("phase %s ran without an error" % phase, steps[phase])
    finally:
        out = os.environ.get("SPIKE_OUT")
        if out:
            with open(out, "a", encoding="utf-8") as handle:
                for row in RESULTS:
                    handle.write(json.dumps(row) + "\n")
        unreal.SystemLibrary.quit_editor()


main()
