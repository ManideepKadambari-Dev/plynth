from .. import ue
from ..registry import check
from ..steps import strip_lights as steps
from ..steps.level import has_tag


# Checks the level has one rect light for each light strip piece of the gameplay data file. Warns, never fails,
# since the strips still glow without their lights.
@check("strip_lights", 75)
def run(ctx):
    if steps.gameplay_name(ctx) is None:
        return "pass", "The job has no gameplay data file, so the light strips have no lights."
    if not ctx.job["level"]["place_actors"]:
        return "pass", "The job did not ask for actors, so no strip lights were placed."
    tag = steps.lights_tag(ctx)
    count = sum(1 for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag))
    if count != len(ctx.strip_lights):
        return "warning", "The level has %d strip lights for %d light strip pieces." % (count, len(ctx.strip_lights))
    return "pass", "The level has %d strip lights, one for each light strip piece." % count
