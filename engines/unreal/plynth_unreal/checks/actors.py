from .. import ue
from ..registry import check
from ..steps.level import PLACEMENT_TAG, actor_mesh_path, actor_plan, has_tag


# Checks the level holds one actor with the building's tag for each mesh of the job, and nothing else tagged
# apart from the actors of repeated meshes, which the placements check counts.
@check("actors", 60)
def run(ctx):
    tag = ctx.job["level"]["tag"]
    ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)
            and not has_tag(actor, PLACEMENT_TAG)]
    if not ctx.job["level"]["place_actors"]:
        return "pass", "The job did not ask for actors; %d actors carry the tag %s." % (len(ours), tag)
    planned = actor_plan(ctx)
    problems = []
    for item in planned:
        count = sum(1 for actor in ours if actor_mesh_path(actor) == item["path"])
        if count != 1:
            problems.append("%s has %d actors" % (item["path"].rsplit("/", 1)[-1], count))
    extra = len(ours) - len(planned)
    if extra > 0:
        problems.append("%d more actors carry the tag" % extra)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    return "pass", "The level has one actor tagged %s for each of the %d meshes." % (tag, len(planned))
