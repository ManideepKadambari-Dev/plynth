from .. import components, ue
from .. import blueprint_plan as bp
from ..looks import FAR_SUFFIX
from ..registry import check
from . import blueprint as blueprint_check

# How far apart two distances in centimetres may be and still count as the same.
CLOSE = 1.0
FAR_GLASS_TAG = "Plynth.FarGlass"


# Returns the role of a planned mesh component: "far" for the far version of the building, "twin" for a far glass
# twin, "near" for every other part.
def role_of(values):
    if values.get("far"):
        return "far"
    return "twin" if FAR_GLASS_TAG in (values.get("tags") or []) else "near"


# Returns where each planned component draws, as (name, nearest, farthest, role) in centimetres, 0 for no end. A
# component hidden for good draws nowhere and is left out; a door or window leaf of a child actor counts as a near part
# that ends at its leaf distance.
def planned_ranges(items):
    found = []
    for item in items:
        values = item["values"]
        if item["kind"] == "child" and "leaf_max_draw_cm" in values:
            found.append((item["name"], 0.0, float(values["leaf_max_draw_cm"]), "near"))
            continue
        if item["kind"] not in ("mesh", "instanced") or values.get("hidden"):
            continue
        looked = "min_distance" in values or "max_distance" in values
        near = values.get("min_distance" if looked else "min_draw_cm") or 0.0
        far = values.get("max_distance" if looked else "max_draw_cm") or 0.0
        found.append((item["name"], float(near), float(far), role_of(values)))
    return found


# Returns where the Blueprint's templates of the planned mesh components really draw, in the form of planned_ranges.
def built_ranges(items, templates):
    found = []
    for item in items:
        template = templates.get(item["name"])
        if template is None or item["kind"] not in ("mesh", "instanced") or item["values"].get("hidden"):
            continue
        found.append((item["name"], components.nearest_of(template), components.farthest_of(template),
                      role_of(item["values"])))
    return found


# Returns the overlaps in a list of ranges (issues 282 and 283): the far version or a far glass twin that draws up
# close, a near part that still draws where the far version starts, and a component with a far glass twin that still
# draws where its twin starts. Two copies drawn at once show the far one through the near one.
def overlaps(ranges):
    problems = []
    starts = [near for _, near, _, role in ranges if role == "far"]
    for name, near, _, role in ranges:
        if role in ("far", "twin") and near <= 0.0:
            problems.append("%s draws up close" % name)
    start = min(starts) if starts else 0.0
    if start > 0.0:
        for name, _, far, role in ranges:
            if role != "far" and (far <= 0.0 or far > start + CLOSE):
                problems.append("%s draws %s, past %g m where the far version starts" % (
                    name, "at every distance" if far <= 0.0 else "to %g m" % (far / 100.0), start / 100.0))
    by_name = dict((name, (near, far)) for name, near, far, role in ranges if role == "near")
    for name, near, _, role in ranges:
        if role != "twin" or near <= 0.0:
            continue
        for own, (_, far) in by_name.items():
            if bp.component_name(own + FAR_SUFFIX) != name:
                continue
            if far <= 0.0 or far > near + CLOSE:
                problems.append("%s draws %s, past %g m where its far glass twin starts" % (
                    own, "at every distance" if far <= 0.0 else "to %g m" % (far / 100.0), near / 100.0))
    return problems


# Returns the switches of the far version's template that are not as Plynth sets them: anything on that would reach
# the building near by. A switch this engine lacks is not counted.
def far_switch_problems(items, templates):
    problems = []
    for item in items:
        template = templates.get(item["name"])
        if template is None or not item["values"].get("far"):
            continue
        for name, wanted in components.FAR_SWITCHES:
            if ue.try_get(template, name, wanted) != wanted:
                problems.append("%s has %s on" % (item["name"], name))
    return problems


# Checks that the near building and its far versions never draw at the same time (issues 282 and 283): the far version
# draws only from where every near part has stopped and adds no shadow, distance field, Lumen light or ray tracing,
# and each far glass twin starts where its component stops. Both the plan and the Blueprint as built are read.
@check("far_ranges", 63)
def run(ctx):
    items = [item for item in getattr(ctx, "components", None) or []
             if bp.send_group(item["group"]) in ctx.groups]
    planned = planned_ranges(items)
    if not any(role != "near" for _, _, _, role in planned):
        return "pass", "The send has no far version and no far glass twin."
    templates = blueprint_check.built(ctx)
    if templates is None:
        return "fail", "The Blueprint %s is missing." % bp.blueprint_name(ctx.building)
    problems = overlaps(planned)
    problems += [found for found in overlaps(built_ranges(items, templates)) if found not in problems]
    problems += far_switch_problems(items, templates)
    if problems:
        return "fail", "; ".join(problems[:8]) + "."
    starts = [near for _, near, _, role in planned if role == "far"]
    twins = sum(1 for _, _, _, role in planned if role == "twin")
    near = sum(1 for _, _, _, role in planned if role == "near")
    text = "%d far glass twins start where their glass stops" % twins
    if starts:
        text = "The far version draws from %g m, where all %d near parts have stopped; %s" % (
            min(starts) / 100.0, near, text)
    return "pass", text[0].upper() + text[1:] + "."
