import time

import unreal

from .. import components, ue
from .. import blueprint_plan as bp
from .. import game_classes as gc
from .. import openings_near as near


# Returns the planned components of one Blueprint with its doors and windows made near the player when the job asks
# for that (the default): each leaf shows as an instance of the Blueprint's own instanced components and the real door
# and window actors move into BP_<Name>_Openings, which the Openings component makes around the player and takes away
# again. A user's class whose leaf is not tagged PlynthLeaf stays a real actor, with a note. The building's glass
# components are tagged so the Openings component hides the leaves' panes in them while the real doors are there. With
# openings always, no near openings class (the class step notes why it could not be made) or no leaf that can swap,
# the doors stay real everywhere and the glass components hide the leaves' panes for good; nothing to swap gives the
# components back as they were. A send without the openings plans the same components, so the shell's glass keeps its
# tag and values, but makes no holder: the Blueprint step leaves the openings' own components as they are. Without
# leaf_glass_apart the still leaves show the leaves' own meshes, glass and all: the outside only Blueprint has no
# building glass mesh to show their panes. When a leaf that must stay a real actor has its panes in the building's glass
# mesh, which hides leaf panes only all together, every door and window stays a real actor with those panes hidden for
# good, so no pane shows twice.
def convert(ctx, specs, blueprint_name, leaf_glass_apart=True):
    mode, radius = near.settings(ctx.job)
    if not specs:
        return specs
    sent = "openings" in (getattr(ctx, "groups", None) or ())
    real = any(near.is_swappable(item) for item in specs)
    if mode != "near" or ue.load(gc.class_path("openings")) is None:
        return near.hide_leaf_glass(specs, has_leaf_marks) if real else specs
    name = near.holder_name(blueprint_name)
    path = ctx.content_path + "/" + name
    kept = []

    # Says whether a leaf can be swapped, noting a user's class that cannot.
    def can_swap(item):
        if leaf_tagged(ctx, item["values"]["actor_class"]):
            return True
        kept.append(item["name"])
        return False

    still_of = getattr(ctx, "still_meshes", None) if leaf_glass_apart else None
    out, holders = near.split(specs, radius, path, can_swap, still_of, has_leaf_marks)
    if not holders:
        return near.hide_leaf_glass(specs, has_leaf_marks)
    doubled = panes_in_glass(specs, kept, still_of)
    if doubled:
        if sent:
            ctx.result.note("%s stays a real actor everywhere and its panes are in the building's glass mesh, which can "
                            "hide them only together with the panes of every other door and window, so every door and "
                            "window of %s stays a real actor: tag the leaf component of its class %s PlynthLeaf so they "
                            "can be still meshes away from the player." % (
                                ", ".join(doubled), blueprint_name, class_of(ctx, doubled[0], specs)))
        return near.hide_leaf_glass(specs, has_leaf_marks)
    if not sent:
        return out
    for item_name in kept:
        ctx.result.note("%s stays a real actor everywhere: tag the leaf component of its class %s PlynthLeaf so it can "
                        "be a still mesh away from the player. Its glass then also shows in the building's glass "
                        "mesh." % (item_name, class_of(ctx, item_name, specs)))
    make_holder(ctx, name, path, holders)
    found = getattr(ctx, "near_openings", None)
    if found is None:
        found = ctx.near_openings = []
    found.append({"blueprint": blueprint_name, "holder": path, "holders": holders,
                  "component": near.component_of(out), "still_of": still_of})
    ctx.result.note("%s: %d doors and windows are still meshes and become real actors within %g m of the player."
                    % (blueprint_name, len(holders), radius))
    return out


# True when a building glass mesh carries the leaf marks: the meshes step tagged it so on import.
def has_leaf_marks(path):
    mesh = ue.load(path)
    return mesh is not None and ue.get_tag(mesh, near.LEAF_MARKS_TAG) == "1"


# Returns the names of the kept leaves (real actors everywhere) whose panes are also in the building's glass mesh:
# still_of names their leaf mesh, as it does for every leaf whose glass the export moved there.
def panes_in_glass(specs, kept, still_of):
    if not kept or not still_of:
        return []
    meshes = dict((item["name"], (item["values"].get("data") or {}).get("LeafMesh")) for item in specs)
    return [name for name in kept if meshes.get(name) in still_of]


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
