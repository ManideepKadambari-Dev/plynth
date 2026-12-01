from . import QualityCheck, finding, result
from ..registry import QUALITY_CHECKS

ORDER = 85
KINDS = ("walls", "floor", "ceiling", "slab", "roof", "stair", "railing", "guard", "trim", "door", "window",
         "thresholds")
WORDS = {"wall": "wall", "side": "wall side", "opening": "opening", "roof_face": "roof face"}
ADVICE = "Build again to get one material slot per wall face and part."


# Warns for every built object that could not be split into part slots because building.blend lacks the face
# information, so it keeps its shared slots (an older building.blend). An export with no part slots passes.
def run(ctx):
    findings = []
    for entry in ctx.state.get("part_slot_objects", []):
        if not entry["lacking"] or entry["kind"] not in KINDS:
            continue
        what = ", ".join(WORDS[word] for word in entry["lacking"])
        findings.append(finding("%s has no %s information, so it keeps shared material slots. %s" % (
            entry["object"], what, ADVICE), entry["object"]))
    if findings:
        return result("warning", ADVICE, findings)
    return result("pass", "Every part has its own material slot.")


QUALITY_CHECKS.register("part_slots", QualityCheck(ORDER, "scene", "Material slots per part", run))
