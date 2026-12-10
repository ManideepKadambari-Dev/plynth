from .. import blueprint_plan as bp
from .. import ue
from . import blueprint


# Counts the Blueprint's Plynth light components of one type against the number planned. Returns a check answer.
def count_check(ctx, light, expected, words):
    if "props" not in ctx.groups:
        return "pass", "This send leaves the %s as they are." % words
    found = blueprint.built(ctx)
    if found is None:
        return "warning", "The building's Blueprint is missing, so it has no %s." % words
    key = bp.CLASS_PREFIX + "light_" + light
    count = sum(1 for template in found.values()
                if key in [str(tag) for tag in ue.try_get(template, "component_tags", [])])
    if count != expected:
        return "warning", "The Blueprint has %d %s for %d in the gameplay data." % (count, words, expected)
    return "pass", "The Blueprint has %d %s, one for each in the gameplay data." % (count, words)
