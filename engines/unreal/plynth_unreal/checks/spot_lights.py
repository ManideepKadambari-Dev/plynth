from ..registry import check
from ..steps import strip_lights
from . import lights


# Checks the Blueprint has one spot light component for each spot light of the gameplay data file. Warns, never
# fails, since the fixtures are still there without their light.
@check("spot_lights", 76)
def run(ctx):
    if strip_lights.gameplay_name(ctx) is None:
        return "pass", "The job has no gameplay data file, so the spot lights have no lights."
    return lights.count_check(ctx, "spot", len(ctx.spot_lights), "spot lights")
