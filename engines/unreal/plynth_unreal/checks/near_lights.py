import math

from .. import game_classes as gc
from .. import lights_near, ue
from ..registry import check
from ..steps import classes
from . import blueprint


# Returns how far from the building's origin, in centimetres, a light template can still show: its max draw distance,
# how far it stands from the origin and its reach, as the engine holds them. The place comes from the plan, since a
# template's relative place reads differently between engine versions.
def template_reach_cm(template, item):
    far = float(ue.try_get(template, "max_draw_distance", 0.0) or 0.0)
    x, y, z = item["values"]["transform"]["location"]
    reach = float(ue.try_get(template, "attenuation_radius", item["values"].get("radius") or 0.0) or 0.0)
    return far, far + math.sqrt(x * x + y * y + z * z) + reach


# Returns what is wrong with the building's near lights component and its lights: the component is missing or holds
# other distances than planned, or a light could still show beyond where the lights hide, which would change the
# picture: it draws at any distance, or farther than the component allows for.
def problems_of(found, planned, lights):
    template = found.get(lights_near.COMPONENT)
    if template is None:
        return ["the Blueprint has no %s component" % lights_near.COMPONENT]
    values = dict((name, float(ue.try_get(template, name, 0.0) or 0.0)) for name in ("NearDistance", "FarDistance",
                                                                                      "Interval"))
    wanted = planned["values"]["data"]
    problems = []
    if values["NearDistance"] < float(wanted["NearDistance"]) - 0.01:
        problems.append("its NearDistance is %g cm for %g planned" % (values["NearDistance"], wanted["NearDistance"]))
    if values["FarDistance"] < values["NearDistance"]:
        problems.append("its FarDistance is shorter than its NearDistance")
    if values["Interval"] <= 0.0:
        problems.append("its Interval is not above 0")
    for item in lights:
        light = found.get(item["name"])
        if light is None:
            continue
        far, reach = template_reach_cm(light, item)
        if far <= 0.0:
            problems.append("%s draws at any distance, so hiding it far away would change the picture" % item["name"])
        elif reach > values["NearDistance"]:
            problems.append("%s can show up to %g m away, beyond the %g m where the lights hide" % (
                item["name"], round(reach / lights_near.CM, 1), round(values["NearDistance"] / lights_near.CM, 1)))
    return problems


# Checks the near lights (on whenever every Plynth light fades out by a max draw distance): the class answers its call,
# the building's Blueprint holds the component with the planned distances, and no light can show beyond the distance
# where the component hides them, so leaving the scene far from the camera never changes the picture.
@check("near_lights", 78)
def run(ctx):
    if "props" not in ctx.groups:
        return "pass", "This send leaves the lights as they are."
    planned_all = getattr(ctx, "components", None) or []
    lights = lights_near.lights_of(planned_all)
    if not lights:
        return "pass", "The building has no Plynth lights."
    if not lights_near.can_hide(lights):
        return "pass", "The building's lights draw at any distance (light distance 0), so they stay in the scene."
    planned = lights_near.component_of(planned_all)
    made = ue.load(gc.class_path("near_lights"))
    if planned is None or made is None:
        return "warning", ("The class %s could not be made, so the building's lights stay in the scene at every "
                           "distance." % gc.NEAR_LIGHTS)
    missing = classes.missing_calls(made, gc.NEAR_LIGHTS_CALLS)
    if missing:
        return "fail", "The class %s %s." % (gc.NEAR_LIGHTS, missing)
    found = blueprint.built(ctx)
    if found is None:
        return "warning", "The building's Blueprint is missing, so its near lights could not be checked."
    problems = problems_of(found, planned, lights)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    return "pass", "The %d lights leave the scene in the game while the camera is more than %g m away, beyond where " \
                   "any of them could show." % (len(lights), round(planned["values"]["data"]["FarDistance"] /
                                                                    lights_near.CM, 1))
