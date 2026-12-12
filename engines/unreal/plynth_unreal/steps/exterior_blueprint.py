import time

import unreal

from .. import blueprint_plan as bp
from ..registry import step
from . import blueprint, opening_holders

EXTERIOR_TAG = "Plynth.Exterior"


# Returns the package path of the building's outside only Blueprint.
def exterior_path(ctx):
    return ctx.content_path + "/" + bp.exterior_blueprint_name(ctx.building)


# Makes or updates BP_<Building>_Exterior beside the building's Blueprint, when the send carries the outside only
# version: one mesh with every opening closed by a back plane, the doors and windows that face outside, the parts made
# for the outside and the footprint and front door markers. It uses the same piece Blueprints, kit and materials as
# the full building, its still door leaves showing the leaves' own meshes with their glass, and is never placed in the level: PCG or the user places it where the full building is not
# needed. A Blueprint that is there is updated in place. Without the version in the send, an exterior Blueprint of an
# earlier send is not claimed, so the cleanup removes it with its mesh.
@step("exterior_blueprint", 101, "level_failed", applies=lambda ctx: bool(getattr(ctx, "exterior_components", None)))
def run(ctx):
    started = time.monotonic()
    path = exterior_path(ctx)
    name = bp.exterior_blueprint_name(ctx.building)
    planned = opening_holders.convert(ctx, ctx.exterior_components, name, leaf_glass_apart=False)
    ctx.exterior_components = planned
    blueprint_asset, action, plan = blueprint.load_or_make(ctx, ctx.content_path, name,
                                                           lambda made: blueprint.update(ctx, made, planned))
    if action != "created":
        plan = blueprint.update(ctx, blueprint_asset, planned)
        if bp.changes_anything(plan):
            unreal.BlueprintEditorLibrary.compile_blueprint(blueprint_asset)
    blueprint.set_class_tags(ctx, blueprint_asset, path, (EXTERIOR_TAG,), level_tag=False)
    changed = action == "created" or bp.changes_anything(plan)
    ctx.claim(blueprint_asset, path, action if action == "created" else ("updated" if changed else "unchanged"))
    ctx.exterior_plan = plan
    ctx.result.note("%s: %d components added, %d changed, %d removed, %d kept in %.1f s." % (
        name, len(plan["add"]), len(plan["change"]), len(plan["remove"]), len(plan["keep"]),
        time.monotonic() - started))
    for item in plan["blocked"]:
        ctx.result.note("%s already has a component %s of its own, so Plynth left it and did not add its own."
                        % (name, item["name"]))
