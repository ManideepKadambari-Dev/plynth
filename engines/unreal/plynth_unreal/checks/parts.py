from .. import ue
from ..registry import check
from . import blueprint


# Checks the Blueprint holds the slots of the parts file: one mesh component for each mesh placed once, one
# instanced component with as many instances as placements for each mesh placed two or more times, and a
# component for each Plynth-made parts mesh.
@check("parts", 66)
def run(ctx):
    if ctx.job.get("parts") is None:
        return "pass", "The job has no parts."
    if "props" not in ctx.groups:
        return "pass", "This send leaves the parts as they are."
    items = blueprint.planned(ctx, ("mesh", "instanced"))
    items = [item for item in items if item["group"] == "props"]
    found = blueprint.built(ctx)
    if found is None:
        return "fail", "The building's Blueprint is missing."
    problems = blueprint.differences(ctx, found, items)
    empty = 0
    slots = 0
    for item in items:
        template = found.get(item["name"])
        if template is None:
            continue
        slots += len(item["values"].get("instances") or [1]) if item["kind"] == "instanced" else 1
        if ue.try_get(template, "static_mesh") is None:
            empty += 1
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    if empty:
        return "warning", "%d slots have no mesh because their library mesh is missing." % empty
    return "pass", "%d slots are in the Blueprint." % slots
