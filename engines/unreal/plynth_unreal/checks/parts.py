from .. import ue
from ..registry import check
from ..steps.level import has_tag
from ..steps.part_slots import plain_parts, plan, slot_tag
from ..steps.placements import find_component


# Checks the level holds the slots of the parts file: one actor for each mesh placed once, one actor with as many
# instances as placements for each mesh placed two or more times, and the actors of the Plynth-made parts meshes.
# A parts send also needs a mesh on every slot.
@check("parts", 66)
def run(ctx):
    if ctx.job.get("parts") is None:
        return "pass", "The job has no parts."
    if not ctx.job["level"]["place_actors"]:
        return "pass", "The job did not ask for actors, so no slots were made."
    tag = slot_tag(ctx)
    actors = dict((actor.get_actor_label(), actor) for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag))
    problems = []
    empty = 0
    slots = 0
    for item in plan(ctx, ctx.parts_doc):
        actor = actors.get(item["label"])
        expected = len(item["placements"])
        if actor is None and not item["single"]:
            each = [a for label, a in actors.items() if label.startswith(item["label"] + "_")]
            if len(each) == expected:
                slots += expected
                continue
        if actor is None:
            problems.append("%s has no actor" % item["label"])
            continue
        component = find_component(actor)
        found = int(component.get_instance_count()) if component is not None else 1
        if found != expected:
            problems.append("%s has %d slots instead of %d" % (item["label"], found, expected))
        slots += min(found, expected)
        if ctx.send_parts():
            part = component or ue.try_get(actor, "static_mesh_component")
            if part is None or ue.try_get(part, "static_mesh") is None:
                empty += 1
    for entry in plain_parts(ctx):
        if ctx.send_parts() and entry["label"] not in actors:
            problems.append("%s has no actor" % entry["label"])
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    if empty:
        return "warning", "%d slots have no mesh because their library mesh is missing." % empty
    return "pass", "%d slots are in the level%s." % (slots, "" if ctx.send_parts() else ", empty until the parts are sent")
