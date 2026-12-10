import unreal

from .. import ue
from ..registry import check
from ..steps import openings as steps
from . import blueprint


# Checks every door leaf and window sash of the job has its mesh with collision, its own complete Blueprint with
# a leaf and a hinge (issue 187), and a child actor component in the building's Blueprint that makes it.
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
    broken = []
    for piece in ctx.piece_specs:
        path = ctx.piece_blueprints.get(piece["label"])
        made = ue.load(path) if path else None
        problem = steps.blueprint_problem(made, path) if made is not None else "it is missing"
        if problem is not None:
            broken.append("%s: %s" % (piece["name"], problem))
    if broken:
        return "fail", "The Blueprints of %d moving pieces are broken: %s." % (len(broken), "; ".join(broken[:5]))
    found = blueprint.built(ctx) or {}
    holders = blueprint.planned(ctx, ("child",))
    problems = blueprint.differences(ctx, found, holders)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    return "pass", "%d doors and windows swing on their hinges, each held by the building's Blueprint." % len(ctx.pieces)
