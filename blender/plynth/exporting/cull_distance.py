from . import Step
from . import cull_rules as rules
from ..registry import EXPORT_STEPS

# After the steps that change meshes and the repeat sharing, before the files are written, so the property goes into
# the FBX and glTF files.
ORDER = 56.8


# Returns the largest side of an object in metres.
def largest_side(obj):
    return max(float(side) for side in obj.dimensions)


# Gives every prop of the scene a plynth_cull_distance by its size class, when the job has cull classes (issue 258):
# an item or set dressing mesh, and each repeated asset mesh; library asset placements get theirs in the parts step. A prop in a class that is never culled gets none. An
# instance record also gets the distance, for the instances file. Counts the props that got one (each placement of a
# repeated mesh) in ctx.state["culled_props"]. Without cull classes nothing happens.
def run(ctx):
    ctx.state["culled_props"] = 0
    cull = ctx.params.get("cull")
    classes = (cull or {}).get("classes")
    if not classes:
        return
    count = 0
    for obj in ctx.state["meshes"]:
        if not rules.is_prop(obj.get("plynth_kind")):
            continue
        distance = rules.distance_for(classes, largest_side(obj))
        if distance is not None:
            obj[rules.PROPERTY] = distance
            count += 1
    for record in ctx.state.get("instance_records") or []:
        if not rules.is_prop(record["kind"]):
            continue
        distance = rules.distance_for(classes, largest_side(record["object"]))
        if distance is not None:
            record["object"][rules.PROPERTY] = distance
            record["cull_distance"] = distance
            count += len(record["placements"])
    for record in ctx.state.get("part_records") or []:
        if record.get("cull_distance"):
            count += len(record["placements"])
    ctx.state["culled_props"] = count


EXPORT_STEPS.register("cull_distance", Step(ORDER, "Setting the cull distances of small props", run))
