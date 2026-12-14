from .. import slot_audit
from ..registry import step


# Looks at every slot once the materials are on them and names, as an error in the send report, any slot that shows
# Unreal's default material or a Plynth instance without the pictures its material has (issue 284).
@step("slot_audit", 81, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    found = slot_audit.problems(ctx)
    ctx.slot_problems = found
    if found:
        ctx.result.note("Error: " + slot_audit.sentence(found))
