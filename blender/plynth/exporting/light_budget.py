from . import Step, performance
from . import light_budget_rules as rules
from ..registry import EXPORT_STEPS

# Right after the scene is prepared, which lists the lights and counts them for the performance report.
ORDER = 21


# Gives every light of the export the shadow choice and range of the job's light budget (issue 252): the light's
# own shadow switch, its range as the custom property plynth_range (which FBX and glTF carry) and, where the light
# has one, Blender's custom distance. Lights the budget does not name keep what they have. The performance report's
# list of lights is made again so it counts the new shadow switches. Without a light_budget nothing happens.
def run(ctx):
    budget = ctx.params.get("light_budget")
    if not budget:
        return
    for obj in ctx.state.get("lights", []):
        found = rules.values_for(budget, obj.get("plynth_id"))
        if found is None:
            continue
        shadow, distance = found
        if hasattr(obj.data, "use_shadow"):
            obj.data.use_shadow = shadow
        if distance is not None:
            obj[rules.RANGE_PROPERTY] = distance
            if hasattr(obj.data, "use_custom_distance"):
                obj.data.use_custom_distance = True
                obj.data.cutoff_distance = distance
    ctx.state["light_report"] = performance.light_report(ctx.state.get("lights", []))


EXPORT_STEPS.register("light_budget", Step(ORDER, "Applying the light budget", run))
