import unreal

from .. import components, ue
from .. import game_classes as gc
from .. import openings_near as near
from ..registry import check
from ..steps import classes
from . import blueprint


# Returns a Blueprint's components as {name: template}, or None when it is missing.
def read(path):
    found = ue.load(path)
    if found is None:
        return None
    _, parts = components.read(found)
    return dict((name, template) for name, (_, template) in parts.items())


# Returns what is wrong with the holder Blueprint of one Blueprint: missing, or not holding every real door and
# window as planned.
def holder_problems(ctx, entry):
    found = read(entry["holder"])
    name = entry["holder"].rsplit("/", 1)[-1]
    if found is None:
        return ["%s is missing" % name]
    return ["%s: %s" % (name, problem) for problem in blueprint.differences(ctx, found, entry["holders"])]


# Returns what is wrong with the still doors of one Blueprint: its Openings component and holder, its lists of one
# length per door, and each door's still leaf, a mesh component that shows a mesh; for a leaf of glass alone the mesh is
# hidden for good and keeps its collision.
def still_problems(ctx, entry):
    name = entry["blueprint"]
    found = read(ctx.content_path + "/" + name)
    if found is None:
        return ["%s is missing" % name]
    holder = found.get(near.HOLDER)
    if holder is None or not isinstance(holder, unreal.ChildActorComponent):
        return ["%s has no %s child actor component" % (name, near.HOLDER)]
    if near.HOLDER_TAG not in [str(tag) for tag in ue.try_get(holder, "component_tags", []) or []]:
        return ["%s lacks the tag %s" % (near.HOLDER, near.HOLDER_TAG)]
    switch = found.get(near.COMPONENT)
    if switch is None:
        return ["%s has no %s component" % (name, near.COMPONENT)]
    if ue.try_get(switch, "HolderClass") is None:
        return ["the %s component of %s names no holder class" % (near.COMPONENT, name)]
    lists = dict((key, list(ue.try_get(switch, key, []) or [])) for key in ("Holders", "Leaves", "Openings"))
    count = len(entry["holders"])
    if any(len(values) != count for values in lists.values()):
        return ["the lists of the %s component of %s do not have %d entries each" % (near.COMPONENT, name, count)]
    problems = []
    still_of = entry["still_of"] if "still_of" in entry else getattr(ctx, "still_meshes", None)
    none = ue.enum_value("CollisionEnabled", "NO_COLLISION")
    for leaf, item in zip(lists["Leaves"], entry["holders"]):
        template = found.get(str(leaf))
        if not isinstance(template, unreal.StaticMeshComponent):
            problems.append("%s is not a mesh component of %s" % (leaf, name))
        elif ue.try_get(template, "static_mesh") is None:
            problems.append("%s shows no mesh" % leaf)
        elif near.glass_only(item, still_of) and not (ue.try_get(template, "hidden_in_game", False)
                                                      and not ue.try_get(template, "visible", True)):
            problems.append("%s is drawn although its leaf is glass alone" % leaf)
        elif near.glass_only(item, still_of) and none is not None and components.collision_of(template) == none:
            problems.append("%s has no collision" % leaf)
    return problems


# Checks the doors and windows that are still meshes away from the player (the near openings, on by default): the
# class that swaps them answers its calls, each Blueprint holds them as instances with the holder and the Openings
# component that knows each one, and each holder Blueprint holds the real door and window actors.
@check("near_openings", 71)
def run(ctx):
    mode, radius = near.settings(ctx.job)
    if mode != "near":
        return "pass", "Every door and window is a real actor everywhere (openings always)."
    entries = getattr(ctx, "near_openings", None) or []
    if not entries and "openings" not in (getattr(ctx, "groups", None) or ()):
        return "pass", "The send leaves the doors and windows as they were."
    made = ue.load(gc.class_path("openings"))
    if not entries:
        if made is None and getattr(ctx, "components", None) and any(near.is_swappable(item) for item in ctx.components):
            return "warning", ("The class %s could not be made, so every door and window is a real actor everywhere, "
                               "as with openings always." % gc.OPENINGS)
        return "pass", "The building has no doors or windows to show as still meshes."
    if made is None:
        return "fail", "The class %s is missing." % gc.OPENINGS
    missing = classes.missing_calls(made, gc.NEAR_CALLS)
    if missing:
        return "fail", "The class %s %s." % (gc.OPENINGS, missing)
    problems = []
    for entry in entries:
        problems += still_problems(ctx, entry) + holder_problems(ctx, entry)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    total = sum(len(entry["holders"]) for entry in entries)
    return "pass", "%d doors and windows are still meshes and become real actors within %g m of the player." % (
        total, radius)
