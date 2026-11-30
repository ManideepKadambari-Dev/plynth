import os

from . import Step
from .. import exporters
from ..exporters import fbx  # noqa: F401
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 66
LODS_FOLDER = "Lods"


# Writes each distance version into a file of its own, <mesh>_LOD1.fbx and so on, in the Lods folder inside the
# textures folder. That folder is the only one the export carries from its staging place to its final one and
# replaces whole each time, so versions of an earlier export never stay behind. Runs only when the group files
# were written. Fills the files of the lods report, relative to the output folder.
def run(ctx):
    report = ctx.state.get("lod_report")
    if not report:
        return
    report["files"] = []
    if not ctx.state.get("written") or not ctx.state.get("lod_objects"):
        return
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"], LODS_FOLDER)
    os.makedirs(folder, exist_ok=True)
    for obj in sorted(ctx.state["lod_objects"], key=lambda o: o.name):
        name = obj.name + ".fbx"
        try:
            exporters.write_file("fbx", [obj], os.path.join(folder, name), "RELATIVE")
        except Exception as error:
            raise WorkerError("export_failed", "%s could not be written: %s" % (name, error))
        report["files"].append("%s/%s/%s" % (ctx.params["textures_folder"], LODS_FOLDER, name))


EXPORT_STEPS.register("write_lods", Step(ORDER, "Writing the distance versions", run))
