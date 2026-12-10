from .. import blueprint_plan as bp
from .. import ue
from ..registry import check
from . import blueprint


# Checks each repeated mesh has in the Blueprint one instanced component with as many instances as the
# placements file lists for it.
@check("placements", 65)
def run(ctx):
    items = [item for item in blueprint.planned(ctx, ("instanced",)) if bp.send_group(item["group"]) == "shell"]
    if not items:
        return "pass", "The job lists no instances."
    found = blueprint.built(ctx)
    if found is None:
        return "fail", "The building's Blueprint is missing."
    problems = []
    for item in items:
        template = found.get(item["name"])
        expected = len(item["values"]["instances"])
        count = int(template.get_instance_count()) if template is not None else 0
        if count != expected:
            problems.append("%s has %d copies instead of %d" % (item["name"], count, expected))
        elif ue.try_get(template, "editable_when_inherited", True):
            problems.append("%s lets placed copies keep their own instances" % item["name"])
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    total = sum(len(item["values"]["instances"]) for item in items)
    return "pass", "All %d copies of %d repeated meshes are in the Blueprint." % (total, len(items))
