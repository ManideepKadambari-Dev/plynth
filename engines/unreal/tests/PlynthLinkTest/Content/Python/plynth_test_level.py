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
