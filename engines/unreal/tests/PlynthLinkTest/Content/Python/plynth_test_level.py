import unreal

# A warm low sun from the front left of a plan drawing, which is the side the street pictures look at.
SUN_PITCH = -14.0
SUN_YAW = 55.0
SUN_LUX = 12.0
SUN_KELVIN = 4300.0
EXPOSURE_BIAS = 1.5
# A game's night: 1.5 stops below the 4.0 of 0.5.5, so moonlit walls and the rooms behind the glass read dim and blue
# and lit rooms stand out; at 4.0 moonlit rooms read as bright as lit ones.
NIGHT_EXPOSURE_BIAS = 2.5
MOON_LUX = 0.4
MOON_KELVIN = 8500.0


# Returns the first actor of a class in the open level, or a new one at the given place.
def actor_of(cls, location=(0.0, 0.0, 0.0)):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    for actor in tools.get_all_level_actors():
        if isinstance(actor, cls):
            return actor
    return tools.spawn_actor_from_class(cls, unreal.Vector(*location), unreal.Rotator(0.0, 0.0, 0.0))


# Turns the open template level into an outdoor scene at golden hour for the self check pictures: the sky
# atmosphere lit by a low warm sun, a sky light that follows the sky, fog and a fixed exposure.
def setup():
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    for actor in tools.get_all_level_actors():
        # The template's sky sphere mesh would hide the sky atmosphere.
        if actor.get_actor_label() == "SM_SkySphere":
            tools.destroy_actor(actor)
    actor_of(unreal.SkyAtmosphere)
    sun = actor_of(unreal.DirectionalLight, (0.0, 0.0, 1000.0))
    sun.set_actor_rotation(unreal.Rotator(roll=0.0, pitch=SUN_PITCH, yaw=SUN_YAW), False)
    light = sun.get_editor_property("directional_light_component")
    light.set_editor_property("atmosphere_sun_light", True)
    light.set_editor_property("use_temperature", True)
    light.set_editor_property("temperature", SUN_KELVIN)
    light.set_intensity(SUN_LUX)
    sky = actor_of(unreal.SkyLight, (0.0, 0.0, 600.0)).get_editor_property("light_component")
    sky.set_editor_property("intensity", 1.0)
    sky.set_editor_property("source_type", unreal.SkyLightSourceType.SLS_CAPTURED_SCENE)
    sky.set_editor_property("real_time_capture", True)
    actor_of(unreal.ExponentialHeightFog)
    volume = actor_of(unreal.PostProcessVolume)
    volume.set_editor_property("unbound", True)
    settings = volume.get_editor_property("settings")
    settings.set_editor_property("override_auto_exposure_method", True)
    settings.set_editor_property("auto_exposure_method", unreal.AutoExposureMethod.AEM_MANUAL)
    settings.set_editor_property("override_auto_exposure_bias", True)
    settings.set_editor_property("auto_exposure_bias", EXPOSURE_BIAS)
    settings.set_editor_property("override_auto_exposure_apply_physical_camera_exposure", True)
    settings.set_editor_property("auto_exposure_apply_physical_camera_exposure", False)
    volume.set_editor_property("settings", settings)
    set_night_amount(0.0)
    # A scene capture in an editor started without a window gets no sky light until the light settings are
    # applied again once, so Lumen is switched off here and back on by finish, in a later frame.
    console("r.DynamicGlobalIlluminationMethod 0")


# Turns Lumen back on after setup and captures the sky again. Run it as its own command after setup.
def finish():
    console("r.DynamicGlobalIlluminationMethod 1")
    actor_of(unreal.SkyLight).get_editor_property("light_component").recapture_sky()


