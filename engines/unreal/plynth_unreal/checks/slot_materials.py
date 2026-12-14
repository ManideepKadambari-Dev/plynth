from .. import slot_audit
from ..registry import check


# Checks no slot shows Unreal's default material where Plynth planned its own and no Plynth instance lacks the
# pictures its material has (issue 284).
@check("slot_materials", 52)
def run(ctx):
    if not ctx.pack:
        return "pass", "Pack with materials is off, so the slots show Unreal's default material."
    found = slot_audit.problems(ctx)
    if found:
        return "fail", slot_audit.sentence(found)
    return "pass", "Every slot shows its own material and its pictures."
