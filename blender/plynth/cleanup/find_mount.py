import bpy

from . import Step
from .. import mounts, scene
from ..registry import CLEANUP_STEPS

ORDER = 45


# Finds the face the model is fixed by (issue 293) when the job asks for it, and turns the model so that face is
# where its kind needs it when the job allows that and the check is sure enough. Runs before the pivot is set.
def run(ctx):
    request = ctx.params.get("mount")
    if request is None:
        return
    bpy.context.view_layer.update()
    found = mounts.find(scene.scene_objects(), request.get("kind", "unknown"))
    if mounts.may_apply(found, request):
        mounts.apply_turns(ctx, found["turns"])
        found["applied"] = list(found["turns"])
        found["face"] = mounts.EXPECTED[found["kind"]]
        found["turns"] = [0, 0, 0]
        found["reason"] += " Turned at import."
    ctx.state["mount"] = found


CLEANUP_STEPS.register("find_mount", Step(ORDER, "Finding the mounting face", run))
