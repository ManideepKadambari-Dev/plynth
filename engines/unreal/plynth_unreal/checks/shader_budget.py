import unreal

from .. import shader_budget, ue
from ..parameters import MASTER_NAME
from ..registry import check
from .master import found_parameters


# Returns the name a material is listed under: the far version's material, named after its building, is the agreed
# master M_Far.
def far_name(ctx, path):
    far = getattr(ctx, "far_proxy", None)
    if far and path == far["material"]:
        return "M_Far"
    return path.rsplit("/", 1)[-1]


# Checks the master's static switches and the master materials this send keeps are all on the agreed lists with a
# reason (issue 254), and says how many shader permutations of the master the send uses.
@check("shader_budget", 46)
def run(ctx):
    if not ctx.pack:
        return "pass", "Pack with materials is off, so there is no master material."
    problems = ["%s has no reason written" % item for item in shader_budget.missing_reasons()]
    masters = [far_name(ctx, ue.package_path(entry["path"])) for entry in ctx.result.assets
               if entry["kind"] == "material" and entry["action"] != "removed"]
    for name in shader_budget.unlisted_masters(masters):
        problems.append("the master %s is not on the agreed list" % name)
    material = ue.load(ctx.master_folder + "/" + MASTER_NAME)
    if isinstance(material, unreal.Material):
        switches = found_parameters(material).get("switch")
        for name in shader_budget.unlisted_switches(switches or []):
            problems.append("the switch %s is not on the agreed list" % name)
    if problems:
        return "fail", "%d shader budget problems: %s." % (len(problems), "; ".join(problems[:10]))
    count = ctx.result.shader_permutations
    used = "" if count is None else " This send uses %d shader permutation%s." % (count, "" if count == 1 else "s")
    return "pass", "Every master and static switch is on the agreed list with a reason.%s" % used
