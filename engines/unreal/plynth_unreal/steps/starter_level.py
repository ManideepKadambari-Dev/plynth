import math

import unreal

from .. import link_bundle, ue, usage
from ..registry import step

LEVEL_PREFIX = "L_"
SUN_ROTATION = (0.0, -38.0, 55.0)
SKY_LIGHT_INTENSITY = 1.0
SUN_LUX = 10.0
EXPOSURE_MIN = 0.25
EXPOSURE_MAX = 8.0
EXPOSURE_BIAS = 1.0
FOG_DENSITY = 0.006
GROUND_SHAPE = "/Engine/BasicShapes/Cube"
GROUND_MATERIAL = "/Engine/BasicShapes/BasicShapeMaterial"
GROUND_BELOW_CM = 2.0
GROUND_THICKNESS_CM = 50.0
GROUND_MIN_HALF_CM = 25000.0
GROUND_SPAN_FACTOR = 8.0
START_DISTANCE_CM = 350.0
START_HEIGHT_CM = 100.0
START_FRONT_CM = 600.0
REFLECTION_MARGIN = 1.5
REFLECTION_MIN_RADIUS_CM = 1000.0


# Says whether the job asks for the starter level.
def wanted(ctx):
    return bool(ctx.job["level"].get("starter_level"))


# Returns the package path of the building's starter level.
def level_path(ctx):
    return ctx.levels_folder + "/" + LEVEL_PREFIX + ctx.building


# Leaves the open level before the send loads anything when the building gets a level of its own, which opens later
# anyway. The building in the open level would otherwise stay in memory next to the new one. A level with changes
# that are not saved is kept open, as in the starter_level step. When the building's own level is open and nothing in
# the editor waits to be saved, that is noted, so the send can save what it changes there.
@step("leave_level", 5, "level_failed", applies=wanted)
def leave(ctx):
    path = usage.open_level()
    if path == level_path(ctx) and nothing_unsaved():
        ctx.clean_level = path
    if not path.startswith("/Game/") or ue.exists(level_path(ctx)):
        return
    dirty = unsaved_maps()
    if dirty:
        ue.log("the open level stays open during the send, it has changes that are not saved: %s" % ", ".join(dirty[:3]))
        return
    if not new_blank():
        return
    ctx.left_level = path
    ue.log("closed %s for the send. %s" % (path, link_bundle.release_memory("/Game/Plynth")))


# Shows an empty level in place of the open one. Returns False when Unreal could not.
def new_blank():
    try:
        unreal.EditorLoadingAndSavingUtils.new_blank_map(False)
        return True
    except Exception as error:
        ue.warn("could not close the open level: %s" % error)
        return False


# Closes the open level when it is a saved one without unsaved changes. Returns its path, or None when it stays open.
def close_level():
    path = usage.open_level()
    return path if path.startswith("/Game/") and nothing_unsaved() and new_blank() else None


# Opens a level again.
def open_level(path):
    try:
        unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).load_level(path)
    except Exception as error:
        ue.warn("could not open %s again: %s" % (path, error))


# Opens the level the send left again when the building got no level of its own, such as after a send that failed.
def put_back(ctx):
    path = getattr(ctx, "left_level", None)
    if path is None or usage.open_level().startswith("/Game/"):
        return
    open_level(path)


# Makes a starter level for the building, once, and opens it so the building's actors land in it: a ground
# under the house, a sky atmosphere, a sky light, a directional afternoon sun, height fog, a post process volume
# with exposure and Lumen set for buildings, a reflection capture around the building and a player start in
# front of the main door. A level that is already there is never touched, and the level the user has open is
# left alone when it has changes that are not saved. The new level is saved. None of this is in the export files.
@step("starter_level", 82, "level_failed", applies=wanted)
def run(ctx):
    path = level_path(ctx)
    if ue.exists(path):
        ue.log("the starter level %s is already there and is left as it is" % path)
        return
    dirty = unsaved_maps()
    if getattr(ctx, "left_level", None):
        dirty = [name for name in dirty if not name.startswith("/Temp/")]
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
    for label, make, folder in ACTORS:
        try:
            actor = make(ctx)
        except Exception as error:
            ue.warn("the %s of the starter level could not be made: %s" % (label, error))
            continue
        if actor is not None:
            actor.set_actor_label(label)
            actor.set_editor_property("tags", [unreal.Name(tag)])
            try:
                actor.set_folder_path(unreal.Name("Plynth/%s/%s" % (ctx.building, folder)))
            except Exception as error:
                ue.warn("could not put %s in an outliner folder: %s" % (label, error))
    recapture_sky()
    editor.save_current_level()
    ctx.made_level = path
    ctx.result.asset(path, "file", "created")


# Saves the building's own level, so the next send can close it: one this send made, or one that was open with no unsaved
# changes when the send began, where every change is the send's. A level with changes of the user's own is left unsaved.
def save_made(ctx):
    path = getattr(ctx, "made_level", None) or getattr(ctx, "clean_level", None)
    if path and usage.open_level() == path:
        unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).save_current_level()


# Asks every sky light to capture the sky again, so the first picture and the first frame are lit by the sky as
# it now is. A sky light that cannot is left to its real time capture.
def recapture_sky():
    for actor in ue.actors().get_all_level_actors():
        if not isinstance(actor, unreal.SkyLight):
            continue
        light = ue.try_get(actor, "light_component")
        try:
            light.recapture_sky()
        except Exception as error:
            ue.warn("the sky light could not capture the sky at once: %s" % error)


