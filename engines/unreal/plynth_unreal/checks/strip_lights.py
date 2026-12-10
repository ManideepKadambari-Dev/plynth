from ..registry import check
from ..steps import strip_lights as steps
from . import lights


# Checks the Blueprint has one rect light component for each light strip piece of the gameplay data file. Warns,
# never fails, since the strips still glow without their lights.
@check("strip_lights", 75)
def run(ctx):
    if steps.gameplay_name(ctx) is None:
        return "pass", "The job has no gameplay data file, so the light strips have no lights."
    return lights.count_check(ctx, "rect", len(ctx.strip_lights), "strip lights")
