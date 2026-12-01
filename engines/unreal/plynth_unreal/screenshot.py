import math
import os
import time

import unreal

from . import ue
from .steps.level import has_tag
from .steps.starter_level import recapture_sky

WIDTH = 1280
HEIGHT = 720
FIELD_OF_VIEW = 50.0
CAPTURES = 16
STREET_FIELD_OF_VIEW = 75.0
EYE_HEIGHT_CM = 170.0
# How far in front of the front walls the street picture is taken: past the front garden and across the road.
STREET_DISTANCE_CM = 1600.0
# A level whose sun is dimmer than this is a night scene, where the picture is the close street view so thin light
# strips under the overhangs are seen big enough to glow.
NIGHT_SUN_LUX = 3.0
NIGHT_DISTANCE_CM = 900.0


# Saves a picture of the building in the open level to the path with a scene capture placed to see all of
# its actors, and returns the path, or None when no picture could be made. When the job gives the walls'
# bounds it also saves a street picture beside it, named with -street. The capture actors are removed.
def take(ctx, path):
    tag = ctx.job["level"]["tag"]
    ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]
    if not ours:
        ue.warn("no actor of the building is in the level, so there is no picture")
        return None
    bounds = (ctx.job.get("checks") or {}).get("expected_bounds")
    if bounds is not None and is_night():
        eye, target = street_view(bounds, NIGHT_DISTANCE_CM)
        capture(path, eye, target, STREET_FIELD_OF_VIEW)
        wait_for_rendering()
        made = capture(path, eye, target, STREET_FIELD_OF_VIEW)
        stem, extension = os.path.splitext(path)
        far_eye, far_target = street_view(bounds)
        capture(stem + "-street" + extension, far_eye, far_target, STREET_FIELD_OF_VIEW)
        return made
    center, radius = view_of(ours)
    direction = view_direction()
    distance = radius / math.sin(math.radians(FIELD_OF_VIEW) / 2.0) * 1.05
    location = [center[axis] + direction[axis] * distance for axis in range(3)]
    # The engine only asks for the shaders of a new material the first time it is drawn, so one picture is drawn
    # and thrown away before waiting for the shaders, or the waiting has nothing to wait for.
    recapture_sky()
    capture(path, location, center, FIELD_OF_VIEW)
    wait_for_rendering()
    recapture_sky()
    made = capture(path, location, center, FIELD_OF_VIEW)
    if made and bounds is not None:
        stem, extension = os.path.splitext(path)
        eye, target = street_view(bounds)
        capture(stem + "-street" + extension, eye, target, STREET_FIELD_OF_VIEW)
    return made


# Returns True when the level's sun is dim, which is how a night scene is lit.
def is_night():
    for actor in ue.actors().get_all_level_actors():
        if isinstance(actor, unreal.DirectionalLight):
            lux = ue.try_get(actor.get_editor_property("directional_light_component"), "intensity")
            return lux is not None and float(lux) < NIGHT_SUN_LUX
    return False


# Returns where a person standing across the road stands and the point they look at, in centimetres. The
# front is the side at the top of the plan drawing, which is the smallest Y in Unreal.
def street_view(bounds, distance=STREET_DISTANCE_CM):
    low = [value * 100.0 for value in bounds["min"]]
    high = [value * 100.0 for value in bounds["max"]]
    front = -high[1]
    middle_x = (low[0] + high[0]) / 2.0
    target = [middle_x, front, min(high[2], low[2] + 400.0)]
    eye = [middle_x, front - distance, low[2] + EYE_HEIGHT_CM]
    return eye, target


# Saves what a camera at the location sees looking at the target to the path, and returns the path, or None.
def capture(path, location, target, field_of_view):
    world = ue.editor_world()
    folder, name = os.path.split(os.path.abspath(path))
    os.makedirs(folder, exist_ok=True)
    if os.path.isfile(path):
        os.remove(path)
    rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*location), unreal.Vector(*target))
    actor = None
    try:
        texture = unreal.RenderingLibrary.create_render_target2d(
            world, WIDTH, HEIGHT, unreal.TextureRenderTargetFormat.RTF_RGBA8)
        actor = ue.actors().spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(*location), rotation)
        component = actor.get_editor_property("capture_component2d")
        component.set_editor_property("texture_target", texture)
        component.set_editor_property("fov_angle", field_of_view)
        component.set_editor_property("capture_every_frame", False)
        component.set_editor_property("capture_on_movement", False)
        component.set_editor_property("capture_source", capture_source())
        # Lumen lighting and the exposure need a rendering state kept between captures, and Lumen builds up its
        # light over several frames, so the scene is captured a few times and the last one is kept.
        ue.try_set(component, "always_persist_rendering_state", True)
        for _ in range(CAPTURES):
            component.capture_scene()
        unreal.RenderingLibrary.export_render_target(world, texture, folder, name)
    except Exception as error:
        ue.warn("the picture of the level could not be made: %s" % error)
    finally:
        if actor is not None:
            ue.actors().destroy_actor(actor)
    return path if os.path.isfile(path) else None


# Waits until the engine has compiled every shader and asset and streamed every texture, so the picture shows
# the real materials instead of the grey placeholder. The engine call blocks until all of it is done; the send's
# own time limit bounds it. The time it took goes to the output log.
def wait_for_rendering():
    started = time.monotonic()
    try:
        unreal.AutomationLibrary.finish_loading_before_screenshot()
    except Exception as error:
        ue.warn("could not wait for shaders and textures before the picture: %s" % error)
        return
    ue.log("shaders and textures were ready for the picture after %.1f s" % (time.monotonic() - started))


# Returns the direction from the building to the camera: from the side the sun shines on, turned toward the
# second lit side so two walls show, and from above. Without a sun it keeps a fixed corner view.
def view_direction():
    sun = next((actor for actor in ue.actors().get_all_level_actors() if isinstance(actor, unreal.DirectionalLight)),
               None)
    if sun is None:
        return normalized((-1.0, -1.3, 0.8))
    forward = sun.get_actor_forward_vector()
    x, y = -float(forward.x), -float(forward.y)
    if abs(x) < 1e-3 and abs(y) < 1e-3:
        return normalized((-1.0, -1.3, 0.8))
    x, y = normalized((x, y))
    if abs(x) >= abs(y):
        y += math.copysign(0.6, y)
    else:
        x += math.copysign(0.6, x)
    x, y = normalized((x, y))
    return normalized((x, y, 0.5))


# Returns the middle of the actors' bounds and the radius of a ball around them, in centimetres.
def view_of(actors):
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    for actor in actors:
        origin, extent = actor.get_actor_bounds(False)
        for axis, (o, e) in enumerate(((origin.x, extent.x), (origin.y, extent.y), (origin.z, extent.z))):
            low[axis] = min(low[axis], o - e)
            high[axis] = max(high[axis], o + e)
    center = [(low[axis] + high[axis]) / 2.0 for axis in range(3)]
    radius = max(100.0, 0.5 * math.sqrt(sum((high[axis] - low[axis]) ** 2 for axis in range(3))))
    return center, radius


# Returns a vector scaled to length one.
def normalized(vector):
    length = math.sqrt(sum(value * value for value in vector))
    return tuple(value / length for value in vector)


# Returns the lit final image when the level has a light, else the plain surface colors, so a level without
# lights still gives a picture that shows the building.
def capture_source():
    has_light = any(isinstance(actor, unreal.Light) for actor in ue.actors().get_all_level_actors())
    name = "SCS_FINAL_COLOR_LDR" if has_light else "SCS_BASE_COLOR"
    return getattr(unreal.SceneCaptureSource, name)
