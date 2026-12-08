import unreal

from .. import ue
from ..registry import check
from ..steps import openings as steps
from ..steps.level import has_tag


# Checks every door leaf and window sash of the job has its mesh with collision, and that the Blueprint that
# makes them swing is there and complete. A Blueprint that could not be made or lacks its parts fails (issue 187):
# the pieces would not swing.
@check("openings", 70)
def run(ctx):
    if not ctx.pieces:
        return "pass", "The building has no doors or windows that open."
    missing = [piece["mesh"] for piece in ctx.pieces if not isinstance(ue.load(piece["path"]), unreal.StaticMesh)]
    if missing:
        return "fail", "The pieces %s are missing." % ", ".join(missing[:10])
    bare = [piece["mesh"] for piece in ctx.pieces if ue.collision_count(ue.load(piece["path"])) <= 0]
    if bare:
        return "fail", "The pieces %s have no collision, so they cannot swing." % ", ".join(bare[:10])
    if ctx.piece_blueprint is None:
        why = getattr(ctx, "blueprint_problem", None) or "the Blueprint for the moving pieces is missing"
        return "fail", "%s, so %d pieces are plain meshes that do not swing. The editor log has the details." % (
            why[:1].upper() + why[1:], len(ctx.pieces))
    blueprint = ue.load(ctx.piece_blueprint)
    problem = steps.blueprint_problem(blueprint, ctx.piece_blueprint) if blueprint is not None else "it is missing"
    if problem is not None:
        return "fail", "The Blueprint %s is broken: %s." % (steps.blueprint_name(ctx), problem)
    tag = steps.pieces_tag(ctx)
    actors = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]
    if ctx.job["level"]["place_actors"] and len(actors) != len(ctx.pieces):
        return "fail", "The level has %d actors for %d moving pieces." % (len(actors), len(ctx.pieces))
    return "pass", "%d doors and windows swing on their hinges with %s." % (len(ctx.pieces), steps.blueprint_name(ctx))
