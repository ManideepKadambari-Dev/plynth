import json
import math

import unreal

from .. import placements_file, ue
from ..errors import LinkError
from ..registry import step
from .level import attach, has_tag, transaction
from .starter_level import make_movable

GAMEPLAY_SUFFIX = "_gameplay.json"
GAMEPLAY_FORMAT = "plynth-gameplay"
CM = 100.0
# Blender gives a strip piece's power in watts as Blender's own light power. At 100 lumens a watt the night test
# picture blew out, so one Blender watt becomes 10 lumens, which matches how bright the strips look in Blender.
LUMENS_PER_WATT = 10.0
# The light reaches as far as it still gives this much light (lux) straight in front, within the limits below.
REACH_LUX = 5.0
MIN_RADIUS_CM = 200.0
MAX_RADIUS_CM = 1500.0
# The colour Plynth gives a strip when the file names none, the same as the build's.
DEFAULT_COLOUR = (1.0, 0.9, 0.8)
SHORTEST = 1e-6


# Returns the tag every strip light of the building carries. It is not the building's own tag, so the level step
# and the actors check leave the lights alone.
def lights_tag(ctx):
    return ctx.job["level"]["tag"] + ":Lights"


# Returns the name of the gameplay data file the job lists among its data files, or None.
def gameplay_name(ctx):
    for name in ctx.job["data_files"]:
        if name.lower().endswith(GAMEPLAY_SUFFIX):
            return name
    return None


# Returns three numbers from a value, or None when it is not three numbers.
def three(value):
    if not isinstance(value, list) or len(value) != 3:
        return None
    if not all(isinstance(n, (int, float)) and not isinstance(n, bool) for n in value):
        return None
    return [float(n) for n in value]


# Returns the lights listed in the gameplay data file. Raises import_failed when the file cannot be read.
def read_lights(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("import_failed", "The gameplay data file %s could not be read: %s" % (path, error))
    if not isinstance(data, dict) or data.get("format") != GAMEPLAY_FORMAT or not isinstance(data.get("lights"), list):
        raise LinkError("import_failed", "The gameplay data file %s is not a Plynth gameplay file." % path)
    return data["lights"]


# Reads the strip pieces of the gameplay data file: the lights with kind "strip". A piece with missing or broken
# values is left out with a warning. Raises import_failed when the file cannot be read.
def read_strips(path):
    strips = []
    for light in read_lights(path):
        if not isinstance(light, dict) or light.get("kind") != "strip":
            continue
        start, end, facing = three(light.get("start")), three(light.get("end")), three(light.get("facing"))
        width, power = light.get("width"), light.get("power")
        if (start is None or end is None or facing is None or not isinstance(light.get("id"), str)
                or isinstance(width, bool) or not isinstance(width, (int, float)) or width <= 0.0
                or isinstance(power, bool) or not isinstance(power, (int, float)) or power < 0.0):
            ue.warn("a light strip piece of the gameplay data file has broken values and gets no light")
            continue
        colour = three(light.get("colour")) or list(DEFAULT_COLOUR)
        shadow, reach = budget_values(light)
        strips.append({"id": light["id"], "start": start, "end": end, "facing": facing, "width": float(width),
                       "power": float(power), "colour": colour, "shadow": shadow, "reach": reach})
    return strips


# Reads the light budget's choices of a gameplay file light (issue 252): whether it casts shadows (true when the file
# says nothing) and its range in centimetres, or None when the file gives none.
def budget_values(light):
    shadow = light.get("shadow")
    reach = light.get("range")
    valid = isinstance(reach, (int, float)) and not isinstance(reach, bool) and reach > 0.0
    return (shadow if isinstance(shadow, bool) else True), (float(reach) * CM if valid else None)


# Returns a point or direction of the building's frame (metres, Z up) in Unreal's (centimetres, Y mirrored).
def to_unreal(vector, scale=1.0):
    return [vector[0] * scale, -vector[1] * scale, vector[2] * scale]


# Returns a vector scaled to length one, or None when it has no length.
def unit(vector):
    size = math.sqrt(sum(part * part for part in vector))
    return None if size < SHORTEST else [part / size for part in vector]


# Returns the cross product of two vectors.
def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


# Returns how far a light of so many lumens reaches, in centimetres.
def reach_cm(lumens):
    candela = lumens / math.pi
    return max(MIN_RADIUS_CM, min(MAX_RADIUS_CM, math.sqrt(candela / REACH_LUX) * CM))


# Works out the light of one strip piece in the building's frame in Unreal units: a rectangle as long as the piece
# and as wide as the strip, in its middle, shining the way it faces. A rect light shines along its own X axis
# with its width along Y and its height along Z. Returns None when the piece has no length or no facing.
def piece_light(strip, label):
    start, end = to_unreal(strip["start"], CM), to_unreal(strip["end"], CM)
    along = [end[i] - start[i] for i in range(3)]
    facing = unit(to_unreal(strip["facing"]))
    if facing is None:
        return None
    dot = sum(along[i] * facing[i] for i in range(3))
    across = unit([along[i] - facing[i] * dot for i in range(3)])
    if across is None:
        return None
    length = math.sqrt(sum(part * part for part in along))
    rotation = placements_file.rotator(placements_file.quaternion([facing, across, cross(facing, across)]))
    lumens = strip["power"] * LUMENS_PER_WATT
    return {"label": label, "id": strip["id"], "location": [(start[i] + end[i]) / 2.0 for i in range(3)],
            "rotation": rotation, "length": length, "width": strip["width"] * CM, "lumens": lumens,
            "radius": strip.get("reach") or reach_cm(lumens), "colour": strip["colour"],
            "shadow": strip.get("shadow", True)}


# Returns the planned light of every strip piece, labelled <building>_Light_<strip>_<NN> with the pieces of a
# strip numbered in file order, as the build names them.
def plan(ctx, strips):
    numbers = {}
    planned = []
    for strip in strips:
        number = numbers.get(strip["id"], 0)
        numbers[strip["id"]] = number + 1
        light = piece_light(strip, "%s_Light_%s_%02d" % (ctx.building, strip["id"], number))
        if light is None:
            ue.warn("the light strip %s has a piece with no length or no facing, which gets no light" % strip["id"])
            continue
        planned.append(light)
    return planned


# Returns the actor the building's lights follow: the first group's actor, else any actor of the building.
def building_actor(ctx):
    tag = ctx.job["level"]["tag"]
    first = ctx.job["meshes"][0]["actor"]
    ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]
    for actor in ours:
        if actor.get_actor_label() == first:
            return actor
    return ours[0] if ours else None


