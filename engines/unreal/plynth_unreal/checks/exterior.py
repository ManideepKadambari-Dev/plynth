from .. import blueprint_plan as bp
from .. import components, ue
from ..registry import check
from ..steps import exterior_blueprint as steps
from . import blueprint


# Checks the outside only Blueprint, when the send made one: it exists and holds every planned component as planned.
@check("exterior", 59)
def run(ctx):
    items = getattr(ctx, "exterior_components", [])
    if not items:
        return "pass", "The send has no outside only version."
    name = bp.exterior_blueprint_name(ctx.building)
    asset = ue.load(steps.exterior_path(ctx))
    if asset is None:
        return "fail", "The Blueprint %s is missing." % name
    _, found = components.read(asset)
    templates = dict((key, template) for key, (_, template) in found.items())
    problems = blueprint.differences(ctx, templates, items)
    if problems:
        return "fail", "%s: %s." % (name, "; ".join(problems[:10]))
    return "pass", "%s holds %d components." % (name, len(items))
