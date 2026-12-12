from .. import blueprint_plan as bp
from .. import components, ue
from ..registry import check
from ..steps import blueprint as building_step
from ..steps import data_layers, interior_blueprint as steps
from . import blueprint


# Checks the inside Blueprint, when the send set the inside apart: it holds every planned component as planned, the
# building's Blueprint holds none of them, every building copy in the open level has an interior copy at its place and
# in a World Partition level every interior copy is on the shared data layer.
@check("interior", 61)
def run(ctx):
    items = getattr(ctx, "interior_components", [])
    if not items:
        return "pass", "The send does not set the inside apart."
    name = bp.interior_blueprint_name(ctx.building)
    asset = ue.load(steps.interior_path(ctx))
    if asset is None:
        return "fail", "The Blueprint %s is missing." % name
    _, found = components.read(asset)
    templates = dict((key, template) for key, (_, template) in found.items())
    problems = blueprint.differences(ctx, templates, items)
    house = blueprint.built(ctx) or {}
    inside = sorted(item["name"] for item in items if item["name"] in house)
    if inside:
        problems.append("the building's Blueprint still holds %s" % ", ".join(inside[:5]))
    note = ""
    if ctx.job["level"]["place_actors"]:
        problems += copy_problems(ctx)
        note = data_layer_note(ctx, problems)
    if problems:
        return "fail", "%s: %s." % (name, "; ".join(problems[:10]))
    return "pass", "%s holds %d components%s." % (name, len(items), note)


# Returns what is wrong with the interior copies: a building copy without one, one that stands elsewhere, or one left
# without a building copy.
def copy_problems(ctx):
    houses = building_step.placed_copies(ctx)
    pairs, bare, spare = steps.pair(houses, steps.interior_copies(ctx))
    problems = []
    for house in bare:
        problems.append("%s has no interior copy" % house.get_actor_label())
    for house, inside in pairs:
        if not steps.same_place(house, inside):
            problems.append("%s is not where %s stands" % (inside.get_actor_label(), house.get_actor_label()))
    for inside in spare:
        problems.append("%s has no building copy" % inside.get_actor_label())
    return problems


# Adds to the problems any interior copy that is not on the data layer in a World Partition level, and returns the
# closing words of a passing message.
def data_layer_note(ctx, problems):
    copies = steps.interior_copies(ctx)
    if not copies or not data_layers.partitioned():
        return ""
    try:
        tool = data_layers.subsystem()
        asset = ue.load(data_layers.LAYER_PATH)
        if asset is not None and not data_layers.is_runtime(asset):
            problems.append("%s is not a runtime data layer, so the game never streams the insides" %
                            data_layers.LAYER_PATH)
        instance = tool.get_data_layer_instance(asset) if asset is not None else None
        there = data_layers.members(tool, instance) if instance is not None else set()
    except Exception as error:
        problems.append("the data layer could not be read: %s" % error)
        return ""
    off = [actor.get_actor_label() for actor in copies if actor.get_path_name() not in there]
    if off:
        problems.append("%s not on the data layer" % ", ".join(off[:5]))
        return ""
    return " and %d copies on the data layer" % len(copies)