# Turns the scene into a night: a faint cool moon that is not the sky's sun, a faint sky captured again in the dark,
# a higher exposure, so emissive light strips show, and MPC_Plynth's NightAmount at 1. Run finish after it, as after setup, and setup again to get back
# to golden hour.
def night():
    name = shown_level()
    if name.startswith("L_"):
        raise RuntimeError("the shown level %s is a starter level, not the test level" % name)
    sun = actor_of(unreal.DirectionalLight)
    moon = sun.get_editor_property("directional_light_component")
    moon.set_editor_property("temperature", MOON_KELVIN)
    # With the sun on the sky atmosphere a dim light and a high exposure still gives a blue daylight sky, so the
    # moon is kept off the atmosphere and the sky goes dark.
    moon.set_editor_property("atmosphere_sun_light", False)
    moon.set_intensity(MOON_LUX)
    # The sky light's real time capture kept the golden hour sky in the headless editor: every window mirrored a pale
    # day sky and the brick took its warm light under a blue moon. A fixed capture taken now holds the dark sky.
    sky = actor_of(unreal.SkyLight).get_editor_property("light_component")
    sky.set_editor_property("real_time_capture", False)
    sky.set_editor_property("intensity", 0.03)
    sky.recapture_sky()
    volume = actor_of(unreal.PostProcessVolume)
    settings = volume.get_editor_property("settings")
    settings.set_editor_property("auto_exposure_bias", NIGHT_EXPOSURE_BIAS)
    volume.set_editor_property("settings", settings)
    set_night_amount(1.0)
    console("r.DynamicGlobalIlluminationMethod 0")


# Runs one console command in the editor world.
def console(command):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    unreal.SystemLibrary.execute_console_command(world, command)


# Returns the name of the level the editor shows.
def shown_level():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    return world.get_name()


# Saves the open level, which starts as an untitled temporary one, as a level of the test project, so it has no
# unsaved changes left and a starter level can be made and opened.
def save_all():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    unreal.EditorLoadingAndSavingUtils.save_map(world, "/Game/PlynthTestLevel")
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)


# Opens a new World Partition level made from the engine's open world template, where interior copies can go on a data
# layer. Raises when the level cannot be made.
def open_partition_level(path="/Game/Plynth/TestLevels/L_InteriorPartition"):
    editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not editor.new_level_from_template(path, "/Engine/Maps/Templates/OpenWorld"):
        raise RuntimeError("the level %s could not be made from the open world template" % path)


# Takes the send's pictures again with the building's own lights switched off, as a game's light switch leaves them by
# day, and switches them back on. The look references hold the building's day colours, which the test level's dim sun
# lets strong strip lights wash out. The job file names the building and its bounds.
def day_picture(job_path, picture_path, scripts=None):
    import json
    import sys
    import types
    if scripts and scripts not in sys.path:
        sys.path.insert(0, scripts)
    from plynth_unreal import screenshot

    with open(job_path, encoding="utf-8") as handle:
        job = json.load(handle)
    tag = job["level"]["tag"]
    lights = []
    for actor in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors():
        if tag in [str(t) for t in actor.tags]:
            lights.extend(actor.get_components_by_class(unreal.LightComponent))
    shown = [light.is_visible() for light in lights]
    for light in lights:
        light.set_visibility(False, False)
    try:
        return screenshot.take(types.SimpleNamespace(job=job), picture_path)
    finally:
        for light, visible in zip(lights, shown):
            light.set_visibility(visible, False)


# Returns the distance in centimetres from which a mesh component draws: an instanced one's instance distance, else its
# own.
def nearest_draw(component):
    for name in ("instance_min_draw_distance", "min_draw_distance"):
        try:
            return float(component.get_editor_property(name) or 0.0)
        except Exception:
            continue
    return 0.0


# Returns the distance in centimetres beyond which a mesh component stops drawing, 0 when it always draws. An
# instanced component, such as a library door, stops each instance at its instance cull distance instead.
def drawn_until(component):
    found = []
    for name in ("ld_max_draw_distance", "instance_end_cull_distance"):
        try:
            value = float(component.get_editor_property(name) or 0.0)
        except Exception:
            continue
        if value > 0.0:
            found.append(value)
    return min(found) if found else 0.0


