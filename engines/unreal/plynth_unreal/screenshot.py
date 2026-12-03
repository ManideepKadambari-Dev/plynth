import json
import math
import os
import re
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
# The strip reading: a camera aimed at one light strip with nothing else drawn, six sides tried, the pixels read
# on a grid. A pixel at or above STRIP_BRIGHT counts as glowing.
STRIP_SAMPLES_X = 32
STRIP_SAMPLES_Y = 18
STRIP_BRIGHT = 200
STRIP_FILL = 1.3
STRIP_MIN_DISTANCE_CM = 60.0
STRIP_NAME = re.compile(r"light_?strip", re.IGNORECASE)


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
        read_strip(ours, stem)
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


# Aims a camera at the first light strip of the building and writes what it reads to <stem>-strip.json, with
# the picture beside it as <stem>-strip.png. The strip is the only thing drawn, so the reading is its own glow
# and not the light of the night around it. The file says found false when the building has no strip.
def read_strip(ours, stem):
    reading = {"found": False, "samples": STRIP_SAMPLES_X * STRIP_SAMPLES_Y, "bright": 0, "peak": 0.0, "mean": 0.0}
    try:
        strips = strip_actors(ours)
        if strips:
            reading["found"] = True
            reading["actor"] = strips[0].get_actor_label()
            reading.update(best_strip_view(strips[0], stem + "-strip.png"))
    except Exception as error:
        ue.warn("the light strip could not be read: %s" % error)
        reading["error"] = str(error)
    with open(stem + "-strip.json", "w", encoding="utf-8") as handle:
        json.dump(reading, handle, indent=2)
    ue.log("light strip reading: %s" % json.dumps(reading))


# Returns the actors of the building that show a light strip material, sorted by label so the choice is stable.
def strip_actors(ours):
    found = []
    for actor in ours:
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            names = [material.get_name() for material in component.get_materials() if material is not None]
            if any(STRIP_NAME.search(name) for name in names):
                found.append(actor)
                break
    return sorted(found, key=lambda actor: actor.get_actor_label())


# Looks at the actor from each of the six sides, keeps the view with the most glowing samples, writes its
# picture to the path and returns its numbers.
def best_strip_view(actor, path):
    origin, extent = actor.get_actor_bounds(False)
    centre = [origin.x, origin.y, origin.z]
    size = 2.0 * max(extent.x, extent.y, extent.z, 1.0)
    distance = max(STRIP_MIN_DISTANCE_CM, size * STRIP_FILL / (2.0 * math.tan(math.radians(STREET_FIELD_OF_VIEW) / 2.0)))
    best = None
    for direction in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0.2, 1), (0, 0.2, -1)):
        eye = [centre[axis] + direction[axis] * distance for axis in range(3)]
        numbers = strip_view(actor, eye, centre, None)
        if best is None or numbers["bright"] > best[0]["bright"]:
            best = (numbers, eye)
    strip_view(actor, best[1], centre, path)
    return best[0]


# Captures the actor alone from the eye toward the target, reads a grid of pixels and returns how many are glowing,
# the brightest and the mean, as 0 to 255 brightness. With a path the picture is also saved there.
def strip_view(actor, eye, target, path):
    world = ue.editor_world()
    rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*eye), unreal.Vector(*target))
    capture_actor = None
    try:
        texture = unreal.RenderingLibrary.create_render_target2d(
            world, WIDTH, HEIGHT, unreal.TextureRenderTargetFormat.RTF_RGBA8)
        capture_actor = ue.actors().spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(*eye), rotation)
        component = capture_actor.get_editor_property("capture_component2d")
        component.set_editor_property("texture_target", texture)
        component.set_editor_property("fov_angle", STREET_FIELD_OF_VIEW)
        component.set_editor_property("capture_every_frame", False)
        component.set_editor_property("capture_on_movement", False)
        component.set_editor_property("capture_source", capture_source())
        mode = ue.enum_value("SceneCapturePrimitiveRenderMode", "PRM_USE_SHOW_ONLY_LIST")
        if mode is not None and ue.try_set(component, "primitive_render_mode", mode):
            ue.try_set(component, "show_only_actors", [actor])
        ue.try_set(component, "always_persist_rendering_state", True)
        for _ in range(CAPTURES):
            component.capture_scene()
        values = []
        for row in range(STRIP_SAMPLES_Y):
            for column in range(STRIP_SAMPLES_X):
                x = int((column + 0.5) * WIDTH / STRIP_SAMPLES_X)
                y = int((row + 0.5) * HEIGHT / STRIP_SAMPLES_Y)
                pixel = unreal.RenderingLibrary.read_render_target_pixel(world, texture, x, y)
                values.append(0.2126 * pixel.r + 0.7152 * pixel.g + 0.0722 * pixel.b)
        if path:
            folder, name = os.path.split(os.path.abspath(path))
            os.makedirs(folder, exist_ok=True)
            unreal.RenderingLibrary.export_render_target(world, texture, folder, name)
    finally:
        if capture_actor is not None:
            ue.actors().destroy_actor(capture_actor)
    return {"bright": sum(1 for value in values if value >= STRIP_BRIGHT), "peak": max(values),
            "mean": sum(values) / len(values)}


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
