import unreal

from .. import placements_file, ue
from ..registry import step
from . import strip_lights as strips
from .level import attach, has_tag, transaction
from .starter_level import make_movable

# The full cone may not open wider than this in Unreal Engine, which takes half of it as the outer cone angle.
MAX_HALF_ANGLE = 80.0
# How soft the edge of the cone is, the same as the build's spot lamps: the inner cone is this much narrower.
SPOT_BLEND = 0.3
# A downlight hangs near the ceiling, so its light must reach at least the floor below it.
MIN_RADIUS_CM = 500.0


# Returns the tag every spot light of the building carries. It differs from the strip lights' tag, so neither
# step removes the other's lights.
def spots_tag(ctx):
    return ctx.job["level"]["tag"] + ":Spots"


# The kinds of the gameplay data file that are lamps placed as spot-like lights, and the label word and engine class
# name of each: a spot light, and the point and rect lights of lamp assets.
LAMP_KINDS = {"spot": "Spot", "point": "Point", "rect": "Rect"}


# Reads the spot, point and rect lights of the gameplay data file: the lights with kind "spot", "point" or "rect". A light
# with missing or broken values is left out with a warning. Raises import_failed when the file cannot be read.
def read_spots(path):
    spots = []
    for light in strips.read_lights(path):
        if not isinstance(light, dict) or light.get("kind") not in LAMP_KINDS:
            continue
        kind = light["kind"]
        position = strips.three(light.get("position"))
        facing = strips.three(light.get("facing")) if kind != "point" else [0.0, 0.0, -1.0]
        angle, power = light.get("angle"), light.get("power")
        width, height = light.get("width"), light.get("height")
        broken = position is None or facing is None or not isinstance(light.get("id"), str)
        broken = broken or isinstance(power, bool) or not isinstance(power, (int, float)) or power < 0.0
        if kind == "spot":
            broken = broken or isinstance(angle, bool) or not isinstance(angle, (int, float)) or angle <= 0.0
        if kind == "rect":
            for size in (width, height):
                broken = broken or isinstance(size, bool) or not isinstance(size, (int, float)) or size <= 0.0
        if broken:
            ue.warn("a %s light of the gameplay data file has broken values and gets no light" % kind)
            continue
        colour = strips.three(light.get("colour")) or list(strips.DEFAULT_COLOUR)
        shadow, reach = strips.budget_values(light)
        spots.append({"id": light["id"], "kind": kind, "shadow": shadow, "reach": reach, "position": position, "facing": facing,
                      "angle": float(angle) if kind == "spot" else 0.0, "power": float(power), "colour": colour,
                      "width": float(width) if kind == "rect" else 0.0, "height": float(height) if kind == "rect" else 0.0})
    return spots


# Works out one spot light in the building's frame in Unreal units: at its position, its X axis turned the way
# it shines, which is the way an Unreal spot light shines. Returns None when it faces no way.
def spot_light(spot, label):
    facing = strips.unit(strips.to_unreal(spot["facing"]))
    if facing is None:
        return None
    helper = [1.0, 0.0, 0.0] if abs(facing[0]) < 0.9 else [0.0, 1.0, 0.0]
    dot = sum(helper[i] * facing[i] for i in range(3))
    across = strips.unit([helper[i] - facing[i] * dot for i in range(3)])
    rotation = placements_file.rotator(placements_file.quaternion([facing, across, strips.cross(facing, across)]))
    lumens = spot["power"] * strips.LUMENS_PER_WATT
    outer = min(MAX_HALF_ANGLE, spot["angle"] / 2.0)
    return {"label": label, "id": spot["id"], "kind": spot.get("kind", "spot"), "location": strips.to_unreal(spot["position"], strips.CM),
            "rotation": rotation, "outer": outer, "inner": outer * (1.0 - SPOT_BLEND), "lumens": lumens,
            "radius": spot.get("reach") or max(MIN_RADIUS_CM, strips.reach_cm(lumens)), "colour": spot["colour"],
            "shadow": spot.get("shadow", True),
            "length": spot.get("width", 0.0) * strips.CM, "width": spot.get("height", 0.0) * strips.CM}