# Reads what a send with a far version left in the level and writes it to a JSON file: the far swap distance of the leaf
# of every placed door and window copy, which HLOD property the far version and the other meshes carry, and any HLOD
# actor with its meshes. Also saves a picture of the far mesh alone to the picture path. The tag names the building.
def far_report(tag, json_path, picture_path, scripts=None, build=True):
    import json
    import math
    import sys
    if scripts and scripts not in sys.path:
        sys.path.insert(0, scripts)
    from plynth_unreal import components, screenshot

    report = {"leaves": [], "far": None, "hlod_property": None, "others_in_hlod": [], "hlod": {}, "picture": None}
    ours = [a for a in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
            if tag in [str(t) for t in a.tags]]
    report["actors"] = [a.get_actor_label() for a in ours]
    far = None
    meshes = []
    for actor in ours:
        for child in actor.get_components_by_class(unreal.ChildActorComponent):
            copy = child.get_editor_property("child_actor_template")
            leaves = copy.get_components_by_class(unreal.StaticMeshComponent) if copy else []
            for leaf in leaves:
                tags = [str(t) for t in leaf.get_editor_property("component_tags")]
                if leaf.get_name() == "Leaf" or "PlynthLeaf" in tags:
                    report["leaves"].append({"component": child.get_name(), "leaf": leaf.get_name(),
                                             "max_draw_cm": drawn_until(leaf)})
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if "Plynth.Far" in [str(t) for t in component.get_editor_property("component_tags")]:
                far = component
            elif "Plynth.StaticLeaf" in [str(t) for t in component.get_editor_property("component_tags")]:
                # Doors and windows shown still away from the player hide at the far distance.
                meshes.append(component)
                report["leaves"].append({"component": component.get_name(), "leaf": "still",
                                         "max_draw_cm": drawn_until(component)})
            else:
                meshes.append(component)
                name = component.get_name().lower()
                if "door" in name or "window" in name:
                    # Doors and windows of a library asset are mesh components of the building, not child actors.
                    report["leaves"].append({"component": component.get_name(), "leaf": "mesh",
                                             "max_draw_cm": drawn_until(component)})
    if far is not None:
        report["far"] = {"component": far.get_name(), "mesh": far.get_editor_property("static_mesh").get_path_name(),
                         "min_draw_cm": nearest_draw(far)}
        for name in components.HLOD_PROPERTIES:
            try:
                value = far.get_editor_property(name)
            except Exception:
                continue
            report["hlod_property"] = name
            report["far"]["hlod"] = bool(value)
            report["others_in_hlod"] = [m.get_name() for m in meshes if bool(m.get_editor_property(name))]
            break
        # The far mesh alone, drawn from the building's usual corner view with its swap distance taken off.
        far.set_editor_property("min_draw_distance", 0.0)
        for other in meshes:
            other.set_visibility(False)
        center, radius = screenshot.view_of(ours)
        direction = screenshot.view_direction()
        distance = radius / math.sin(math.radians(screenshot.FIELD_OF_VIEW) / 2.0) * 1.05
        eye = [center[i] + direction[i] * distance for i in range(3)]
        screenshot.capture(picture_path, eye, center, screenshot.FIELD_OF_VIEW)
        screenshot.wait_for_rendering()
        report["picture"] = screenshot.capture(picture_path, eye, center, screenshot.FIELD_OF_VIEW)
        for other in meshes:
            other.set_visibility(True)
    if build:
        tried = []
        for command in ("wp.Editor.BuildHLODs", "WorldPartition.BuildHLODs", "wp.Editor.HLOD.Build"):
            tried.append(command)
            try:
                console(command)
            except Exception as error:
                tried.append("failed: %s" % error)
        report["hlod"]["tried"] = tried
    found = []
    for actor in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors():
        if "HLOD" in actor.get_class().get_name():
            found.append({"label": actor.get_actor_label(), "meshes": [
                c.get_editor_property("static_mesh").get_path_name() for c in
                actor.get_components_by_class(unreal.StaticMeshComponent) if c.get_editor_property("static_mesh")]})
    report["hlod"]["actors"] = found
    with open(json_path, "w", encoding="utf-8") as handle:
        json.dump(report, handle, indent=2)


