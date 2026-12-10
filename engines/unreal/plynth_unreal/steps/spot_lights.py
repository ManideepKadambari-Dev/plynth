from .. import placements_file, ue
from . import strip_lights as strips

# The full cone may not open wider than this in Unreal Engine, which takes half of it as the outer cone angle.
MAX_HALF_ANGLE = 80.0
# How soft the edge of the cone is, the same as the build's spot lamps: the inner cone is this much narrower.
SPOT_BLEND = 0.3
# A downlight hangs near the ceiling, so its light must reach at least the floor below it.
MIN_RADIUS_CM = 500.0


# Reads the spot lights of the gameplay data file: the lights with kind "spot". A light with missing or broken
# values is left out with a warning. Raises import_failed when the file cannot be read.
def read_spots(path):
    spots = []
    for light in strips.read_lights(path):
        if not isinstance(light, dict) or light.get("kind") != "spot":
            continue
        position, facing = strips.three(light.get("position")), strips.three(light.get("facing"))
        angle, power = light.get("angle"), light.get("power")
        if (position is None or facing is None or not isinstance(light.get("id"), str)
                or isinstance(angle, bool) or not isinstance(angle, (int, float)) or angle <= 0.0
                or isinstance(power, bool) or not isinstance(power, (int, float)) or power < 0.0):
            ue.warn("a spot light of the gameplay data file has broken values and gets no light")
            continue
        colour = strips.three(light.get("colour")) or list(strips.DEFAULT_COLOUR)
        spots.append({"id": light["id"], "position": position, "facing": facing, "angle": float(angle),
                      "power": float(power), "colour": colour})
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
    return {"label": label, "id": spot["id"], "location": strips.to_unreal(spot["position"], strips.CM),
            "rotation": rotation, "outer": outer, "inner": outer * (1.0 - SPOT_BLEND), "lumens": lumens,
            "radius": max(MIN_RADIUS_CM, strips.reach_cm(lumens)), "colour": spot["colour"]}


# Returns the planned light of every spot light, labelled <building>_Spot_<id>_<NN> with the lights of one
# fixture set numbered in file order.
def plan(ctx, spots):
    numbers = {}
    planned = []
    for spot in spots:
        number = numbers.get(spot["id"], 0)
        numbers[spot["id"]] = number + 1
        light = spot_light(spot, "%s_Spot_%s_%02d" % (ctx.building, spot["id"], number))
        if light is None:
            ue.warn("a spot light of %s faces no way and gets no light" % spot["id"])
            continue
        planned.append(light)
    return planned