# Returns the place and turn of a light in the level, following the building's actor when there is one.
def level_place(light, base):
    location = unreal.Vector(*light["location"])
    pitch, yaw, roll = light["rotation"]
    rotation = unreal.Rotator(roll, pitch, yaw)
    if base is None:
        return location, rotation
    location = base.get_actor_transform().transform_location(location)
    try:
        rotation = unreal.MathLibrary.compose_rotators(rotation, base.get_actor_rotation())
    except Exception as error:
        ue.warn("could not turn %s with the building: %s" % (light["label"], error))
    return location, rotation


# Gives every light strip piece a rect light in the open level, so the strips light the rooms round them, and
# removes the lights of pieces that are gone. Needs the gameplay data file, so with the gameplay data switched
# off the building has no strip lights. A light that is already there is set again in place, so a send never
# makes a second one. The level is not saved.
@step("strip_lights", 105, "level_failed")
def run(ctx):
    name = gameplay_name(ctx)
    ctx.strip_lights = plan(ctx, read_strips(ctx.source(name))) if name is not None else []
    tag = lights_tag(ctx)
    wanted = dict((light["label"], light) for light in ctx.strip_lights)
    with transaction("Plynth: update the strip lights of %s" % ctx.building):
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
        base = building_actor(ctx)
        for label, light in wanted.items():
            location, rotation = level_place(light, base)
            actor = kept.get(label)
            action = "kept"
            if actor is None:
                actor = spawn_light(ctx, label, tag, location, rotation)
                action = "spawned"
            else:
                place(actor, location, rotation)
            attach(actor, base)
            set_light(actor, light)
            ctx.result.actor(label, "", action)


# Spawns a light, a rect light unless another class is given, with the label, the tag and the building's
# outliner folder.
def spawn_light(ctx, label, tag, location, rotation, light_class=None):
    actor = ue.actors().spawn_actor_from_class(light_class or unreal.RectLight, location, rotation)
    if actor is None:
        raise LinkError("level_failed", "Unreal Engine could not place the light %s in the level." % label)
    actor.set_actor_label(label)
    actor.set_editor_property("tags", [unreal.Name(tag)])
    try:
        actor.set_folder_path(unreal.Name("Plynth/" + ctx.building))
    except Exception as error:
        ue.warn("could not put %s in an outliner folder: %s" % (label, error))
    return actor


# Moves a light that is already there to where its strip piece now is.
def place(actor, location, rotation):
    try:
        actor.set_actor_location_and_rotation(location, rotation, False, False)
    except Exception as error:
        ue.warn("could not move %s: %s" % (actor.get_actor_label(), error))


# Sets the light's size, brightness in lumens, reach, colour and shadows. It moves, like the starter level's
# lights, so it needs no light build.
def set_light(actor, light):
    component = ue.try_get(actor, "rect_light_component")
    if component is None:
        found = actor.get_components_by_class(unreal.RectLightComponent)
        component = found[0] if found else None
    if component is None:
        ue.warn("the light %s has no rect light component to set" % light["label"])
        return
    make_movable(component)
    units = ue.enum_value("LightUnits", "LUMENS")
    if units is not None:
        ue.try_set(component, "intensity_units", units)
    else:
        ue.warn("this engine has no lumens for lights, so %s keeps its own brightness units" % light["label"])
    ue.try_set(component, "intensity", light["lumens"])
    ue.try_set(component, "source_width", light["length"])
    ue.try_set(component, "source_height", light["width"])
    ue.try_set(component, "attenuation_radius", light["radius"])
    ue.try_set(component, "cast_shadows", light.get("shadow", True))
    red, green, blue = light["colour"]
    try:
        component.set_light_color(unreal.LinearColor(red, green, blue, 1.0), True)
    except Exception as error:
        ue.warn("could not set the colour of %s: %s" % (light["label"], error))
