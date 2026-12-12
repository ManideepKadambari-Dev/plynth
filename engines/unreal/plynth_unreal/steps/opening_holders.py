import time

import unreal

from .. import assembly, components, ue
from .. import blueprint_plan as bp
from .. import game_classes as gc
from .. import openings_near as near


# Returns the planned components of one Blueprint with its doors and windows made near the player when the job asks
# for that (the default): each leaf shows as an instance of the Blueprint's own instanced components and the real door
# and window actors move into BP_<Name>_Openings, which the Openings component makes around the player and takes away
# again. A user's class whose leaf is not tagged PlynthLeaf stays a real actor, with a note. With openings always, a
# send without the openings, no near openings class (the class step notes why it could not be made), or nothing to
# swap, the components come back as they were. A still leaf with glass skips the occlusion test, as glass does elsewhere.
def convert(ctx, specs, blueprint_name):
    mode, radius = near.settings(ctx.job)
    if mode != "near" or not specs or "openings" not in (getattr(ctx, "groups", None) or ()):
        return specs
    if ue.load(gc.class_path("openings")) is None:
        return specs
    name = near.holder_name(blueprint_name)
    path = ctx.content_path + "/" + name
    kept = []

    # Says whether a leaf can be swapped, noting a user's class that cannot.
    def can_swap(item):
        if leaf_tagged(ctx, item["values"]["actor_class"]):
            return True
        kept.append(item["name"])
        return False

    out, holders = near.split(specs, radius, path, can_swap)
    for item in out:
        if near.STATIC_TAG in (item["values"].get("tags") or []):
            assembly.add_glass_settings(ctx, item)
    for item_name in kept:
        ctx.result.note("%s stays a real actor everywhere: tag the leaf component of its class %s PlynthLeaf so it can "
                        "be a still mesh away from the player." % (item_name, class_of(ctx, item_name, specs)))
    if not holders:
        return specs
    make_holder(ctx, name, path, holders)
    found = getattr(ctx, "near_openings", None)
    if found is None:
        found = ctx.near_openings = []
    found.append({"blueprint": blueprint_name, "holder": path, "holders": holders,
                  "component": near.component_of(out)})
    ctx.result.note("%s: %d doors and windows are still meshes and become real actors within %g m of the player."
                    % (blueprint_name, len(holders), radius))
    return out


# Returns the class name of a planned component, for a note.
def class_of(ctx, item_name, specs):
    for item in specs:
        if item["name"] == item_name:
            return item["values"]["actor_class"].rsplit("/", 1)[-1]
    return item_name


# True when a door or window class has a leaf that can take the place of the still leaf: Plynth's own classes always
# (the class step tags their leaf), a user's class when one of its mesh components is tagged PlynthLeaf.
def leaf_tagged(ctx, class_path):
    if class_path in (gc.class_path("door"), gc.class_path("window")):
        return True
    known = getattr(ctx, "leaf_tags", None)
    if known is None:
        known = ctx.leaf_tags = {}
    if class_path not in known:
        known[class_path] = has_tagged_leaf(ue.load(class_path))
    return known[class_path]


# True when a Blueprint holds a static mesh component tagged PlynthLeaf.
def has_tagged_leaf(blueprint):
    if blueprint is None:
        return False
    try:
        _, found = components.read(blueprint)
    except Exception:
        return False
    for _, template in found.values():
        tags = [str(tag) for tag in ue.try_get(template, "component_tags", []) or []]
        if isinstance(template, unreal.StaticMeshComponent) and gc.LEAF_TAG in tags:
            return True
    return False


# Makes or updates the Blueprint that holds a building's real doors and windows: the same child actor components the
# building held before 0.5.4, under a root that moves, because the building makes it as a child actor while the game
# runs. It is never placed in the level.
def make_holder(ctx, name, path, holders):
    from . import blueprint

    started = time.monotonic()
    made, action, plan = blueprint.load_or_make(ctx, ctx.content_path, name,
                                                lambda new: blueprint.update(ctx, new, holders, False))
    if action != "created":
        plan = blueprint.update(ctx, made, holders, False)
        if bp.changes_anything(plan):
            unreal.BlueprintEditorLibrary.compile_blueprint(made)
    changed = action == "created" or bp.changes_anything(plan)
    ctx.claim(made, path, action if action == "created" else ("updated" if changed else "unchanged"))
    ctx.result.note("%s: %d components added, %d changed, %d removed, %d kept in %.1f s." % (
        name, len(plan["add"]), len(plan["change"]), len(plan["remove"]), len(plan["keep"]),
        time.monotonic() - started))
    return made
