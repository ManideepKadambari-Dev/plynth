from . import Step
from .. import mounts
from ..registry import CLEANUP_STEPS

ORDER = 112


# Renders a picture of the model turned as the mount check proposes, when it proposed a turn it did not make, so the
# import screen can show both ways.
def run(ctx):
    found = ctx.state.get("mount")
    request = ctx.params.get("mount") or {}
    if found is None or not any(found["turns"]) or not request.get("preview_file"):
        return
    found["preview_file"] = mounts.render_preview(found, request["preview_file"], ctx.params["thumbnail"])


CLEANUP_STEPS.register("mount_preview", Step(ORDER, "Rendering the proposed turn", run))
