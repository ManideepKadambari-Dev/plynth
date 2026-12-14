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


# Virtual Shadow Maps draw at most this many lights that cast shadows on one pixel; past it Unreal logs a one pass
# projection overflow and draws blocky shadow patches (issue 281).
VSM_MAX_LIGHTS = 16


# Returns the warning for an assembly whose shadowed lights overlap more than Virtual Shadow Maps draw, or None.
def overlap_warning(overlap):
    if overlap <= VSM_MAX_LIGHTS:
        return None
    return ("Up to %d lights that cast shadows reach one place, more than the %d Virtual Shadow Maps draw on one pixel, "
            "so Unreal may draw blocky shadows there; lower the shadows per room with plynth link unreal set "
            "--shadows-per-room or turn shadows off on some lights with plynth budget light." % (overlap, VSM_MAX_LIGHTS))


# Warns, in one plain sentence, when the Blueprint holds more lights, or more lights that cast shadows, than the
# project's budget allows, and when more shadowed lights reach one place than Virtual Shadow Maps draw. It changes
# nothing: the light plan already set the shadows.
@check("light_budget", 77)
def run(ctx):
    budgets = getattr(ctx, "budgets", None) or {}
    max_lights = budgets.get("lights")
    max_shadowed = budgets.get("shadowed_lights")
    overlap = int(getattr(ctx, "shadow_overlap", 0) or 0)
    too_many = overlap_warning(overlap) if "props" in ctx.groups else None
    if max_lights is None and max_shadowed is None:
        if too_many:
            return "warning", too_many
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
        message = "The Blueprint has " + " and ".join(over) + "."
        return "warning", message + (" " + too_many if too_many else "")
    if too_many:
        return "warning", too_many
    return "pass", "The Blueprint has %d lights, %d casting shadows, within the project's light budget." % (total, shadowed)
