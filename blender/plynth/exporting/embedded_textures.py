import os
import shutil

from . import Step, file_format
from ..registry import EXPORT_STEPS

ORDER = 72


# Takes the Textures folder out of the output folder when the job put the textures inside the files (issues 183
# and 184), after the files were written and checked, so the export is the files alone. The result still lists the
# pictures, which the materials file names.
def run(ctx):
    params = ctx.params
    if not params.get("write") or not file_format.embeds(params) or not ctx.state.get("written"):
        return
    folder = os.path.join(params["output_folder"], params["textures_folder"])
    if os.path.isdir(folder):
        shutil.rmtree(folder, ignore_errors=True)


EXPORT_STEPS.register("embedded_textures", Step(ORDER, "Leaving the textures inside the files", run))
