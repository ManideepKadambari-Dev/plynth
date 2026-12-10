import os

from . import Step
from . import split_meshes
from .. import exporters
from ..exporters import fbx  # noqa: F401
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 66


# Returns the placements of one record sorted by id, then by the numbers of the matrix, so the output does not
# depend on the order the empties were found in.
def sorted_placements(placements):
    return sorted(placements, key=lambda p: (p["id"] or "", p["matrix"]))


# Describes one instance mesh for the output: its summary and what the instances file needs to place it.
def describe(record, translucent):
    entry = split_meshes.performance_summary(record["object"], translucent)
    entry.update({"asset": record["asset"], "kind": record["kind"], "mirrored": record["mirrored"],
                  "placements": sorted_placements(record["placements"])})
    if record.get("cull_distance"):
        entry["cull_distance"] = record["cull_distance"]
    return entry


# Writes every instance mesh and its collision mesh into the job's instances file in the output folder, each at
# the origin, when the step before made instance meshes and the group files were written. Fills
# ctx.state["instances_output"] (the file, how many objects and triangles, and each mesh with its placements) and
# ["instances_path"]; both stay empty otherwise.
def run(ctx):
    ctx.state["instances_output"] = None
    ctx.state["instances_path"] = None
    records = ctx.state.get("instance_records") or []
    shaping = ctx.params.get("shaping") or {}
    file_name = shaping.get("instances_file")
    if not records or not file_name or not ctx.state.get("written"):
        return
    collision = ctx.state["collision"]
    objects = []
    for record in records:
        name = record["object"].name
        objects += [record["object"]] + [o for o in collision if o.get("plynth_collision_for") == name]
    target = os.path.join(ctx.params["output_folder"], file_name)
    try:
        os.makedirs(ctx.params["output_folder"], exist_ok=True)
        exporters.write_file("fbx", objects, target, "RELATIVE")
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (file_name, error))
    translucent = set(shaping.get("translucent_slots") or [])
    meshes = sorted((describe(record, translucent) for record in records), key=lambda m: m["name"])
    ctx.state["instances_path"] = target
    ctx.state["instances_output"] = {"file": file_name, "objects": len(objects),
                                     "triangles": sum(m["triangles"] for m in meshes), "meshes": meshes}


EXPORT_STEPS.register("write_instances", Step(ORDER, "Writing the repeated assets", run))
