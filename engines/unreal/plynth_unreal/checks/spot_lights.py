from .. import ue
from ..registry import check
from ..steps import spot_lights as steps
from ..steps import strip_lights
from ..steps.level import has_tag


# Checks the level has one spot light for each spot light of the gameplay data file. Warns, never fails, since
# the fixtures are still there without their light.
@check("spot_lights", 76)
def run(ctx):
    if strip_lights.gameplay_name(ctx) is None:
        return "pass", "The job has no gameplay data file, so the spot lights have no lights."
    if not ctx.job["level"]["place_actors"]:
        return "pass", "The job did not ask for actors, so no spot lights were placed."
    tag = steps.spots_tag(ctx)
    count = sum(1 for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag))
    if count != len(ctx.spot_lights):
        return "warning", "The level has %d spot lights for %d spot lights in the gameplay data." % (
            count, len(ctx.spot_lights))
    return "pass", "The level has %d spot lights, one for each spot light in the gameplay data." % count
