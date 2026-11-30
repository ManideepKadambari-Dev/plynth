import math

import bpy

from . import Step, report
from ..registry import BUILD_STEPS

ORDER = 106
SUN_NAME = "Sun"
SUN_KIND = "sun"
SUN_HEIGHT = 20.0
SUN_ANGLE = math.radians(0.53)
WORLD_NAME = "Plynth Sky"
EEVEE_IDS = ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT")
MIN_LENGTH = 1e-6
TOP_REACHED_AT = 0.6


# Adds the sun lamp and the world sky the job asks for to building.blend. A job without lighting, or with a
# sun or a sky of null, adds nothing for that part and the world keeps its neutral look. The sun is marked with
# the kind sun so the FBX files and the exports leave it out.
def run(ctx):
    lighting = ctx.params.get("lighting")
    if not lighting:
        return
    sun = lighting.get("sun")
    if sun:
        try:
            add_sun(ctx, sun)
        except Exception as error:
            report(ctx, "sun_failed", "warning", "The sun could not be made: %s" % error)
    sky = lighting.get("sky")
    if sky:
        try:
            add_sky(sky)
        except Exception as error:
            report(ctx, "sky_failed", "warning", "The sky could not be made: %s" % error)


# Returns a direction as a unit vector, or raises when it is not three numbers or has no length.
def unit_direction(direction):
    if len(direction) != 3:
        raise ValueError("the direction needs three numbers")
    x, y, z = (float(c) for c in direction)
    length = math.sqrt(x * x + y * y + z * z)
    if length < MIN_LENGTH:
        raise ValueError("the direction has no length")
    return x / length, y / length, z / length


# Returns the turn, as a quaternion (w, x, y, z), that takes a lamp's own minus Z, the way it shines, onto the
# unit direction by the shortest way. A sun has no roll to keep.
def shine_rotation(direction):
    dx, dy, dz = direction
    dot = -dz
    if dot < -1.0 + 1e-9:
        return 0.0, 1.0, 0.0, 0.0
    cx, cy, cz = dy, -dx, 0.0
    w = 1.0 + dot
    length = math.sqrt(w * w + cx * cx + cy * cy + cz * cz)
    return w / length, cx / length, cy / length, cz / length


# Makes the Sun lamp in the scene collection, turned to shine along the job's direction, with its strength.
def add_sun(ctx, sun):
    direction = unit_direction(sun["direction"])
    energy = float(sun["energy"])
    if energy < 0.0:
        raise ValueError("the strength is below zero")
    data = bpy.data.lights.new(SUN_NAME, "SUN")
    data.energy = energy
    data.angle = SUN_ANGLE
    obj = bpy.data.objects.new(SUN_NAME, data)
    obj.location = (0.0, 0.0, SUN_HEIGHT)
    obj.rotation_mode = "QUATERNION"
    obj.rotation_quaternion = shine_rotation(direction)
    obj["plynth_kind"] = SUN_KIND
    obj["plynth_id"] = SUN_NAME
    bpy.context.scene.collection.objects.link(obj)


# Returns three numbers from 0 to 1, or raises.
def colour_of(value):
    if len(value) != 3:
        raise ValueError("a colour needs three numbers")
    return tuple(min(1.0, max(0.0, float(c))) for c in value)


# Makes the world a sky that fades from the horizon colour to the top colour, with the job's strength, and
# turns on Eevee when this Blender has it. The sky reads the direction of each ray: at and below the horizon it
# is the horizon colour and it reaches the top colour a little above the middle of the sky.
def add_sky(sky):
    strength = float(sky["strength"])
    if strength < 0.0:
        raise ValueError("the strength is below zero")
    top = colour_of(sky["top_colour"])
    horizon = colour_of(sky["horizon_colour"])
    world = bpy.data.worlds.get(WORLD_NAME) or bpy.data.worlds.new(WORLD_NAME)
    try:
        world.use_nodes = True
    except Exception:
        pass
    tree = world.node_tree
    tree.nodes.clear()
    coords = tree.nodes.new("ShaderNodeTexCoord")
    split = tree.nodes.new("ShaderNodeSeparateXYZ")
    ramp = tree.nodes.new("ShaderNodeMapRange")
    mix = tree.nodes.new("ShaderNodeMix")
    background = tree.nodes.new("ShaderNodeBackground")
    output = tree.nodes.new("ShaderNodeOutputWorld")
    tree.links.new(coords.outputs["Object"], split.inputs["Vector"])
    tree.links.new(split.outputs["Z"], ramp.inputs["Value"])
    ramp.clamp = True
    ramp.inputs["From Min"].default_value = 0.0
    ramp.inputs["From Max"].default_value = TOP_REACHED_AT
    ramp.inputs["To Min"].default_value = 0.0
    ramp.inputs["To Max"].default_value = 1.0
    mix.data_type = "RGBA"
    mix.blend_type = "MIX"
    mix.inputs[0].default_value = 0.0
    mix.inputs[6].default_value = horizon + (1.0,)
    mix.inputs[7].default_value = top + (1.0,)
    tree.links.new(ramp.outputs["Result"], mix.inputs[0])
    tree.links.new(mix.outputs[2], background.inputs["Color"])
    background.inputs["Strength"].default_value = strength
    tree.links.new(background.outputs["Background"], output.inputs["Surface"])
    bpy.context.scene.world = world
    select_eevee()


# Selects Eevee. The id changed between Blender versions, so each known one is tried; none is not an error.
def select_eevee():
    for engine in EEVEE_IDS:
        try:
            bpy.context.scene.render.engine = engine
            return True
        except (TypeError, ValueError):
            continue
    return False


BUILD_STEPS.register("lighting", Step(ORDER, "Adding sun and sky", run))
