from .. import blueprint_plan as bp
from .. import components, interior_floors, ue
from ..registry import check
from ..steps import blueprint as building_step
from ..steps import data_layers, interior_blueprint as steps
from . import blueprint


# Checks the inside Blueprints, when the send set the inside apart: each holds every planned component as planned, the
# building's Blueprint holds none of them, every building copy in the open level has a copy of each at its place and in a
# World Partition level every interior copy is on the shared data layer. An inside sent by floor is on none.
@check("interior", 61)
def run(ctx):
    parts = interior_floors.parts(ctx)
    if not parts:
        return "pass", "The send does not set the inside apart."
    problems = []
    house = blueprint.built(ctx) or {}
    for part, items in parts:
        problems += blueprint_problems(ctx, part, items, house)
    note = ""
    if ctx.job["level"]["place_actors"]:
        for part, _ in parts:
            problems += copy_problems(ctx, part)
        if not interior_floors.apart(ctx):
            note = data_layer_note(ctx, problems)
    name = bp.interior_blueprint_name(ctx.building, parts[0][0])
    if problems:
        return "fail", "%s: %s." % (name, "; ".join(problems[:10]))
    count = sum(len(items) for _, items in parts)
    floors = sum(1 for part, _ in parts if part)
    if floors:
        return "pass", "%d inside Blueprints, %d of them for floors, hold %d components." % (len(parts), floors, count)
    return "pass", "%s holds %d components%s." % (name, count, note)


# Returns what is wrong with one inside Blueprint.
def blueprint_problems(ctx, part, items, house):
    asset = ue.load(steps.interior_path(ctx, part))
    if asset is None:
        return ["the Blueprint %s is missing" % bp.interior_blueprint_name(ctx.building, part)]
    _, found = components.read(asset)
    problems = blueprint.differences(ctx, dict((key, template) for key, (_, template) in found.items()), items)
    inside = sorted(item["name"] for item in items if item["name"] in house)
    if inside:
        problems.append("the building's Blueprint still holds %s" % ", ".join(inside[:5]))
    return problems


# Returns what is wrong with the copies of one inside Blueprint: a building copy without one, one that stands elsewhere,
# or one left without a building copy.
def copy_problems(ctx, part=interior_floors.SHARED):
    houses = building_step.placed_copies(ctx)
    pairs, bare, spare = steps.pair(houses, steps.interior_copies(ctx, part), part)
    what = "interior copy" + (" of floor %s" % part if part else "")
    problems = []
    for house in bare:
        problems.append("%s has no %s" % (house.get_actor_label(), what))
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