# Returns the planned light of every spot light, labelled <building>_Spot_<id>_<NN> with the lights of one
# fixture set numbered in file order. Point and rect lights of lamp assets are labelled _Point_ and _Rect_ the same way.
def plan(ctx, spots):
    numbers = {}
    planned = []
    for spot in spots:
        number = numbers.get(spot["id"], 0)
        numbers[spot["id"]] = number + 1
        light = spot_light(spot, "%s_%s_%s_%02d" % (ctx.building, LAMP_KINDS[spot["kind"]], spot["id"], number))
        if light is None:
            ue.warn("a spot light of %s faces no way and gets no light" % spot["id"])
            continue
        planned.append(light)
    return planned


# Gives every spot light of the gameplay data file, such as each downlight of a ceiling fixture set, a spot light
# in the open level and removes the lights of spots that are gone. Like the strip lights it needs the gameplay
# data file, sets a light that is already there again in place, and does not save the level.
@step("spot_lights", 105, "level_failed")
def run(ctx):
    name = strips.gameplay_name(ctx)
    ctx.spot_lights = plan(ctx, read_spots(ctx.source(name))) if name is not None else []
    tag = spots_tag(ctx)
    wanted = dict((light["label"], light) for light in ctx.spot_lights)
    with transaction("Plynth: update the spot lights of %s" % ctx.building):
        kept = {}
        for actor in [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]:
            label = actor.get_actor_label()
            if label in wanted and label not in kept:
                kept[label] = actor
                continue
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, "", "removed")
        if not ctx.job["level"]["place_actors"]:
            return
        base = strips.building_actor(ctx)
        for label, light in wanted.items():
            location, rotation = strips.level_place(light, base)
            actor = kept.get(label)
            action = "kept"
            if actor is None:
                actor = strips.spawn_light(ctx, label, tag, location, rotation, light_class(light["kind"]))
                action = "spawned"
            else:
                strips.place(actor, location, rotation)
            attach(actor, base)
            set_light(actor, light)
            ctx.result.actor(label, "", action)


# Returns the engine's actor class for a kind of lamp light: a spot light, a point light or a rect light.
def light_class(kind):
    return {"spot": unreal.SpotLight, "point": getattr(unreal, "PointLight", unreal.SpotLight),
            "rect": unreal.RectLight}[kind]


# Sets the light's brightness in lumens, reach, colour and shadows, and by its kind the spot's cone or the rect's size. It
# moves, like the strip lights, so it needs no light build.
def set_light(actor, light):
    if light["kind"] == "rect":
        strips.set_light(actor, light)
        return
    if light["kind"] == "point":
        set_point_light(actor, light)
        return
    component = ue.try_get(actor, "spot_light_component")
    if component is None:
        found = actor.get_components_by_class(unreal.SpotLightComponent)
        component = found[0] if found else None
    if component is None:
        ue.warn("the light %s has no spot light component to set" % light["label"])
        return
    make_movable(component)
    units = ue.enum_value("LightUnits", "LUMENS")
    if units is not None:
        ue.try_set(component, "intensity_units", units)
    else:
        ue.warn("this engine has no lumens for lights, so %s keeps its own brightness units" % light["label"])
    ue.try_set(component, "intensity", light["lumens"])
    ue.try_set(component, "outer_cone_angle", light["outer"])
    ue.try_set(component, "inner_cone_angle", light["inner"])
    ue.try_set(component, "attenuation_radius", light["radius"])
    ue.try_set(component, "cast_shadows", light.get("shadow", True))
    red, green, blue = light["colour"]
    try:
        component.set_light_color(unreal.LinearColor(red, green, blue, 1.0), True)
    except Exception as error:
        ue.warn("could not set the colour of %s: %s" % (light["label"], error))


# Sets a point light's brightness in lumens, reach, colour and shadows.
def set_point_light(actor, light):
    component = ue.try_get(actor, "point_light_component")
    if component is None:
        found = actor.get_components_by_class(getattr(unreal, "PointLightComponent", object))
        component = found[0] if found else None
    if component is None:
        ue.warn("the light %s has no point light component to set" % light["label"])
        return
    make_movable(component)
    units = ue.enum_value("LightUnits", "LUMENS")
    if units is not None:
        ue.try_set(component, "intensity_units", units)
    ue.try_set(component, "intensity", light["lumens"])
    ue.try_set(component, "attenuation_radius", light["radius"])
    ue.try_set(component, "cast_shadows", light.get("shadow", True))
    red, green, blue = light["colour"]
    try:
        component.set_light_color(unreal.LinearColor(red, green, blue, 1.0), True)
    except Exception as error:
        ue.warn("could not set the colour of %s: %s" % (light["label"], error))
