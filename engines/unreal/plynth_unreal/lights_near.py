import math

from . import blueprint_plan as bp
from . import game_classes as gc

# Every Plynth light fades out by its max draw distance (the link's light distance, twice that outside), so far from the
# camera it draws nothing, yet the engine still keeps it in the scene and pays for it every frame. The near lights
# component of a building hides its lights in the game while the camera is beyond the distance where the farthest of
# them could still show, and shows them again before the camera comes that close, so the picture never changes. In the
# editor, when the game is not running, it does nothing.
COMPONENT = "NearLights"
# How much farther than the farthest light could show the camera must be before the lights hide, in centimetres: room
# for a camera that moves up to 40 m a second between two looks, so a light is always back before it could fade in.
MARGIN_CM = 2000.0
# How much farther again the camera must go before lights that came back hide again, so standing on the edge does not
# swap them back and forth.
HYSTERESIS_CM = 500.0
# How often each building looks where the camera is, in seconds.
INTERVAL_S = 0.5
# The engine setting that scales every light's max draw distance; the component looks that much farther when it is
# above 1.
DRAW_SCALE = "r.LightMaxDrawDistanceScale"
CM = 100.0


# Returns the lights of a list of planned components that the component looks after: Plynth's own light components.
# A user's light class placed instead (a child actor) is left alone.
def lights_of(specs):
    return [item for item in specs or [] if item["kind"] == "light"]


# True when every one of the lights fades out by a max draw distance, so they can be hidden beyond it with no change to
# the picture. A light that draws at any distance (the link's light distance 0) keeps the building's lights as they are.
def can_hide(lights):
    return bool(lights) and all(float(item["values"].get("max_draw_cm") or 0.0) > 0.0 for item in lights)


# Returns how far from the building's origin, in centimetres, a light can still show: its max draw distance, plus how
# far it stands from the origin, plus its reach, since the engine fades a light by the middle of its bounds, which for a
# spot light lies out along its cone.
def light_reach_cm(item):
    values = item["values"]
    x, y, z = values["transform"]["location"]
    return float(values["max_draw_cm"]) + math.sqrt(x * x + y * y + z * z) + float(values.get("radius") or 0.0)


# Returns the values of the near lights component for the lights: within NearDistance of the camera they show, beyond
# FarDistance they hide, and it looks every Interval seconds.
def data(lights):
    near = round(max(light_reach_cm(item) for item in lights) + MARGIN_CM, 2)
    return {"NearDistance": near, "FarDistance": round(near + HYSTERESIS_CM, 2), "Interval": INTERVAL_S}


# Returns the near lights component for a list of planned components, or None when it has no lights that can hide.
def spec_for(specs):
    lights = lights_of(specs)
    if not can_hide(lights):
        return None
    return bp.spec(COMPONENT, "near_lights", "props", component_class=gc.class_path("near_lights"), data=data(lights))


# Returns the components with the near lights component added when the lights can hide, and taken out when they no
# longer can. Without the class (made is False) the lights stay as they are.
def convert(specs, made=True):
    out = [item for item in specs if item["kind"] != "near_lights"]
    found = spec_for(out) if made else None
    if found is not None:
        out.append(found)
    return out


# Returns the near lights component of a list of planned components, or None.
def component_of(specs):
    for item in specs or []:
        if item["kind"] == "near_lights":
            return item
    return None


# True when the camera at a distance in centimetres from the building sees its lights, as the component decides: within
# NearDistance while they are hidden, within FarDistance while they show, both scaled up with the engine's max draw
# distance scale when it is above 1.
def shows(values, distance_cm, lit, scale=1.0):
    limit = float(values["FarDistance"] if lit else values["NearDistance"])
    if scale > 1.0:
        limit *= scale
    return limit > distance_cm
