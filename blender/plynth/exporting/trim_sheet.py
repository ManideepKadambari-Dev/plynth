from . import Step, sheets
from ..registry import EXPORT_STEPS

ORDER = 38


# Says whether an object is a trim: a skirting, cornice, casing, sill, railing or guard the build made.
def is_trim(obj):
    return obj.type == "MESH" and bool(obj.get("plynth_trim"))


# Puts the pictures of the trims on shared trim sheets (issue 121), with shaping.trim_sheet on. Each picture is cut
# to the band of rows its faces use and set into a sheet as wide as the picture, so U repeats as it did and no picture
# is made smaller. Trims that use one kind of material then share one material per sheet. The originals stay as
# they are; only the export's copy changes. What was done is in ctx.state["sheet_reports"].
def run(ctx):
    if not (ctx.params.get("shaping") or {}).get("trim_sheet"):
        return
    sheets.process(ctx, "trim", is_trim)


EXPORT_STEPS.register("trim_sheet", Step(ORDER, "Putting trims on trim sheets", run))