# Sets MPC_Plynth's NightAmount when a send has made it, so every picture of a night level is taken at night as a game
# would show it; before the first send there is nothing to set.
def set_night_amount(value):
    if unreal.load_asset("/Game/Plynth/Classes/MPC_Plynth") is not None:
        night_amount(value)


# Sets MPC_Plynth's NightAmount (issue 270): 0 is day, 1 is night. Python names the engine's material library
# MaterialLibrary, without the Kismet of its C++ name; that call sets only the editor world's copy. When it is not
# there, the asset's own value is set, which the editor world follows.
def night_amount(value):
    collection = unreal.load_asset("/Game/Plynth/Classes/MPC_Plynth")
    if collection is None:
        raise RuntimeError("/Game/Plynth/Classes/MPC_Plynth is missing")
    library = getattr(unreal, "MaterialLibrary", None) or getattr(unreal, "KismetMaterialLibrary", None)
    if library is not None:
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
        library.set_scalar_parameter_value(world, collection, "NightAmount", float(value))
        return
    scalars = list(collection.get_editor_property("scalar_parameters"))
    for item in scalars:
        if str(item.get_editor_property("parameter_name")) == "NightAmount":
            item.set_editor_property("default_value", float(value))
    collection.set_editor_property("scalar_parameters", scalars)


# Saves a picture of the building with the tag from its usual corner view at a NightAmount, then sets day again. With
# a distance in metres the camera stands that far from the building and narrows its view to frame it the same, so the
# picture shows what the building draws at that distance (room lights, far glass twin or far version).
def night_picture(tag, picture_path, amount, scripts=None, distance_m=None):
    import math
    import sys
    if scripts and scripts not in sys.path:
        sys.path.insert(0, scripts)
    from plynth_unreal import screenshot

    ours = [a for a in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
            if tag in [str(t) for t in a.tags]]
    if not ours:
        raise RuntimeError("no actor has the tag %s" % tag)
    night_amount(amount)
    try:
        center, radius = screenshot.view_of(ours)
        direction = screenshot.view_direction()
        view = screenshot.FIELD_OF_VIEW
        distance = radius / math.sin(math.radians(view) / 2.0) * 1.05
        if distance_m:
            distance = float(distance_m) * 100.0
            view = math.degrees(2.0 * math.asin(min(0.99, radius * 1.05 / distance)))
        eye = [center[i] + direction[i] * distance for i in range(3)]
        screenshot.capture(picture_path, eye, center, view)
        screenshot.wait_for_rendering()
        if not screenshot.capture(picture_path, eye, center, view):
            raise RuntimeError("no picture was made")
        if amount > 0.0:
            unlit_picture(ours, unlit_path(picture_path), eye, center, view, screenshot)
    finally:
        night_amount(0.0)


# Turns the lights of one room of the building with the tag off with its near lights component's SetRoomLights (the
# room switch, 0.6.0), takes the night pictures again (near and from each distance in metres) named <stem>-roomoff
# and <stem>-<distance>m-roomoff, then turns the room back on. The room is the one of the building's light nearest the
# usual corner view, so its windows face the camera. Writes <stem>-roomoff.json with the room and returns it.
def room_off_pictures(tag, stem, scripts=None, distances=()):
    import json
    import sys
    if scripts and scripts not in sys.path:
        sys.path.insert(0, scripts)
    from plynth_unreal import screenshot

    ours = [a for a in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
            if tag in [str(t) for t in a.tags]]
    switch = None
    lights = []
    for actor in ours:
        for component in actor.get_components_by_class(unreal.ActorComponent):
            if component.get_class().get_name().startswith("BPC_PlynthNearLights"):
                switch = component
        lights.extend(actor.get_components_by_class(unreal.LightComponent))
    if switch is None:
        raise RuntimeError("the building has no near lights component")
    center, _ = screenshot.view_of(ours)
    direction = screenshot.view_direction()
    eye = unreal.Vector(*[center[i] + direction[i] * 100000.0 for i in range(3)])
    rooms = []
    for light in lights:
        names = [str(t)[len("Room:"):] for t in light.get_editor_property("component_tags") or []
                 if str(t).startswith("Room:") and str(t) != "Room:Outside"]
        if names:
            rooms.append(((light.get_world_location() - eye).length(), names[0]))
    if not rooms:
        raise RuntimeError("the building has no light in a room")
    room = sorted(rooms)[0][1]
    switch.call_method("SetRoomLights", (unreal.Name(room), False))
    try:
        night_picture(tag, stem + "-roomoff.png", 1.0, scripts)
        for metres in distances:
            night_picture(tag, "%s-%dm-roomoff.png" % (stem, metres), 1.0, scripts, metres)
    finally:
        switch.call_method("SetRoomLights", (unreal.Name(room), True))
    with open(stem + "-roomoff.json", "w") as handle:
        json.dump({"room": room}, handle)
    return room


