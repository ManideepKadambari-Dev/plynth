import os

from . import Step, file_format, reuse, will_write
from . import part_merge_rules
from .. import scene
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 61
PARTS_WORD = "_Parts"


# Returns the name of a group's file of Plynth-made parts: the group's file with _Parts before the extension, in
# the format of the group's file.
def parts_file_name(group_file):
    stem, extension = os.path.splitext(group_file)
    return stem + PARTS_WORD + (extension or ".fbx")


# Writes one file of parts with its objects beside the group files and lists it in written_files with the role
# "parts".
def write_one(ctx, group_id, name, objects):
    target = os.path.join(ctx.params["output_folder"], name)
    try:
        os.makedirs(ctx.params["output_folder"], exist_ok=True)
        wanted, reused = reuse.write_or_copy(ctx, name, objects, target,
                                             lambda: file_format.write(ctx.params, objects, target))
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (name, error))
    visible = [o for o in objects if o.get("plynth_kind") != "collision" and o.type == "MESH"]
    entry = {"group": group_id, "file": name, "path": target, "role": "parts",
             "objects": [o.name for o in objects], "triangles": scene.triangle_count(visible)}
    reuse.mark(entry, wanted, reused)
    ctx.state["written_files"].append(entry)


# Writes the Plynth-made parts of every group into <group file stem>_Parts.fbx beside the group files, when the
# profile gathered them (shaping.parts_apart) and the group files were written, and the merged parts of each floor
# (shaping.merge_parts) into <group file stem>_Parts_<floor>.fbx, so a change to one part writes and imports its
# floor's file again and no other. Each file is listed in written_files with the role "parts".
def run(ctx):
    gathered = ctx.state.get("parts_group_objects") or {}
    merged = ctx.state.get("merged_part_files") or {}
    if not (gathered or merged) or not will_write(ctx) or not ctx.state.get("written"):
        return
    files = {group["id"]: group["file"] for group in ctx.params["groups"]}
    for group_id in files:
        objects = gathered.get(group_id) or []
        if objects:
            write_one(ctx, group_id, parts_file_name(files[group_id]), objects)
        floors = merged.get(group_id) or {}
        for floor_id in floors:
            if floors[floor_id]:
                write_one(ctx, group_id, part_merge_rules.file_name(files[group_id], floor_id), floors[floor_id])


EXPORT_STEPS.register("write_parts_fbx", Step(ORDER, "Writing the parts", run))
