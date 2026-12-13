from . import Step
from .. import scene
from ..materials import colour_layers
from ..registry import CLEANUP_STEPS

ORDER = 89


# Notes on every mesh which colour layers (vertex colours) its model came with, so the build and the export keep
# them with the asset.
def run(ctx):
    kept = 0
    for obj in scene.mesh_objects(scene.scene_objects()):
        kept += len(colour_layers.mark_layers(obj.data))
    ctx.state["colour_layers"] = kept


CLEANUP_STEPS.register("mark_colours", Step(ORDER, "Keeping the model's vertex colours", run))
