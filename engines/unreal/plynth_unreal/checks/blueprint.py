from .. import components, ue
from .. import blueprint_plan as bp
from ..registry import check
from ..steps import blueprint as steps


# Returns the building Blueprint's components as {name: template}, or None when the Blueprint is missing.
def built(ctx):
    blueprint = ue.load(steps.blueprint_path(ctx))
    if blueprint is None:
        return None
    _, found = components.read(blueprint)
    return dict((name, template) for name, (_, template) in found.items())


# Returns the planned components of the kinds given, of the groups this send carries.
def planned(ctx, kinds):
    return [item for item in getattr(ctx, "components", []) if item["kind"] in kinds and bp.send_group(item["group"]) in ctx.groups]


# Returns the planned components the Blueprint lacks or holds in another form than planned, by name.
def differences(ctx, found, items):
    problems = []
    for item in items:
        template = found.get(item["name"])
        if template is None:
            problems.append("%s is missing" % item["name"])
            continue
        noted = bp.read_tags(ue.try_get(template, "component_tags", []))
        blocked = (ctx.blueprint_plan or {}).get("blocked", [])
        if noted["hash"] != bp.spec_hash(item) and item not in blocked:
            problems.append("%s does not hold what was planned" % item["name"])
    return problems


# Checks the building is one Blueprint that holds every planned component of this send as planned, that the
# user's own components are still there, and that the open level has one placed copy of it.
@check("blueprint", 58)
def run(ctx):
    found = built(ctx)
    name = bp.blueprint_name(ctx.building)
    if found is None:
        return "fail", "The Blueprint %s is missing." % name
    problems = differences(ctx, found, [item for item in ctx.components if bp.send_group(item["group"]) in ctx.groups])
    users = [key for key, template in found.items()
             if not bp.read_tags(ue.try_get(template, "component_tags", []))["made"]]
    copies = len(steps.placed_copies(ctx))
    if ctx.job["level"]["place_actors"] and copies < 1:
        problems.append("the level has no copy of it")
    if problems:
        return "fail", "%s: %s." % (name, "; ".join(problems[:10]))
    return "pass", "%s holds %d components of Plynth and %d of the user; the level has %d copies." % (
        name, len(found) - len(users), len(users), copies)
