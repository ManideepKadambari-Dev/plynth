from .. import link_bundle, screenshot, stand_ins, ue
from ..errors import LinkError
from ..registry import step
from . import starter_level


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


# Closes the saved level while real furniture takes the place of boxes. Each new material and mesh would otherwise have
# every part in the level drawn anew, and a mesh the level shows cannot leave the memory after it is built. The editor
# draws nothing during a send, so the building stays in the view. A level with unsaved changes stays open.
@step("furniture_room", 20, "import_failed", applies=lambda ctx: ctx.job["library"] is not None and ctx.send_parts())
def make_room(ctx):
    if not stand_ins.replaces_boxes(ctx):
        return
    ctx.furniture_level = starter_level.close_level()
    if ctx.furniture_level:
        ue.log("closed %s while the furniture is built. %s" % (ctx.furniture_level, link_bundle.release_memory("/Game/Plynth")))


# Opens the level again with the real furniture in it, before a step changes what stands in it.
@step("furniture_shown", 76, "level_failed", applies=lambda ctx: bool(getattr(ctx, "furniture_level", None)))
def furniture_shown(ctx):
    if not stand_ins.show_again(ctx):
        # Going on in the empty level would place the building a second time there.
        raise LinkError("level_failed", "Unreal could not open %s again. Open it and send again." % ctx.furniture_level)
