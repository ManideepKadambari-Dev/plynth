from ..registry import check
from .. import blueprint_plan as bp
from .. import ue
from . import blueprint


# Counts the Blueprint's light components and the ones that cast shadows. Returns (all, shadowed).
def count_lights(found):
    prefix = bp.CLASS_PREFIX + "light_"
    total = shadowed = 0
    for template in found.values():
        tags = [str(tag) for tag in ue.try_get(template, "component_tags", [])]
        if not any(tag.startswith(prefix) for tag in tags):
            continue
        total += 1
        if ue.try_get(template, "cast_shadows", True):
            shadowed += 1
    return total, shadowed


# Warns, in one plain sentence, when the Blueprint holds more lights, or more lights that cast shadows, than the
# project's budget allows. It changes nothing: the Blender light budget already enforces the limits.
@check("light_budget", 77)
def run(ctx):
    budgets = getattr(ctx, "budgets", None) or {}
    max_lights = budgets.get("lights")
    max_shadowed = budgets.get("shadowed_lights")
    if max_lights is None and max_shadowed is None:
        return "pass", "The project sets no light budget."
    if "props" not in ctx.groups:
        return "pass", "This send leaves the lights as they are."
    found = blueprint.built(ctx)
    if found is None:
        return "warning", "The building's Blueprint is missing, so its lights could not be counted."
    total, shadowed = count_lights(found)
    over = []
    if max_lights is not None and total > max_lights:
        over.append("%d lights for a budget of %d" % (total, max_lights))
    if max_shadowed is not None and shadowed > max_shadowed:
        over.append("%d lights that cast shadows for a budget of %d" % (shadowed, max_shadowed))
    if over:
        return "warning", "The Blueprint has " + " and ".join(over) + "."
    return "pass", "The Blueprint has %d lights, %d casting shadows, within the project's light budget." % (total, shadowed)