# Returns the path of the unlit picture that goes with a night picture: house-night.png gives house-night-unlit.png.
def unlit_path(picture_path):
    return picture_path[:-len(".png")] + "-unlit.png"


# Saves the same view with the building's own lights off and NightAmount at 0, so the light the building adds at night
# (its lamps and its window glow) is what differs from the night picture; the moon on the walls and trims is the same.
def unlit_picture(ours, path, eye, center, view, screenshot):
    lights = [light for actor in ours for light in actor.get_components_by_class(unreal.LightComponent)]
    shown = [light.is_visible() for light in lights]
    for light in lights:
        light.set_visibility(False, False)
    night_amount(0.0)
    try:
        screenshot.capture(path, eye, center, view)
        screenshot.wait_for_rendering()
        if not screenshot.capture(path, eye, center, view):
            raise RuntimeError("no unlit picture was made")
    finally:
        for light, visible in zip(lights, shown):
            light.set_visibility(visible, False)


# What the leaf glass test (0.5.6) found so far, kept between the editor commands of one run while the play session
# runs: the building's tag, the report file and each step's result.
LEAF_TEST = {}
LEAF_GLASS_TAG = "Plynth.LeafGlass"
HOLDER_TAG = "Plynth.OpeningsHolder"
STILL_TAG = "Plynth.StaticLeaf"
LEAF_TAG = "PlynthLeaf"
LEAF_GLASS_INDEX = 22


# Returns the tags of an actor or component as text.
def tags_of(thing):
    name = "tags" if isinstance(thing, unreal.Actor) else "component_tags"
    return [str(tag) for tag in thing.get_editor_property(name) or []]


# Returns the copy of the tagged building in the running play session, or None.
def played_building(tag):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if world is None:
        return None
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if tag in tags_of(actor):
            return actor
    return None


# Returns the components of an actor of a class that carry a tag.
def tagged_components(actor, cls, tag):
    return [c for c in actor.get_components_by_class(cls) if tag in tags_of(c)]


# Returns the Openings component of a building, the one with the KeepNear variable.
def openings_component(actor):
    for component in actor.get_components_by_class(unreal.ActorComponent):
        try:
            component.get_editor_property("KeepNear")
            return component
        except Exception:
            continue
    return None


# Returns the real doors and windows the holder made, or an empty list.
def real_doors(actor):
    holders = tagged_components(actor, unreal.ChildActorComponent, HOLDER_TAG)
    made = holders[0].get_editor_property("child_actor") if holders else None
    if made is None:
        return []
    found = []
    for child in made.get_components_by_class(unreal.ChildActorComponent):
        door = child.get_editor_property("child_actor")
        if door is not None:
            found.append(door)
    return found


# Returns the leaf panes setting of each glass component, as the Openings component's LeafGlass variable holds it, since
# this engine's Python cannot read custom primitive data (5.9); an engine that can is read directly. None where neither
# is readable.
def leaf_glass_values(actor):
    mirror = None
    openings = openings_component(actor)
    if openings is not None:
        try:
            mirror = float(openings.get_editor_property("LeafGlass"))
        except Exception:
            mirror = None
    found = []
    for component in tagged_components(actor, unreal.StaticMeshComponent, LEAF_GLASS_TAG):
        value = mirror
        try:
            data = list(component.get_editor_property("custom_primitive_data_internal").get_editor_property("data") or [])
            value = float(data[LEAF_GLASS_INDEX]) if len(data) > LEAF_GLASS_INDEX else 0.0
        except Exception:
            pass
        found.append(value)
    return found


