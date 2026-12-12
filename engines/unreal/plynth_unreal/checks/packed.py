from .. import ue
from ..registry import check
from ..steps import blueprint as building_step
from ..steps import packed_level as steps


# Checks the packed level, when the job asks for it: the level and the Packed Level Actor Blueprint are there, the
# Blueprint carries the building's tags, and in a level the send places copies in, a packed copy stands beside the
# building's. Says plainly when the engine offered no route to make it.
@check("packed", 64)
def run(ctx):
    if not steps.wanted(ctx):
        return "pass", "The send does not make a packed level."
    problem = getattr(ctx, "packed_problem", None)
    if problem:
        return "fail", problem
    name = steps.BLUEPRINT_PREFIX + ctx.building
    problems = []
    if ue.load(steps.level_path(ctx)) is None:
        problems.append("the level %s is missing" % steps.level_path(ctx).rsplit("/", 1)[-1])
    asset = ue.load(steps.blueprint_path(ctx))
    if asset is None:
        problems.append("the Blueprint %s is missing" % name)
    elif ue.get_tag(asset, ue.TAG_BUILDING) != ctx.building:
        problems.append("%s is not marked as this building's" % name)
    if not problems and ctx.job["level"]["place_actors"]:
        if not steps.placed_copies(ctx):
            problems.append("no copy of %s stands in the open level" % name)
        elif len(steps.placed_copies(ctx)) < len(building_step.placed_copies(ctx)):
            problems.append("some copies of %s have no packed copy beside them" % building_step.blueprint_path(ctx).rsplit("/", 1)[-1])
    if problems:
        return "fail", "%s: %s." % (name, "; ".join(problems))
    return "pass", "%s draws the building's %d still meshes." % (name, len(getattr(ctx, "packed_pieces", [])))
