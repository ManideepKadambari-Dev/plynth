from . import Step
from ..materials import colour_layers
from ..registry import EXPORT_STEPS

ORDER = 55.5


# Keeps the colour layers (vertex colours) an asset came with, in an order the engines read right: Plynth's own layers
# (weathering, wear) first, the model's after them. Unreal reads only the first colour layer of a file, so in the
# Unreal profile the model's layers are left out of every mesh when any mesh carries a layer of Plynth's, since the
# engine would otherwise read them as dirt. What was done is in ctx.state["colour_layers"].
def run(ctx):
    meshes = [obj for obj in ctx.state["meshes"] if obj.type == "MESH"]
    report = {"reordered": 0, "left_out": 0, "kept": 0}
    ctx.state["colour_layers"] = report
    own_somewhere = any(a.name.startswith(colour_layers.OWN_PREFIXES) for obj in meshes
                        for a in obj.data.color_attributes)
    engine = ctx.state.get("profile_id") == "unreal"
    for obj in meshes:
        if engine and own_somewhere:
            report["left_out"] += colour_layers.drop_model_layers(obj.data)
        elif colour_layers.put_own_first(obj.data):
            report["reordered"] += 1
        report["kept"] += len(colour_layers.model_layers(obj.data))


EXPORT_STEPS.register("colour_order", Step(ORDER, "Putting the vertex colour layers in order", run))