# Returns the still leaves that must show away from the player: all but those hidden for good (a sash of glass alone,
# kept only for its collision).
def shown_stills(actor):
    return [c for c in tagged_components(actor, unreal.StaticMeshComponent, STILL_TAG)
            if not c.get_editor_property("hidden_in_game")]


# Returns what the Openings component and the opened door hold now, for the report of a failed step: the switch, the
# distances, the working values and how far the opened door's leaf stands from its still leaf.
def leaf_state(actor):
    found = {}
    openings = openings_component(actor) if actor is not None else None
    for name in ("KeepNear", "NearDistance", "FarDistance", "Limit", "AnyOpen", "LeafGlass", "Watcher", "Seen"):
        try:
            value = openings.get_editor_property(name)
            found[name] = value.get_name() if isinstance(value, unreal.Object) else value
        except Exception:
            found[name] = "unreadable"
    doors = real_doors(actor) if actor is not None else []
    door = next((d for d in doors if d.get_name() == LEAF_TEST.get("door")), None)
    leaves = tagged_components(door, unreal.StaticMeshComponent, LEAF_TAG) if door else []
    if leaves:
        turn = leaves[0].get_editor_property("relative_rotation")
        found["leaf relative"] = [round(turn.roll, 2), round(turn.pitch, 2), round(turn.yaw, 2)]
        name = door.get_name().split("_GEN_VARIABLE")[0]
        stills = [c for c in tagged_components(actor, unreal.StaticMeshComponent, STILL_TAG)
                  if any(tag.endswith(name) for tag in tags_of(c))]
        if stills:
            a, b = leaves[0].get_world_rotation(), stills[0].get_world_rotation()
            found["leaf world"] = [round(a.roll, 2), round(a.pitch, 2), round(a.yaw, 2)]
            found["still world"] = [round(b.roll, 2), round(b.pitch, 2), round(b.yaw, 2)]
    return found


# Sets variables of the building's Openings component in the play session and gives the names whose value did not take.
# Each is set without the editor's change notice, as that notice can make the editor build the component again so a
# later set lands on the old one, and each is read back from the component the building holds now.
def set_openings(actor, values):
    missed = []
    for name, value in values:
        openings = openings_component(actor)
        if openings is None:
            return [name for name, _ in values]
        try:
            openings.set_editor_property(name, value, unreal.PropertyAccessChangeNotifyMode.NEVER)
        except Exception:
            openings.set_editor_property(name, value)
    for name, value in values:
        now = openings_component(actor)
        try:
            held = now.get_editor_property(name)
        except Exception:
            missed.append(name)
            continue
        if isinstance(value, unreal.Object):
            same = held is not None and held.get_name() == value.get_name()
        elif isinstance(value, bool):
            same = bool(held) == value
        else:
            same = abs(float(held) - float(value)) < 1e-3
        if not same:
            missed.append(name)
    return missed


# Notes one step of the leaf glass test and writes the report so far.
def leaf_note(step, passed, note):
    import json
    LEAF_TEST["steps"].append({"step": step, "passed": bool(passed), "note": note})
    with open(LEAF_TEST["report"], "w", encoding="utf-8") as handle:
        json.dump(LEAF_TEST, handle, indent=2)


# Starts the leaf glass test: a play session in which the tagged building keeps its real doors (KeepNear), so the near
# openings component makes them and hides the still leaves' panes in the building's glass.
def leaf_glass_start(tag, report_path):
    LEAF_TEST.clear()
    LEAF_TEST.update({"tag": tag, "report": report_path, "steps": []})
    leaf_note("start", True, "simulating")
    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_play_simulate()