# Returns the names of the maps that have unsaved changes.
def unsaved_maps():
    try:
        found = unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages()
        return [str(package.get_name()) if hasattr(package, "get_name") else str(package) for package in found]
    except Exception:
        return []


# Returns True when no map of the project has unsaved changes. When the engine cannot say, the answer is no.
def nothing_unsaved():
    try:
        found = unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages()
        return all(str(package.get_name() if hasattr(package, "get_name") else package).startswith("/Temp/") for package in found)
    except Exception:
        return False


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
        # The property was volumetric_fog up to 5.8 and is enable_volumetric_fog from 5.9.
        name = "enable_volumetric_fog" if ue.try_get(fog, "enable_volumetric_fog") is not None else "volumetric_fog"
        ue.try_set(fog, name, True)
        ue.try_set(fog, "start_distance", 2000.0)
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


# Returns the lowest and highest corner of the imported building meshes in centimetres, or None when none loads.
def building_bounds(ctx):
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
        return None
    return low, high


# Returns the middle of the imported building meshes and a radius that holds them, in centimetres.
def building_sphere(ctx):
    bounds = building_bounds(ctx)
    if bounds is None:
        return (0.0, 0.0, 150.0), REFLECTION_MIN_RADIUS_CM
    low, high = bounds
    centre = [(a + b) / 2.0 for a, b in zip(low, high)]
    half = max(b - a for a, b in zip(low, high)) / 2.0
    return centre, max(REFLECTION_MIN_RADIUS_CM, half * REFLECTION_MARGIN)


# Returns the top of the ground: a little under the lowest point of the house, so the floors never fight it.
def ground_top(ctx):
    bounds = building_bounds(ctx)
    return (bounds[0][2] if bounds else 0.0) - GROUND_BELOW_CM


# Makes the ground: a big thin box of the engine's own basic shape and material, centred under the house and
# sized from its bounds. A box is used because it has collision, so a person can walk on it.
def make_ground(ctx):
    bounds = building_bounds(ctx)
    if bounds is None:
        centre, span = (0.0, 0.0), 0.0
    else:
        low, high = bounds
        centre = ((low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0)
        span = max(high[0] - low[0], high[1] - low[1])
    half = max(GROUND_MIN_HALF_CM, span * GROUND_SPAN_FACTOR)
    shape = ue.load(GROUND_SHAPE)
    if shape is None:
        ue.warn("the engine shape %s was not found, so the starter level has no ground" % GROUND_SHAPE)
        return None
    middle = ground_top(ctx) - GROUND_THICKNESS_CM / 2.0
    actor = ue.actors().spawn_actor_from_object(shape, unreal.Vector(centre[0], centre[1], middle),
                                                unreal.Rotator(0.0, 0.0, 0.0))
    if actor is None:
        ue.warn("Unreal Engine could not place the ground")
        return None
    side = half * 2.0 / 100.0
    try:
        actor.set_actor_scale3d(unreal.Vector(side, side, GROUND_THICKNESS_CM / 100.0))
    except Exception as error:
        ue.warn("could not size the ground: %s" % error)
    component = ue.try_get(actor, "static_mesh_component")
    material = ue.load(GROUND_MATERIAL)
    if component is not None and material is not None:
        try:
            component.set_material(0, material)
        except Exception as error:
            ue.warn("could not give the ground its material: %s" % error)
    return actor


# Returns the hinge of the main door in centimetres in the level, or None: the front most door of the lowest
# floor, where the front is the smallest Y.
def main_door(ctx):
    doors = [piece for piece in ctx.pieces if piece.get("kind") == "door"]
    if not doors:
        return None
    points = [(p["hinge"][0] * 100.0, -p["hinge"][1] * 100.0, p["hinge"][2] * 100.0) for p in doors]
    floor = min(point[2] for point in points)
    ground_floor = [point for point in points if point[2] <= floor + 50.0]
    return min(ground_floor, key=lambda point: point[1])


# Returns where the player starts and the yaw that looks at the house: in front of the main door when the
# building has one, else in front of the front wall.
def start_place(ctx):
    bounds = building_bounds(ctx)
    z = ground_top(ctx) + START_HEIGHT_CM
    if bounds is None:
        return (0.0, -START_FRONT_CM, z), 90.0
    low, high = bounds
    centre = ((low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0)
    door = main_door(ctx)
    if door is None:
        return (centre[0], low[1] - START_FRONT_CM, z), 90.0
    away = (door[0] - centre[0], door[1] - centre[1])
    if abs(away[0]) >= abs(away[1]):
        out = (math.copysign(1.0, away[0]), 0.0)
    else:
        out = (0.0, math.copysign(1.0, away[1]))
    spot = (door[0] + out[0] * START_DISTANCE_CM, door[1] + out[1] * START_DISTANCE_CM, z)
    return spot, math.degrees(math.atan2(-out[1], -out[0]))


# Makes the player start, a short way in front of the main door and turned to face the house.
def make_player_start(ctx):
    spot, yaw = start_place(ctx)
    return spawn(unreal.PlayerStart, spot[0], spot[1], spot[2], (0.0, 0.0, yaw))


ACTORS = (("Sky atmosphere", make_sky_atmosphere, "Lighting"), ("Sky light", make_sky_light, "Lighting"),
          ("Sun", make_sun, "Lighting"), ("Height fog", make_fog, "Lighting"),
          ("Exposure and reflections", make_post_process, "Lighting"),
          ("Reflection capture", make_reflection_capture, "Lighting"), ("Ground", make_ground, "Scene"),
          ("Player start", make_player_start, "Scene"))
