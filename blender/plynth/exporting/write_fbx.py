import os
import shutil

from . import Step, file_format, glass_rules, reuse, will_write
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
    taken = set(group["file"].lower() for group in params["groups"])
    for group in params["groups"]:
        objects = found[group["id"]]
        if objects:
            objects = with_levels(ctx, objects)
        if not objects:
            ctx.state["empty_groups"].append(group["id"])
            continue
        objects, apart = glass_apart(ctx, objects)
        if objects:
            write_one(ctx, group["id"], group["file"], objects)
        for name, glass in apart:
            write_one(ctx, group["id"], glass_rules.glass_file_name(group["file"], name, taken), glass)
    ctx.state["written"] = bool(ctx.state["written_files"])
    if not ctx.state["written"]:
        shutil.rmtree(os.path.join(params["output_folder"], params["textures_folder"]), ignore_errors=True)
        ctx.state["textures"] = []


# Writes one file of a group with its objects in the output folder, or copies it from the last export when the reuse
# record has it, and lists it in written_files.
def write_one(ctx, group_id, file_name, objects):
    params = ctx.params
    target = os.path.join(params["output_folder"], file_name)
    try:
        os.makedirs(params["output_folder"], exist_ok=True)
        wanted, reused = reuse.write_or_copy(ctx, file_name, objects, target,
                                             lambda: file_format.write(params, objects, target))
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (file_name, error))
    visible = [o for o in objects if o.get("plynth_kind") not in ("collision", "lod") and o.type == "MESH"]
    entry = {"group": group_id, "file": file_name, "path": target,
             "objects": [o.name for o in objects if o.get("plynth_kind") != GROUP_KIND],
             "triangles": scene.triangle_count(visible)}
    reuse.mark(entry, wanted, reused)
    ctx.state["written_files"].append(entry)


# Takes each building glass mesh of a group, with its collision, out of the group's objects when the job joins the glass
# of every part into it (glass_rules.merges), so it is written to a file of its own (issue 285). Returns (the group's
# other objects, [(glass mesh name, its objects)]). A group of glass alone keeps one glass mesh in its own file.
def glass_apart(ctx, objects):
    if not glass_rules.merges(ctx.params.get("shaping") or {}):
        return objects, []
    glass = [o for o in objects if o.type == "MESH" and o.get(glass_rules.BUILDING_MARK)]
    if not glass:
        return objects, []
    names = set(o.name for o in glass)
    rest = [o for o in objects if o not in glass and o.get("plynth_collision_for") not in names]
    if not rest:
        glass, rest = glass[1:], [o for o in objects if o is glass[0] or o.get("plynth_collision_for") == glass[0].name]
    apart = [(o.name, [o] + [c for c in objects if c.get("plynth_collision_for") == o.name]) for o in glass]
    return rest, apart


EXPORT_STEPS.register("write_fbx", Step(ORDER, "Writing the file", run))
