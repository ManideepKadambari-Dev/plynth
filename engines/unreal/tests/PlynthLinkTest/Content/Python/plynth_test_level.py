import unreal

# A warm low sun from the front left of a plan drawing, which is the side the street pictures look at.
SUN_PITCH = -14.0
SUN_YAW = 55.0
SUN_LUX = 12.0
SUN_KELVIN = 4300.0
EXPOSURE_BIAS = 1.5
NIGHT_EXPOSURE_BIAS = 4.0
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
    # A scene capture in an editor started without a window gets no sky light until the light settings are
    # applied again once, so Lumen is switched off here and back on by finish, in a later frame.
    console("r.DynamicGlobalIlluminationMethod 0")


# Turns Lumen back on after setup and captures the sky again. Run it as its own command after setup.
def finish():
    console("r.DynamicGlobalIlluminationMethod 1")
    actor_of(unreal.SkyLight).get_editor_property("light_component").recapture_sky()


# Turns the scene into a night: a faint cool moon that is not the sky's sun, a faint sky and a higher exposure, so emissive light strips show. Run
# finish after it, as after setup, and setup again to get back to golden hour.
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
    actor_of(unreal.SkyLight).get_editor_property("light_component").set_editor_property("intensity", 0.03)
    volume = actor_of(unreal.PostProcessVolume)
    settings = volume.get_editor_property("settings")
    settings.set_editor_property("auto_exposure_bias", NIGHT_EXPOSURE_BIAS)
    volume.set_editor_property("settings", settings)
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
                         "min_draw_cm": far.get_editor_property("min_draw_distance")}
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


# Saves a picture of the building with the tag from its usual corner view at a NightAmount, then sets day again.
def night_picture(tag, picture_path, amount, scripts=None):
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
        distance = radius / math.sin(math.radians(screenshot.FIELD_OF_VIEW) / 2.0) * 1.05
        eye = [center[i] + direction[i] * distance for i in range(3)]
        screenshot.capture(picture_path, eye, center, screenshot.FIELD_OF_VIEW)
        screenshot.wait_for_rendering()
        if not screenshot.capture(picture_path, eye, center, screenshot.FIELD_OF_VIEW):
            raise RuntimeError("no picture was made")
    finally:
        night_amount(0.0)
