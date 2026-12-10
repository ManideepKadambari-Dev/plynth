import math

import bpy
from mathutils import Matrix, Vector

from . import Step, count, report
from ..registry import BUILD_STEPS

ORDER = 105
MIN_LENGTH = 1e-6
# How soft the edge of a spot lamp's cone is, from 0 (hard) to 1.
SPOT_BLEND = 0.3


# Makes a point light at every light marker, named Light_<floor>_<id>, with the power and colour the job gives,
# then an area light for every straight piece of a light strip, named Light_<strip>_<NN>, then a spot light for
# every entry of spot_lights, named Light_<id>_<NN>. Lights have no fixture mesh: a lamp is a catalog asset, and a
# strip's housing and a downlight's body are build parts.
def run(ctx):
    numbers = {}
    for floor in ctx.params["floors"]:
        for light in floor.get("lights", []):
            try:
                data = bpy.data.lights.new("Light_%s_%s" % (floor["id"], light["id"]), "POINT")
                data.energy = float(light["power"])
                data.color = tuple(light["color"])
                obj = bpy.data.objects.new(data.name, data)
                obj.location = tuple(light["location"])
                obj["plynth_id"] = light["id"]
                obj["plynth_kind"] = "light"
                obj["plynth_light"] = light["kind"]
                ctx.state["collections"][floor["id"]].objects.link(obj)
            except Exception as error:
                report(ctx, "light_failed", "warning", "Light %s could not be made: %s" % (light.get("id"), error),
                       floor["id"], light.get("id"))
                continue
            count(ctx, "lights", floor=floor["id"])
        for light in floor.get("strip_lights", []):
            number = numbers.get(light.get("id"), 0)
            numbers[light.get("id")] = number + 1
            try:
                obj = strip_light(light, "Light_%s_%02d" % (light["id"], number))
                ctx.state["collections"][floor["id"]].objects.link(obj)
            except Exception as error:
                report(ctx, "light_failed", "warning", "A piece of the light strip %s could not be made: %s" % (
                    light.get("id"), error), floor["id"], light.get("id"))
                continue
            count(ctx, "lights", floor=floor["id"])
        for light in floor.get("spot_lights", []):
            number = numbers.get(light.get("id"), 0)
            numbers[light.get("id")] = number + 1
            try:
                obj = spot_light(light, "Light_%s_%02d" % (light["id"], number))
                ctx.state["collections"][floor["id"]].objects.link(obj)
            except Exception as error:
                report(ctx, "light_failed", "warning", "A spot light of %s could not be made: %s" % (
                    light.get("id"), error), floor["id"], light.get("id"))
                continue
            count(ctx, "lights", floor=floor["id"])


# Makes a spot light, such as a downlight of a ceiling fixture or the light of a lamp asset: by its type a spot lamp at
# its position shining the way it faces, its cone as wide as its angle (the default), a point lamp, or a rectangle area
# lamp of the given width and height shining the way it faces. A spot or area lamp shines along its own minus Z.
def spot_light(light, name):
    kind = light.get("type", "spot")
    position = Vector(tuple(float(c) for c in light["position"]))
    if kind == "point":
        data = bpy.data.lights.new(name, "POINT")
        data.energy = float(light["power"])
        data.color = tuple(float(c) for c in light["colour"])
        obj = bpy.data.objects.new(name, data)
        obj.location = position
        obj["plynth_id"] = light["id"]
        obj["plynth_kind"] = "light"
        obj["plynth_light"] = "point"
        return obj
    facing = Vector(tuple(float(c) for c in light["facing"]))
    if facing.length < MIN_LENGTH:
        raise ValueError("it faces no way")
    facing.normalize()
    if kind == "rect":
        data = bpy.data.lights.new(name, "AREA")
        data.shape = "RECTANGLE"
        data.size = float(light["width"])
        data.size_y = float(light["height"])
    else:
        data = bpy.data.lights.new(name, "SPOT")
        data.spot_size = math.radians(float(light["angle"]))
        data.spot_blend = SPOT_BLEND
    data.energy = float(light["power"])
    data.color = tuple(float(c) for c in light["colour"])
    obj = bpy.data.objects.new(name, data)
    matrix = Vector((0.0, 0.0, -1.0)).rotation_difference(facing).to_matrix().to_4x4()
    matrix.translation = position
    obj.matrix_world = matrix
    obj["plynth_id"] = light["id"]
    obj["plynth_kind"] = "light"
    obj["plynth_light"] = kind
    return obj


# Makes the area light of one strip piece: a rectangle as long as the piece and as wide as the strip, in the
# middle of the piece, shining the way it faces. An area light shines along its own minus Z.
def strip_light(light, name):
    start = Vector(tuple(float(c) for c in light["start"]))
    end = Vector(tuple(float(c) for c in light["end"]))
    facing = Vector(tuple(float(c) for c in light["facing"]))
    along = end - start
    if along.length < MIN_LENGTH:
        raise ValueError("it has no length")
    if facing.length < MIN_LENGTH:
        raise ValueError("it faces no way")
    facing.normalize()
    x_axis = along - facing * along.dot(facing)
    if x_axis.length < MIN_LENGTH:
        raise ValueError("it faces along its own length")
    x_axis.normalize()
    z_axis = -facing
    y_axis = z_axis.cross(x_axis)
    data = bpy.data.lights.new(name, "AREA")
    data.shape = "RECTANGLE"
    data.size = along.length
    data.size_y = float(light["width"])
    data.energy = float(light["power"])
    data.color = tuple(float(c) for c in light["colour"])
    obj = bpy.data.objects.new(name, data)
    matrix = Matrix((x_axis, y_axis, z_axis)).transposed().to_4x4()
    matrix.translation = (start + end) / 2.0
    obj.matrix_world = matrix
    obj["plynth_id"] = light["id"]
    obj["plynth_kind"] = "light"
    obj["plynth_light"] = "strip"
    return obj


BUILD_STEPS.register("lights", Step(ORDER, "Adding lights", run))
