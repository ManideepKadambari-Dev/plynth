from .. import ue, user_slots
from ..registry import check


# With a swap probe, checks the slot it named still holds the user's material after the import and that the
# result lists it as kept. Without one there is nothing to check.
@check("user_slots", 55)
def run(ctx):
    checks = ctx.job["checks"]
    name = checks["swap_probe"] if checks else None
    if not name:
        return "pass", "The job has no swap probe."
    if ctx.probe is None:
        return "fail", "No mesh had the slot %s when the probe was set, so nothing was tested." % name
    mesh = ue.load(ctx.probe["mesh"])
    if mesh is None:
        return "fail", "The mesh %s is gone." % ctx.probe["mesh"]
    holds = False
    for slot in mesh.get_editor_property("static_materials"):
        if name.lower() in [item.lower() for item in user_slots.slot_names(slot)]:
            holds = holds or user_slots.material_path(ue.try_get(slot, "material_interface")) == ctx.probe["material"]
    if not holds:
        return "fail", "The slot %s lost the user's material %s." % (name, ctx.probe["material"])
    listed = [entry for entry in ctx.result.user_slots
              if entry["slot"].lower() == name.lower() and entry["state"] == "kept"]
    if not listed:
        return "fail", "The slot %s kept its material but the result does not list it." % name
    return "pass", "The slot %s kept the user's material through the import." % name
