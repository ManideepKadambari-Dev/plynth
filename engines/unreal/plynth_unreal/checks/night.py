import unreal

from .. import looks, night, ue
from .. import master as master_graph
from ..parameters import MASTER_NAME
from ..registry import check

# The material versions that light up at night.
NIGHT_VERSIONS = (looks.FAR, looks.INTERIOR)


# Checks the night of issue 270: MPC_Plynth is there with NightAmount and LitShare, the master reads it, and every
# far glass and interior window material has its night switch on. A master built without the collection keeps the
# day look, which is a warning, not a failure.
@check("night", 59)
def run(ctx):
    if not ctx.pack:
        return "pass", "Pack with materials is off, so there is no master material."
    collection = ue.load(night.MPC_PATH)
    if collection is None:
        return "warning", "%s is missing, so windows keep the day look at night." % night.MPC_PATH
    missing = night.missing_scalars(collection)
    if missing:
        return "fail", "%s lacks %s." % (night.MPC_PATH, ", ".join(missing))
    material = ue.load(ctx.master_folder + "/" + MASTER_NAME)
    problems = []
    if isinstance(material, unreal.Material) and "night" in str(ue.get_tag(material, master_graph.TAG_MASTER_PROBLEMS)
                                                                 or "").split(","):
        problems.append("%s was made without %s, so windows keep the day look" % (MASTER_NAME, night.MPC_PATH))
    counted, problems = switch_problems(ctx, problems)
    if problems:
        return "fail", "; ".join(problems[:8]) + "."
    return "pass", ("%d far glass and interior window materials light up at night from %s (%s is %g)." % (
        counted, night.MPC_PATH, night.NIGHT_AMOUNT, night_amount(collection)))


# Returns how many night materials the send made and the problems so far with those whose night switch is off.
def switch_problems(ctx, problems):
    library = unreal.MaterialEditingLibrary
    counted = 0
    for key, instance in sorted((getattr(ctx, "instances", None) or {}).items()):
        if looks.split_key(key)[1] not in NIGHT_VERSIONS:
            continue
        counted += 1
        try:
            on = library.get_material_instance_static_switch_parameter_value(instance, "UseNightWindows")
        except Exception as error:
            problems.append("%s could not be read: %s" % (instance.get_name(), error))
            continue
        if not on:
            problems.append("%s does not light up at night" % instance.get_name())
    return counted, problems


# Returns the collection's NightAmount default, or 0 when it cannot be read.
def night_amount(collection):
    for item in ue.try_get(collection, "scalar_parameters", None) or []:
        if str(item.get_editor_property("parameter_name")) == night.NIGHT_AMOUNT:
            return float(item.get_editor_property("default_value"))
    return 0.0
