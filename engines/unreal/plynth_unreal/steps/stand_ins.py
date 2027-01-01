from .. import screenshot, stand_ins, ue
from ..registry import step


# On the first send of a building, puts plain boxes in place of the furniture that is not in the project yet, when building
# it would take long. Core sends the same job again without quick_first, which builds the real furniture. When the boxes
# cannot be made the send goes on as one job.
@step("stand_ins", 12, "import_failed", applies=lambda ctx: ctx.job.get("quick_first") is True)
def run(ctx):
    try:
        wanted, seconds = stand_ins.plan(ctx)
        if seconds < stand_ins.WORTH_SECONDS:
            return
        made = stand_ins.build(ctx, wanted)
    except Exception as error:
        ue.warn("the furniture could not be shown as plain boxes first: %s" % error)
        return
    if made:
        ctx.stand_ins = made
        ctx.result.note("%d library meshes are plain boxes until the furniture is built." % len(made))


# Draws the building once before the level is saved, so it is on screen while the furniture is built.
@step("show_building", 115, "level_failed", applies=lambda ctx: bool(stand_ins.paths(ctx)))
def show(ctx):
    try:
        screenshot.show(ctx)
    except Exception as error:
        ue.warn("the building could not be drawn before the furniture: %s" % error)
