import os
import shutil

from . import Step, file_format, reuse, will_write
from .lod_group_rules import GROUP_KIND
from .lod_groups import with_levels
from .. import scene
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS
from .groups import assign

ORDER = 60


# Writes every group that has objects into its file in the output folder when the job writes and no scene
# check failed (or the job is forced). A group with no object is listed in empty_groups. Otherwise writes
# nothing and takes back the textures it copied. The objects of each group are the ones the profile's finish
# step gathered, when it did, else the ones the group rules give, with the LOD groups of the meshes that have them
# (lod_groups.py). Each file is written in the job's format (FBX
# unless the job names another), with its textures inside when the job asks. A file whose hash the job's reuse
# record lists is copied from the last export instead (reuse.py).
def run(ctx):
    params = ctx.params
    ctx.state["written"] = False
    ctx.state["written_files"] = []
    ctx.state["empty_groups"] = []
    if not will_write(ctx):
        folder = os.path.join(params["output_folder"], params["textures_folder"])
        if params["write"] and os.path.isdir(folder):
            shutil.rmtree(folder, ignore_errors=True)
        ctx.state["textures"] = []
        return
    if "group_objects" in ctx.state:
        found = ctx.state["group_objects"]
    else:
        found, _ = assign(params["groups"], ctx.state["meshes"] + ctx.state.get("lights", []),
                          ctx.state["collision"], ctx.state.get("kit_covers") or (), ctx.state.get("kit_covers_ids"))
    for group in params["groups"]:
        objects = found[group["id"]]
        if objects:
            objects = with_levels(ctx, objects)
        if not objects:
            ctx.state["empty_groups"].append(group["id"])
            continue
        target = os.path.join(params["output_folder"], group["file"])
        try:
            os.makedirs(params["output_folder"], exist_ok=True)
            wanted, reused = reuse.write_or_copy(ctx, group["file"], objects, target,
                                                 lambda: file_format.write(params, objects, target))
        except Exception as error:
            raise WorkerError("export_failed", "%s could not be written: %s" % (group["file"], error))
        visible = [o for o in objects if o.get("plynth_kind") not in ("collision", "lod") and o.type == "MESH"]
        entry = {"group": group["id"], "file": group["file"], "path": target,
                 "objects": [o.name for o in objects if o.get("plynth_kind") != GROUP_KIND],
                 "triangles": scene.triangle_count(visible)}
        reuse.mark(entry, wanted, reused)
        ctx.state["written_files"].append(entry)
    ctx.state["written"] = bool(ctx.state["written_files"])
    if not ctx.state["written"]:
        shutil.rmtree(os.path.join(params["output_folder"], params["textures_folder"]), ignore_errors=True)
        ctx.state["textures"] = []


EXPORT_STEPS.register("write_fbx", Step(ORDER, "Writing the file", run))
