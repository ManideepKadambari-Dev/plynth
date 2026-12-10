from .. import blueprint_plan as bp
from ..registry import check
from . import blueprint


# Checks the Blueprint holds one mesh component for each mesh of the job.
@check("actors", 60)
def run(ctx):
    found = blueprint.built(ctx)
    items = blueprint.planned(ctx, ("mesh",))
    items = [item for item in items if bp.send_group(item["group"]) == "shell"]
    if found is None:
        return "fail", "The building's Blueprint is missing."
    problems = blueprint.differences(ctx, found, items)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    return "pass", "The Blueprint has one component for each of the %d meshes." % len(items)
