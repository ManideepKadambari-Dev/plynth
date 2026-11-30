import unreal

from .. import ue
from ..registry import step

LEVEL_PREFIX = "L_"
SUN_ROTATION = (0.0, -50.0, 35.0)
SKY_LIGHT_INTENSITY = 1.0
SUN_LUX = 10.0
EXPOSURE_MIN = 1.0
EXPOSURE_MAX = 8.0
EXPOSURE_BIAS = 0.0
FOG_DENSITY = 0.01
REFLECTION_MARGIN = 1.5
REFLECTION_MIN_RADIUS_CM = 1000.0


# Says whether the job asks for the starter level.
def wanted(ctx):
    return bool(ctx.job["level"].get("starter_level"))


# Returns the package path of the building's starter level.
def level_path(ctx):
    return ctx.levels_folder + "/" + LEVEL_PREFIX + ctx.building


# Makes a starter level for the building, once, and opens it so the building's actors land in it: a sky
# atmosphere, a sky light, a directional sun, height fog, a post process volume with exposure and Lumen set for
# buildings, and a reflection capture around the building. A level that is already there is never touched, and
# the level the user has open is left alone when it has changes that are not saved. The new level is saved.
@step("starter_level", 95, "level_failed", applies=wanted)
def run(ctx):
    path = level_path(ctx)
    if ue.exists(path):
        ue.log("the starter level %s is already there and is left as it is" % path)
        return
    dirty = unsaved_maps()
    if dirty:
        ue.warn("the open level has changes that are not saved, so the starter level was not made: %s"
                % ", ".join(dirty[:3]))
        return
    ue.make_folder(ctx.levels_folder)
    editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not editor.new_level(path):
        ue.warn("Unreal Engine could not make the level %s" % path)
        return
    tag = ctx.job["level"]["tag"] + ":Starter"
    for label, make in LIGHTS:
        try:
            actor = make(ctx)
        except Exception as error:
            ue.warn("the %s of the starter level could not be made: %s" % (label, error))
            continue
        if actor is not None:
            actor.set_actor_label(label)
            actor.set_editor_property("tags", [unreal.Name(tag)])
            try:
                actor.set_folder_path(unreal.Name("Plynth/%s/Lighting" % ctx.building))
            except Exception as error:
                ue.warn("could not put %s in an outliner folder: %s" % (label, error))
    editor.save_current_level()
    ctx.result.asset(path, "file", "created")


# Returns the names of the maps that have unsaved changes.
def unsaved_maps():
    try:
        return [str(name) for name in unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages()]
    except Exception:
        return []


# Spawns an actor of a class at a place.
def spawn(actor_class, x=0.0, y=0.0, z=0.0, rotation=(0.0, 0.0, 0.0)):
    return ue.actors().spawn_actor_from_class(actor_class, unreal.Vector(x, y, z),
                                              unreal.Rotator(rotation[0], rotation[1], rotation[2]))


# Sets a light component to move, so the sun and the sky can change in the editor.
def make_movable(light):
    mobility = ue.enum_value("ComponentMobility", "MOVABLE")
    if mobility is not None:
        ue.try_set(light, "mobility", mobility)


# Makes the sky atmosphere.
def make_sky_atmosphere(ctx):
    return spawn(unreal.SkyAtmosphere)


# Makes the sky light, which takes its light from the sky as the sun moves.
def make_sky_light(ctx):
    actor = spawn(unreal.SkyLight, 0.0, 0.0, 200.0)
    light = ue.try_get(actor, "light_component")
    if light is not None:
        ue.try_set(light, "real_time_capture", True)
        ue.try_set(light, "intensity", SKY_LIGHT_INTENSITY)
        make_movable(light)
    return actor


# Makes the sun, a directional light that drives the sky atmosphere.
def make_sun(ctx):
    actor = spawn(unreal.DirectionalLight, 0.0, 0.0, 400.0, SUN_ROTATION)
    light = ue.try_get(actor, "light_component")
    if light is not None:
        ue.try_set(light, "intensity", SUN_LUX)
        ue.try_set(light, "atmosphere_sun_light", True)
        ue.try_set(light, "cast_shadows", True)
        make_movable(light)
    return actor


# Makes the height fog, a thin haze with volumetric fog on.
def make_fog(ctx):
    actor = spawn(unreal.ExponentialHeightFog, 0.0, 0.0, 100.0)
    fog = ue.try_get(actor, "component")
    if fog is not None:
        ue.try_set(fog, "fog_density", FOG_DENSITY)
        ue.try_set(fog, "volumetric_fog", True)
    return actor


# Makes the post process volume that covers the whole level: automatic exposure kept in a range that suits a
# lit building, and Lumen for global light and reflections.
def make_post_process(ctx):
    actor = spawn(unreal.PostProcessVolume)
    ue.try_set(actor, "unbound", True)
    settings = ue.try_get(actor, "settings")
    if settings is None:
        return actor
    for name, value in (("override_auto_exposure_min_brightness", True),
                        ("auto_exposure_min_brightness", EXPOSURE_MIN),
                        ("override_auto_exposure_max_brightness", True),
                        ("auto_exposure_max_brightness", EXPOSURE_MAX),
                        ("override_auto_exposure_bias", True),
                        ("auto_exposure_bias", EXPOSURE_BIAS)):
        ue.try_set(settings, name, value)
    lumen = ue.enum_value("DynamicGlobalIlluminationMethod", "LUMEN")
    if lumen is not None:
        ue.try_set(settings, "override_dynamic_global_illumination_method", True)
        ue.try_set(settings, "dynamic_global_illumination_method", lumen)
    reflections = ue.enum_value("ReflectionMethod", "LUMEN")
    if reflections is not None:
        ue.try_set(settings, "override_reflection_method", True)
        ue.try_set(settings, "reflection_method", reflections)
    ue.try_set(actor, "settings", settings)
    return actor


# Makes a reflection capture around the building, big enough to cover it, for the rooms inside.
def make_reflection_capture(ctx):
    centre, radius = building_sphere(ctx)
    actor = spawn(unreal.SphereReflectionCapture, centre[0], centre[1], centre[2])
    capture = ue.try_get(actor, "capture_component")
    if capture is not None:
        ue.try_set(capture, "influence_radius", radius)
    return actor


# Returns the middle of the imported building meshes and a radius that holds them, in centimetres.
def building_sphere(ctx):
    low, high = None, None
    for _, entry in ctx.group_assets():
        asset = ue.load(ctx.mesh_path(entry["asset"]))
        if asset is None:
            continue
        box = asset.get_bounding_box()
        mins = [float(box.min.x), float(box.min.y), float(box.min.z)]
        maxs = [float(box.max.x), float(box.max.y), float(box.max.z)]
        low = mins if low is None else [min(a, b) for a, b in zip(low, mins)]
        high = maxs if high is None else [max(a, b) for a, b in zip(high, maxs)]
    if low is None:
        return (0.0, 0.0, 150.0), REFLECTION_MIN_RADIUS_CM
    centre = [(a + b) / 2.0 for a, b in zip(low, high)]
    half = max(b - a for a, b in zip(low, high)) / 2.0
    return centre, max(REFLECTION_MIN_RADIUS_CM, half * REFLECTION_MARGIN)


LIGHTS = (("Sky atmosphere", make_sky_atmosphere), ("Sky light", make_sky_light), ("Sun", make_sun),
          ("Height fog", make_fog), ("Exposure and reflections", make_post_process),
          ("Reflection capture", make_reflection_capture))
