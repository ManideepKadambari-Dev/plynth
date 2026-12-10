from . import Step, sheets, texture_budget
from ..registry import EXPORT_STEPS

ORDER = 39
DEFAULT_SMALL_SIZE = 0.5


# Returns the function that says whether an object is a small fitting or prop: a placed asset whose largest copy is
# at most the small item size of the job's texture budget, in metres, as the texture caps count small items.
def small_assets_of(ctx):
    budget = ctx.params.get("texture_budget") or {}
    limit = budget.get("small_item_size", DEFAULT_SMALL_SIZE)
    sides = [(obj["plynth_asset"], max(obj.dimensions)) for obj in ctx.state["meshes"] if obj.get("plynth_asset")]
    small = texture_budget.small_assets(sides, limit)
    return lambda obj: obj.type == "MESH" and bool(obj.get("plynth_asset")) and obj["plynth_asset"] in small


# Puts the pictures of the small fittings and props on shared atlas pages (issue 122), with shaping.atlas on. Each
# picture keeps every pixel it had: the page grows or the pictures go on more pages, nothing is made smaller. The
# materials of one kind then share one material per page, so an engine draws them in fewer calls. The originals stay in
# the library and in building.blend; only the export's copy changes. What was done is in ctx.state["sheet_reports"].
def run(ctx):
    if not (ctx.params.get("shaping") or {}).get("atlas"):
        return
    sheets.process(ctx, "atlas", small_assets_of(ctx))


EXPORT_STEPS.register("atlas", Step(ORDER, "Putting small parts on texture atlases", run))