# Checks the building with its real doors there: the holder made them, every still leaf hides, every glass component
# hides the leaves' panes. Then opens the first real door with its Open event. The first call that finds no played
# copy only notes it, as the play session may still be starting.
def leaf_glass_near():
    actor = played_building(LEAF_TEST["tag"])
    if actor is None:
        if not LEAF_TEST.get("waited"):
            LEAF_TEST["waited"] = True
            leaf_note("wait", True, "no played copy of the building yet")
            return
        leaf_note("near", False, "no played copy of the building")
        return
    openings = openings_component(actor)
    if openings is not None and not LEAF_TEST.get("kept"):
        missed = set_openings(actor, [("KeepNear", True)])
        LEAF_TEST["kept"] = True
        leaf_note("keep near", not missed, "KeepNear set, waiting for the next check" if not missed
                  else "KeepNear did not take")
        return
    doors = real_doors(actor)
    stills = tagged_components(actor, unreal.StaticMeshComponent, STILL_TAG)
    shown = [c.get_name() for c in stills if c.is_visible()]
    values = leaf_glass_values(actor)
    hidden = all(value is None or value >= 0.5 for value in values)
    leaf_note("near", bool(doors) and not shown and bool(values) and hidden,
              "%d real doors, %d still leaves still shown, leaf glass %s" % (len(doors), len(shown), values))
    if doors:
        doors[0].call_method("Open")
        LEAF_TEST["door"] = doors[0].get_name()


# Checks that the opened door's leaf turned, then asks for the building to go far (KeepNear off, the building itself as
# the watcher and both distances below 0, so every check finds it far): with a door open the real doors must stay and
# the panes stay hidden.
def leaf_glass_far_while_open():
    actor = played_building(LEAF_TEST["tag"])
    doors = real_doors(actor) if actor else []
    door = next((d for d in doors if d.get_name() == LEAF_TEST.get("door")), None)
    leaves = tagged_components(door, unreal.StaticMeshComponent, LEAF_TAG) if door else []
    turned = bool(leaves) and abs(leaves[0].get_editor_property("relative_rotation").yaw) > 1.0
    leaf_note("open", turned, "the door's leaf turned" if turned else "the door's leaf did not turn")
    openings = openings_component(actor) if actor else None
    if openings is None:
        leaf_note("far while open", False, "no Openings component")
        return
    missed = set_openings(actor, [("Watcher", actor), ("NearDistance", -1.0), ("FarDistance", -1.0),
                                  ("KeepNear", False)])
    if missed:
        leaf_note("far setup", False, "these did not take on the Openings component: %s" % ", ".join(missed))
        return
    openings_component(actor).call_method("Check")


# Checks the building after a far check with a door open: the real doors are still there and the panes still hidden.
# Then closes the door.
def leaf_glass_still_open():
    actor = played_building(LEAF_TEST["tag"])
    doors = real_doors(actor) if actor else []
    values = leaf_glass_values(actor) if actor else []
    leaf_note("far while open", bool(doors) and all(v is None or v >= 0.5 for v in values),
              "%d real doors stay, leaf glass %s" % (len(doors), values))
    door = next((d for d in doors if d.get_name() == LEAF_TEST.get("door")), None)
    if door is not None:
        door.call_method("Close")


# Checks the building after a far check with every door shut: the real doors went, every still leaf that is not hidden
# for good shows and every glass component shows the leaves' panes again. A check is run at once first, so the result
# does not hang on the timer. A failure notes what the Openings component holds. Then ends the play session.
def leaf_glass_end():
    actor = played_building(LEAF_TEST["tag"])
    openings = openings_component(actor) if actor else None
    if openings is not None:
        openings.call_method("Check")
    doors = real_doors(actor) if actor else []
    hidden = [c.get_name() for c in shown_stills(actor) if not c.is_visible()] if actor else []
    values = leaf_glass_values(actor) if actor else []
    passed = actor is not None and not doors and not hidden and all(v is None or v < 0.5 for v in values)
    note = "%d real doors, %d still leaves hidden, leaf glass %s" % (len(doors), len(hidden), values)
    if not passed and actor is not None:
        try:
            note += "; %s" % leaf_state(actor)
        except Exception as error:
            note += "; the state could not be read: %s" % error
    leaf_note("far and shut", passed, note)
    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_request_end_play()

