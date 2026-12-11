import os

from . import Step, file_format, reuse, will_write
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


# Writes the Plynth-made parts of every group into <group file stem>_Parts.fbx beside the group files, when the
# profile gathered them (shaping.parts_apart) and the group files were written. Each file is listed in
# written_files with the role "parts".
def run(ctx):
    gathered = ctx.state.get("parts_group_objects") or {}
    if not gathered or not will_write(ctx) or not ctx.state.get("written"):
        return
    files = {group["id"]: group["file"] for group in ctx.params["groups"]}
    for group_id in files:
        objects = gathered.get(group_id) or []
        if not objects:
            continue
        name = parts_file_name(files[group_id])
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


EXPORT_STEPS.register("write_parts_fbx", Step(ORDER, "Writing the parts", run))
